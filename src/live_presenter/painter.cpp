#include "live_presenter/painter.h"

#include <algorithm>
#include <chrono>
#include <future>
#include <opencv2/imgcodecs.hpp>
#include <stdexcept>
#include <utility>

#include "core/desktop.h"
#include "core/text.h"

namespace cloneface {
namespace {

// ไม่มีภาพใหม่จากกล้องก็ยังต้องวาดต่อจนกลับถึงหน้านิ่ง
constexpr std::chrono::milliseconds kIdle(33);
constexpr double kForget = 0.98;    // เวลาวาดที่เคยนานค่อยๆ ลืมไปเท่านี้ต่อภาพ
constexpr float kOwnHead = 0.4f;    // คนในวิดีโอขยับหัวเองอยู่แล้ว เติมท่าหัวจากเสียงแค่นี้

// ภาพหนึ่งภาพของวิดีโอกับสิ่งที่โมเดลอ่านได้จากมัน
struct Shot {
  Footage::Frame frame;
  Look look;
};

// คนในวิดีโอกะพริบตาเองด้วย จึงไม่กะพริบซ้อน
void ride(Acting::Pose& pose) {
  pose.now.angles = pose.neutral.angles + kOwnHead * (pose.now.angles - pose.neutral.angles);
  pose.now.shift = pose.neutral.shift + kOwnHead * (pose.now.shift - pose.neutral.shift);
  pose.now.scale = pose.neutral.scale + kOwnHead * (pose.now.scale - pose.neutral.scale);
  pose.now.eyes = pose.neutral.eyes;
  pose.resting = false;
}

}  // namespace

Painter::Painter(std::filesystem::path models, std::vector<std::filesystem::path> people, PoseSource source, Footage::Script footage)
    : models_(std::move(models)), people_(std::move(people)), source_(std::move(source)), footage_(std::move(footage)), thread_([this](std::stop_token stop) {
        try {
          run(stop);
        } catch (...) {
          const std::scoped_lock lock(mutex_);
          failure_ = std::current_exception();
        }
      }) {}

void Painter::choose(std::size_t person) {
  const std::scoped_lock lock(mutex_);
  request_.person = person;
  frames_.clear();
  changed_.notify_all();
}

void Painter::calibrate() {
  const std::scoped_lock lock(mutex_);
  request_.calibrate = true;
  changed_.notify_all();
}

void Painter::cue(Cue cue) {
  const std::scoped_lock lock(mutex_);
  request_.cue = std::move(cue);
  changed_.notify_all();
}

void Painter::rest(bool resting) {
  const std::scoped_lock lock(mutex_);
  if (resting_ == resting) return;
  resting_ = resting;
  changed_.notify_all();
}

void Painter::yield(bool yielding) {
  const std::scoped_lock lock(mutex_);
  if (yielding_ == yielding) return;
  yielding_ = yielding;
  changed_.notify_all();
}

std::optional<Painter::Frame> Painter::take(double when) {
  const std::scoped_lock lock(mutex_);
  std::optional<Frame> latest;
  while (!frames_.empty() && frames_.front().seconds <= when) {
    latest = std::move(frames_.front());
    frames_.pop_front();
  }
  return latest;
}

Painter::State Painter::state() const {
  const std::scoped_lock lock(mutex_);
  return state_;
}

bool Painter::settled() const {
  const std::scoped_lock lock(mutex_);
  return settled_;
}

std::string Painter::trouble() const {
  const std::scoped_lock lock(mutex_);
  return trouble_;
}

void Painter::check() const {
  const std::scoped_lock lock(mutex_);
  if (failure_) std::rethrow_exception(failure_);
}

void Painter::publish(Frame frame) {
  const std::scoped_lock lock(mutex_);
  if (request_.person) return;  // เป็นของคนเดิมที่เพิ่งถูกเปลี่ยน
  frames_.push_back(std::move(frame));
  while (frames_.size() > 1 && frames_[1].seconds <= now_seconds()) frames_.pop_front();  // ไม่มีใครมาหยิบ เช่นย่อหน้าต่างอยู่
}

std::shared_ptr<const FineSkin> Painter::load(std::size_t person, FaceTracker& tracker, Portrait& portrait, MotionReader& reader) {
  const std::filesystem::path& file = people_.at(person);
  const cv::Mat picture = cv::imread(file.string());
  tracker.reset();
  const std::optional<FaceObservation> face = picture.empty() ? std::nullopt : tracker.track(picture);
  std::shared_ptr<const FineSkin> skin;
  if (face) {
    portrait.set_person(picture, face->points, reader);
    const cv::Mat drawn = portrait.draw({}, {});
    tracker.reset();
    tracker.track(drawn);  // ครั้งแรกหาหน้าทั้งภาพ ครั้งต่อไปแม่นกว่า
    const std::optional<FaceObservation> seen = tracker.track(drawn);
    skin = std::make_shared<FineSkin>(seen ? find_fine_skin(portrait.crop().cut(picture, 2 * kPortraitPixels), drawn, skin_points(seen->points, drawn.size())) : FineSkin());
  }
  const std::scoped_lock lock(mutex_);
  trouble_ = picture.empty() ? "เปิดภาพ " + narrow(file.filename().wstring()) + " ไม่ได้"
             : !face         ? "ไม่พบหน้าคนในภาพ " + narrow(file.filename().wstring())
                             : "";
  settled_ = true;
  return skin;
}

void Painter::run(std::stop_token stop) {
  NeuralRuntime runtime(models_ / "liveportrait" / "cache");
  MotionReader reader(runtime, models_ / "liveportrait");
  Portrait portrait(runtime, models_ / "liveportrait");
  const std::filesystem::path face_model = models_ / "mediapipe" / "face_landmarker.task";
  FaceTracker tracker(face_model.string());
  std::optional<Footage> footage;
  if (source_ && !footage_.films.empty()) footage.emplace(footage_, face_model);
  const auto prepare = [&](double when) {
    Shot shot{footage->next(when), {}};
    if (!shot.frame.points.empty()) shot.look = portrait.look_at(shot.frame.picture, shot.frame.points, reader);
    return shot;
  };
  std::future<Shot> upcoming;  // อ่านภาพถัดไปของวิดีโอพร้อมกับวาดภาพนี้ ทำต่อกันแล้วไม่ทัน 20 ภาพต่อวินาที
  Acting acting;
  std::size_t person = 0;
  std::shared_ptr<const FineSkin> skin;
  double took = 0;      // เวลาตั้งแต่เริ่มวาดจนส่งออก
  std::future<double> finishing;  // หาจุดบนหน้าที่วาดแล้วส่งออก ทำพร้อมกับวาดภาพถัดไป ท้ายสุดจึงจบก่อนของอื่นถูกทำลาย
  double seconds = 0;   // ของ Cue ล่าสุด หรือของภาพถัดไปเมื่อมี PoseSource
  bool rested = false;  // ภาพล่าสุดคือภาพนิ่ง ไม่ต้องวาดซ้ำ
  bool ready = false;   // มีคนและวิดีโอให้วาดแล้ว ถ้าวาดก่อนวิดีโอพร้อม เวลาที่รอจะถูกนับเป็นเวลาวาด
  while (!stop.stop_requested()) {
    ready = ready || (skin && (!footage || footage->ready()));
    Request request;
    {
      std::unique_lock lock(mutex_);
      if (ready || !source_) state_ = !source_ && acting.calibrating() ? State::kCalibrating : State::kActing;
      const std::chrono::duration<double> rest = source_ && ready ? std::chrono::duration<double>(std::max(0.0, seconds - kAhead - now_seconds())) : kIdle;
      changed_.wait_for(lock, stop, rest, [&] { return request_.any(); });
      if (source_ && ready) {
        const std::chrono::duration<double> spare(std::max(0.0, seconds - kReady - took - now_seconds()));
        changed_.wait_for(lock, stop, spare, [&] { return !yielding_ || request_.any(); });
      }
      // ยังไม่มีใครดูก็ต้องเตรียมให้เสร็จก่อนพัก คนแรกที่เข้ามาจะได้ไม่ต้องรอ
      if (source_ ? ready : skin != nullptr) changed_.wait(lock, stop, [&] { return !resting_ || request_.any(); });
      if (stop.stop_requested()) return;
      request = std::exchange(request_, {});
    }
    if (request.person) {
      if (finishing.valid()) finishing.get();
      if (upcoming.valid()) upcoming.get();  // อ่านด้วยกรอบหน้าของคนก่อน
      person = *request.person;
      skin = load(person, tracker, portrait, reader);
      rested = false;
    }
    if (request.calibrate) acting.calibrate();
    if (request.cue) {
      seconds = request.cue->seconds;
      if (!request.cue->face.empty()) {
        Motion seen = reader.read(request.cue->face);
        seen.eyes = request.cue->eyes;
        acting.observe(seen, request.cue->calm, seconds);
      }
    }
    if (!skin || (footage && !ready)) continue;
    const double before = now_seconds();
    if (source_) seconds = std::max(seconds, before + std::min(took + kReady, kAhead));  // ตามไม่ทันแล้ว ข้ามไปวาดภาพที่ยังทันเวลา
    Acting::Pose pose = source_ ? source_(seconds) : acting.pose(before);
    Footage::Frame shot;
    if (footage) {
      Shot taken = upcoming.valid() ? upcoming.get() : prepare(seconds);
      upcoming = std::async(std::launch::async, prepare, seconds + kBeat);
      shot = std::move(taken.frame);
      ride(pose);
      if (!shot.points.empty()) portrait.set_pose(std::move(taken.look));
    }
    if (pose.resting && rested) continue;
    rested = pose.resting;
    cv::Mat image = pose.resting || (footage && shot.points.empty()) ? cv::Mat() : portrait.draw(pose.now, pose.neutral);
    const double paint_ms = 1000 * (now_seconds() - before);
    if (finishing.valid()) took = std::max(finishing.get(), kForget * took);
    finishing = std::async(std::launch::async, [this, &tracker, image, crop = portrait.crop(), skin, person, seconds, before, paint_ms, shot] {
      const std::optional<FaceObservation> seen = image.empty() || skin->points.empty() ? std::nullopt : tracker.track(image);
      publish({{image, crop, skin, seen ? skin_points(seen->points, image.size()) : std::vector<cv::Point2f>(), shot.picture, shot.flow}, person, seconds, paint_ms,
               shot.picture.empty() ? std::nullopt : std::optional(shot.at)});
      return now_seconds() - before;
    });
    if (source_) seconds += kBeat;
  }
}

}  // namespace cloneface
