#include "live_presenter/footage.h"

#include <algorithm>
#include <numeric>
#include <opencv2/imgproc.hpp>
#include <opencv2/video/tracking.hpp>
#include <opencv2/videoio.hpp>
#include <stdexcept>
#include <utility>

#include "core/text.h"
#include "live_face/face_tracker.h"

namespace cloneface {
namespace {

constexpr std::size_t kReady = 30;  // ภาพที่อ่านรอไว้ พอให้เปิดไฟล์ตอนถัดไปทัน
constexpr double kFlowScale = 0.5;  // หาการเคลื่อนไหวจากภาพย่อก็พอ เพราะใช้แค่เลื่อนภาพระหว่างสองภาพที่ติดกัน

}  // namespace

std::size_t Deck::draw() {
  if (left_.empty()) {
    left_.resize(cards_);
    std::iota(left_.begin(), left_.end(), std::size_t{0});
    std::shuffle(left_.begin(), left_.end(), random_);
    if (cards_ > 1 && left_.back() == last_) std::swap(left_.front(), left_.back());
  }
  last_ = left_.back();
  left_.pop_back();
  return *last_;
}

Footage::Footage(std::vector<std::filesystem::path> films, std::filesystem::path face_model, unsigned seed)
    : films_(std::move(films)), face_model_(std::move(face_model)), deck_(films_.size(), seed), thread_([this](std::stop_token stop) {
        try {
          run(stop);
        } catch (...) {
          const std::scoped_lock lock(mutex_);
          failure_ = std::current_exception();
          changed_.notify_all();
        }
      }) {}

Footage::Frame Footage::next() {
  std::unique_lock lock(mutex_);
  changed_.wait(lock, [this] { return !frames_.empty() || failure_; });
  if (frames_.empty()) std::rethrow_exception(failure_);
  Frame frame = std::move(frames_.front());
  frames_.pop_front();
  changed_.notify_all();
  return frame;
}

void Footage::run(std::stop_token stop) {
  if (films_.empty()) throw std::invalid_argument("ไม่มีวิดีโอให้เล่น");
  FaceTracker tracker(face_model_.string());
  while (!stop.stop_requested()) play(deck_.draw(), tracker, stop);
}

// ท้ายตอนค้างไว้ใน tail_ เพื่อผสมกับหัวตอนถัดไป ท่าเดียวกันแต่แสงกับผมต่างกันเล็กน้อยจึงไม่เห็นภาพกระโดด
void Footage::play(std::size_t film, FaceTracker& tracker, std::stop_token stop) {
  const std::string name = narrow(films_[film].filename().wstring());
  cv::VideoCapture video(films_[film].string(), cv::CAP_MSMF);
  if (!video.isOpened()) throw std::runtime_error("เปิดวิดีโอ " + name + " ไม่ได้");
  std::deque<cv::Mat> held;
  const std::deque<cv::Mat> before = std::exchange(tail_, {});
  std::size_t count = 0;
  for (cv::Mat picture; !stop.stop_requested() && video.read(picture) && !picture.empty(); ++count) {
    cv::Mat own = picture.clone();
    if (count < before.size()) {
      const double share = static_cast<double>(count + 1) / static_cast<double>(before.size() + 1);
      cv::addWeighted(own, share, before[count], 1 - share, 0, own);
    }
    held.push_back(std::move(own));
    if (held.size() <= kJoin) continue;
    hand_over(std::move(held.front()), film, tracker, stop);
    held.pop_front();
  }
  if (!stop.stop_requested() && count < 2 * kJoin) throw std::runtime_error("วิดีโอ " + name + " สั้นเกินไป");
  tail_ = std::move(held);
}

void Footage::hand_over(cv::Mat picture, std::size_t film, FaceTracker& tracker, std::stop_token stop) {
  Frame frame{std::move(picture), {}, {}, film};
  if (std::optional<FaceObservation> face = tracker.track(frame.picture)) frame.points = std::move(face->points);
  cv::Mat small;
  cv::resize(frame.picture, small, {}, kFlowScale, kFlowScale, cv::INTER_AREA);
  cv::cvtColor(small, small, cv::COLOR_BGR2GRAY);
  if (before_.size() == small.size()) {
    static thread_local const cv::Ptr<cv::DISOpticalFlow> finder = cv::DISOpticalFlow::create(cv::DISOpticalFlow::PRESET_FAST);
    finder->calc(before_, small, frame.flow);
    cv::multiply(frame.flow, cv::Scalar(1.0 / small.cols, 1.0 / small.rows), frame.flow);
  }
  before_ = small;
  std::unique_lock lock(mutex_);
  changed_.wait(lock, stop, [this] { return frames_.size() < kReady; });
  if (!stop.stop_requested()) frames_.push_back(std::move(frame));
  changed_.notify_all();
}

}  // namespace cloneface
