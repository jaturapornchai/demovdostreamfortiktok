#include "live_presenter/footage.h"

#include <cmath>
#include <future>
#include <opencv2/imgproc.hpp>
#include <optional>
#include <stdexcept>
#include <utility>

#include "core/desktop.h"
#include "live_face/face_tracker.h"
#include "live_presenter/blend.h"

namespace cloneface {
namespace {

constexpr std::size_t kReady = 8;   // ภาพที่เตรียมรอไว้ มากกว่านี้ท่าจะตามเรื่องที่เพิ่งเปลี่ยนไม่ทัน
constexpr double kExact = 1e-6;     // จังหวะตรงกับภาพที่ถ่ายมาพอดี ไม่ต้องผสม

}  // namespace

Footage::Footage(Script script, std::filesystem::path face_model)
    : script_(std::move(script)), face_model_(std::move(face_model)), thread_([this](std::stop_token stop) {
        try {
          run(stop);
        } catch (...) {
          const std::scoped_lock lock(mutex_);
          failure_ = std::current_exception();
          changed_.notify_all();
        }
      }) {}

Footage::~Footage() = default;

Footage::Frame Footage::next(double when) {
  std::unique_lock lock(mutex_);
  changed_.wait(lock, [this] { return !frames_.empty() || failure_; });
  if (frames_.empty()) std::rethrow_exception(failure_);
  Frame frame = std::move(frames_.front());
  frames_.pop_front();
  asked_ = when;
  changed_.notify_all();
  return frame;
}

bool Footage::ready() const {
  const std::scoped_lock lock(mutex_);
  return !frames_.empty() || failure_;
}

void Footage::run(std::stop_token stop) {
  if (script_.films.empty()) throw std::invalid_argument("ไม่มีวิดีโอให้เล่น");
  std::vector<std::future<Reel>> reading;
  for (const Film& film : script_.films) reading.push_back(std::async(std::launch::async, [&film, stop] { return Reel(film.file, stop); }));
  std::vector<MovePlanner::Reel> plans;
  std::vector<cv::Mat> spots;
  for (std::size_t i = 0; i < reading.size(); ++i) {
    const std::vector<cv::Mat> seen = films_.emplace_back(reading[i].get()).spots();
    plans.push_back({static_cast<int>(seen.size()), script_.films[i].flaws});
    spots.insert(spots.end(), seen.begin(), seen.end());
  }
  if (stop.stop_requested()) return;
  MovePlanner planner(plans, clashes(spots), script_.moves);
  tracker_ = std::make_unique<FaceTracker>(face_model_.string());
  while (!stop.stop_requested()) {
    const double when = due();
    play(planner.next(when, script_.cues != nullptr ? script_.cues->ahead(when) : std::vector<Cue>()), stop);
  }
}

double Footage::due() {
  const std::scoped_lock lock(mutex_);
  return (asked_ > 0 ? asked_ : now_seconds()) + kFilmBeat * static_cast<double>(frames_.size() + 1);
}

void Footage::play(const MovePlanner::Leg& leg, std::stop_token stop) {
  for (int beat = 1; beat <= leg.beats() && !stop.stop_requested(); ++beat) {
    MovePlanner::Place from = leg.from, to = leg.to;
    double share = static_cast<double>(beat) / leg.beats();
    if (leg.join) {
      from.frame += from.way * beat;
      to.frame -= to.way * (leg.beats() - beat);
    } else {  // ตอนรีบ จังหวะตกระหว่างสองภาพที่ถ่ายมา
      const double passed = share * MovePlanner::kGrid;
      const int whole = static_cast<int>(std::ceil(passed)) - 1;
      from.frame += from.way * whole;
      to.frame = from.frame + from.way;
      share = passed - whole;
    }
    if (share > 1 - kExact) {
      hand_over(films_[to.film].picture(to.frame), to, stop);
      continue;
    }
    hand_over(between(films_[from.film].picture(from.frame), films_[to.film].picture(to.frame), share), share < 0.5 ? from : to, stop);
  }
}

void Footage::hand_over(cv::Mat picture, const MovePlanner::Place& at, std::stop_token stop) {
  Frame frame{std::move(picture), {}, {}, at};
  if (std::optional<FaceObservation> face = tracker_->track(frame.picture)) frame.points = std::move(face->points);
  const cv::Mat small = small_gray(frame.picture);
  if (before_.size() == small.size()) cv::multiply(movement(before_, small), cv::Scalar(1.0 / small.cols, 1.0 / small.rows), frame.flow);
  before_ = small;
  std::unique_lock lock(mutex_);
  changed_.wait(lock, stop, [this] { return frames_.size() < kReady; });
  if (!stop.stop_requested()) frames_.push_back(std::move(frame));
  changed_.notify_all();
}

}  // namespace cloneface
