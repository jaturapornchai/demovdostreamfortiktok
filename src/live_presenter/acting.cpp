#include "live_presenter/acting.h"

#include <Eigen/Geometry>
#include <algorithm>
#include <cmath>
#include <numbers>
#include <string_view>

namespace cloneface {
namespace {

// กรอบหน้าจากกล้อง ค่าเดียวกับที่ LivePortrait ใช้กับวิดีโอ ไม่หมุนตาม โมเดลจึงเห็นหัวเอียง
constexpr float kFaceScale = 2.2f, kFaceRaise = 0.1f;
// กรอบตามหน้า: โยกภายในระยะนี้ (ต่อขนาดกรอบ) กรอบแทบอยู่กับที่
constexpr float kFreeMove = 0.08f, kFreeZoom = 0.12f;
constexpr float kDriftTime = 8.0f, kCatchTime = 0.25f, kLongGap = 1.0f;  // วินาที

constexpr float kCalmTurn = 15;  // องศา
constexpr double kCalmTime = 1.0, kPatience = 4.0;  // วินาที
constexpr float kSettleTime = 0.5f;
constexpr std::size_t kCalmSamples = 10;

// เกินช่วงนี้โมเดลเริ่มวาดเพี้ยน จึงค่อยๆ ต้านก่อนถึง
const Eigen::Array3f kTurnLimit(30, 45, 35);
const Eigen::Array3f kShiftLimit(0.25f, 0.20f, 1);
constexpr float kZoomLimit = 0.25f;

constexpr double kHold = 0.4;
constexpr float kEnterTime = 0.4f, kLeaveTime = 0.8f;

float shape(const FaceObservation& face, std::string_view name) {
  return face.blendshapes[static_cast<std::size_t>(std::find(kBlendshapeNames.begin(), kBlendshapeNames.end(), name) - kBlendshapeNames.begin())];
}

float eased(float excess, float dt) { return excess * (1 - std::exp(-dt / kCatchTime)); }

// ต้านจนไม่เกิน limit แต่ค่าน้อยๆ แทบไม่เปลี่ยน
template <typename T>
auto softened(const T& value, const T& limit) {
  return limit * (value / limit).tanh();
}

// ระหว่าง a กับ b
Motion between(const Motion& a, const Motion& b, float share) {
  Motion result = a;
  result.angles += share * (b.angles - a.angles);
  result.shift += share * (b.shift - a.shift);
  result.scale += share * (b.scale - a.scale);
  result.expression += share * (b.expression - a.expression);
  result.eyes += share * (b.eyes - a.eyes);
  return result;
}

Motion average(const std::vector<Motion>& samples) {
  Motion sum = samples.front();
  for (std::size_t i = 1; i < samples.size(); ++i) {
    sum.angles += samples[i].angles;
    sum.shift += samples[i].shift;
    sum.scale += samples[i].scale;
    sum.expression += samples[i].expression;
    sum.eyes += samples[i].eyes;
  }
  const float share = 1 / static_cast<float>(samples.size());
  sum.angles *= share;
  sum.shift *= share;
  sum.scale *= share;
  sum.expression *= share;
  sum.eyes *= share;
  return sum;
}

}  // namespace

bool is_calm(const FaceObservation& face) {
  const Eigen::Vector3f forward = face.pose.block<3, 1>(0, 2).normalized();
  const float yaw = std::atan2(forward.x(), forward.z()) * 180 / std::numbers::pi_v<float>;
  const auto either = [&face](std::string_view left, std::string_view right) { return std::max(shape(face, left), shape(face, right)); };
  return std::abs(yaw) < kCalmTurn && shape(face, "jawOpen") < 0.1f && shape(face, "mouthPucker") < 0.5f && either("mouthSmileLeft", "mouthSmileRight") < 0.3f &&
         either("eyeBlinkLeft", "eyeBlinkRight") < 0.45f && shape(face, "browInnerUp") < 0.6f && either("browOuterUpLeft", "browOuterUpRight") < 0.5f &&
         either("browDownLeft", "browDownRight") < 0.5f;
}

FaceCrop FaceFollower::follow(const std::vector<cv::Point3f>& points, double seconds) {
  const FaceCrop face = crop_face(points, kFaceScale, kFaceRaise, false);
  const float dt = static_cast<float>(seconds - seconds_);
  seconds_ = seconds;
  if (!crop_ || dt > kLongGap) {
    crop_ = face;
    return *crop_;
  }
  const float drift = 1 - std::exp(-dt / kDriftTime);
  const cv::Point2f away = (face.center - crop_->center) / crop_->size;
  const float distance = std::hypot(away.x, away.y);
  const float catch_up = distance > kFreeMove ? eased(1 - kFreeMove / distance, dt) : 0;
  crop_->center += away * crop_->size * std::max(drift, catch_up);
  const float zoom = std::log(face.size / crop_->size);
  const float zoom_catch = std::abs(zoom) > kFreeZoom ? eased(1 - kFreeZoom / std::abs(zoom), dt) : 0;
  crop_->size *= std::exp(zoom * std::max(drift, zoom_catch));
  return *crop_;
}

Acting::Acting() : turn_{1.5f, 0.15f}, place_{1.2f, 20}, expression_{3, 40} {}

void Acting::calibrate() {
  neutral_.reset();
  settled_ = false;
  samples_.clear();
  watched_from_ = calm_from_ = 0;
  strength_ = 0;
}

void Acting::set_neutral(const Motion& neutral) {
  neutral_ = goal_ = latest_ = neutral;
  settled_ = true;
  strength_ = 0;
  turn_.reset();
  place_.reset();
  expression_.reset();
}

void Acting::observe(const Motion& seen, bool calm, double seconds) {
  latest_ = seen;
  seen_at_ = seconds;
  if (settled_) return;
  if (watched_from_ == 0) watched_from_ = seconds;
  // รอนานแล้วใช้หน้าเท่าที่เห็นไปก่อน เพราะบางคนหน้านิ่งก็ไม่เข้าเกณฑ์ เช่น หนวดบังปาก
  if (!calm && (neutral_ || seconds - watched_from_ < kPatience)) {
    samples_.clear();
    return;
  }
  if (samples_.empty()) {
    calm_from_ = seconds;
    all_calm_ = true;
  }
  all_calm_ = all_calm_ && calm;
  samples_.push_back(seen);
  if (seconds - calm_from_ >= kCalmTime && samples_.size() >= kCalmSamples) {
    if (neutral_) {
      goal_ = average(samples_);
    } else {
      set_neutral(average(samples_));
      latest_ = seen;
    }
    settled_ = all_calm_;
    samples_.clear();
  }
}

Acting::Pose Acting::pose(double seconds) {
  if (!neutral_) return {{}, {}, true};
  const float dt = std::clamp(static_cast<float>(seconds - posed_at_), 1e-3f, 0.1f);
  posed_at_ = seconds;
  neutral_ = between(*neutral_, goal_, 1 - std::exp(-dt / kSettleTime));
  const bool present = seen_at_ > 0 && seconds - seen_at_ < kHold;
  strength_ = std::clamp(strength_ + (present ? dt / kEnterTime : -dt / kLeaveTime), 0.0f, 1.0f);
  if (strength_ == 0) return {*neutral_, *neutral_, true};

  const Eigen::ArrayXf turn = turn_((latest_.angles - neutral_->angles).array(), dt);
  Eigen::ArrayXf place(4);
  place << (latest_.shift - neutral_->shift).array(), std::log(latest_.scale / neutral_->scale);
  place = place_(place, dt);
  const KeyPoints change = latest_.expression - neutral_->expression;
  const Eigen::ArrayXf expression = expression_(Eigen::Map<const Eigen::ArrayXf>(change.data(), change.size()), dt);

  const float share = strength_ * strength_ * (3 - 2 * strength_);
  Pose result{*neutral_, *neutral_, false};
  result.now.angles.array() += share * softened<Eigen::Array3f>(turn, kTurnLimit);
  result.now.shift.array() += share * softened<Eigen::Array3f>(place.head<3>(), kShiftLimit);
  result.now.scale *= std::exp(share * kZoomLimit * std::tanh(place[3] / kZoomLimit));
  Eigen::Map<Eigen::ArrayXf>(result.now.expression.data(), result.now.expression.size()) += share * expression;
  result.now.eyes += share * (latest_.eyes - neutral_->eyes);
  return result;
}

}  // namespace cloneface
