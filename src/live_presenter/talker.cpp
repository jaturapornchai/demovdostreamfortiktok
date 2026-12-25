#include "live_presenter/talker.h"

#include <algorithm>
#include <cmath>
#include <numbers>

#include "live_presenter/speech_motion.h"

namespace cloneface {
namespace {

constexpr double kJoinTime = 0.3, kSettleTime = 0.9;  // วินาที ต่อประโยคใหม่ และกลับไปหน้านิ่ง
constexpr double kHeadJoinTime = 1;  // หัวหนักกว่าปาก
constexpr double kMouthFirst = 0.06;  // ปากคนขยับก่อนเสียงออก และท่าที่ได้ช้ากว่าเสียงอยู่หนึ่งท่า
constexpr int kLinesKept = 3;  // ภาพที่วาดล่วงหน้าอาจข้ามไปประโยคถัดไปแล้ว แต่ยังได้ยินประโยคก่อน

float eased(double share) {
  const float t = static_cast<float>(std::clamp(share, 0.0, 1.0));
  return t * t * (3 - 2 * t);
}

Motion minus(const Motion& a, const Motion& b) {
  Motion result;
  result.angles = a.angles - b.angles;
  result.shift = a.shift - b.shift;
  result.scale = a.scale - b.scale;
  result.expression = a.expression - b.expression;
  result.relaxed = a.relaxed - b.relaxed;
  return result;
}

void add(Motion& motion, const Motion& change, float share) {
  motion.angles += share * change.angles;
  motion.shift += share * change.shift;
  motion.scale += share * change.scale;
  motion.expression += share * change.expression;
  motion.relaxed += share * change.relaxed;
}

}  // namespace

void Talker::set_neutral(const Motion& neutral) {
  const std::scoped_lock lock(mutex_);
  neutral_ = shown_ = neutral;
}

double Talker::say(Sound sound, std::vector<Motion> acts, Line line) {
  const std::scoped_lock lock(mutex_);
  const Speaker::Turn turn = speaker_.play(std::move(sound.speaker));
  scenes_[turn.id] = {std::move(acts), std::move(line)};
  return turn.start;
}

void Talker::watch_chat(bool on) {
  const std::scoped_lock lock(mutex_);
  if (on && !watching_) gaze_.notice();
  watching_ = on;
}

std::optional<Line> Talker::line(double now) const {
  const std::scoped_lock lock(mutex_);
  const std::optional<Speaker::Playing> playing = speaker_.playing(now);
  if (!playing) return std::nullopt;
  const auto scene = scenes_.find(playing->id);
  return scene == scenes_.end() ? std::nullopt : std::optional(scene->second.line);
}

Acting::Pose Talker::pose(double when) {
  const std::scoped_lock lock(mutex_);
  const float dt = static_cast<float>(std::clamp(when - posed_at_, 0.0, 0.1));
  posed_at_ = when;
  Doing doing = watching_ ? Doing::kThinking : Doing::kWaiting;
  Motion motion = speaking(when, doing);
  live(motion, when, dt, doing);
  return {motion, neutral_, false};
}

// ท่าของเสียงที่ได้ยินอยู่ รวมช่วงปิดปากหลังเสียงจบ แล้วกลับไปหน้านิ่ง
Motion Talker::speaking(double when, Doing& doing) {
  if (const std::optional<Speaker::Playing> playing = speaker_.playing(when + kMouthFirst)) {
    clip_ = playing->id;
    clip_start_ = when - playing->seconds;
    scenes_.erase(scenes_.begin(), scenes_.lower_bound(clip_ - kLinesKept));
    const auto scene = scenes_.find(clip_);
    if (scene != scenes_.end()) doing = scene->second.line.reading ? Doing::kReading : scene->second.line.coaxing ? Doing::kCoaxing : Doing::kTalking;
  }
  Motion motion = neutral_;
  int source = 0;
  if (const auto scene = scenes_.find(clip_); scene != scenes_.end()) {
    const std::vector<Motion>& acts = scene->second.acts;
    const double at = std::max(0.0, (when - clip_start_) * kSpeechRate);
    const std::size_t i = static_cast<std::size_t>(at);
    if (i + 1 < acts.size()) {
      motion = acts[i];
      add(motion, minus(acts[i + 1], acts[i]), static_cast<float>(at - static_cast<double>(i)));
      source = clip_;
    }
  }
  if (source != acting_) {
    acting_ = source;
    jump_ = minus(shown_, motion);
    jumped_at_ = when;
  }
  const Eigen::Vector3f angles = motion.angles + jump_.angles * (1 - eased((when - jumped_at_) / kHeadJoinTime));
  add(motion, jump_, 1 - eased((when - jumped_at_) / (source == 0 ? kSettleTime : kJoinTime)));
  motion.angles = angles;
  shown_ = motion;
  return motion;
}

void Talker::live(Motion& motion, double when, float dt, Doing doing) {
  const auto wave = [when](double seconds, double phase) { return static_cast<float>(std::sin(2 * std::numbers::pi * when / seconds + phase)); };
  motion.angles += Eigen::Vector3f(0.15f * wave(5.3, 0) + 0.08f * wave(2.9, 1), 0.25f * wave(7.9, 2) + 0.1f * wave(3.7, 0.5), 0.8f * wave(9.7, 1) + 0.3f * wave(4.3, 3));
  motion.shift.x() += 0.008f * wave(6.1, 0) + 0.004f * wave(3.3, 2);
  gaze_.move(motion, when, dt, doing);
}

}  // namespace cloneface
