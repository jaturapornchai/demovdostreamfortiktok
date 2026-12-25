#include "live_face/arms.h"

#include <Eigen/Cholesky>
#include <algorithm>
#include <cmath>

namespace cloneface {
namespace {

using Eigen::Matrix3f;
using Eigen::Quaternionf;
using Eigen::Vector3f;

constexpr Eigen::Index kMeasures = 3 + 6 + 3 * kFingers * kFingerBones;
constexpr float kHold = 0.30f;        // หายจากภาพไม่ถึงเท่านี้ค้างท่าเดิมไว้
constexpr float kRaise = 16.0f;       // ความแข็งของสปริง (ต่อวินาที) ที่ยกแขนตามเมื่อเริ่มเห็นแขน
constexpr float kLower = 5.2f;        // ปล่อยแขนตกเท่าแท่งยาว 0.55 เมตรแกว่งจากปลาย: รากของ 1.5 g / ความยาว
constexpr float kFollow = 62.0f;      // ความแข็งของสปริงที่ไล่ตามค่าจากกล้องระหว่างสองภาพ
constexpr float kSwitch = 0.09f;      // เวลาที่สลับระหว่างค่าจากมือกับค่าจากแขน
constexpr float kMinVisible = 0.5f;   // ศอกและข้อมือชัดกว่านี้จึงเชื่อ
constexpr float kMaxFingerBend = 1.75f;
constexpr float kFoldedElbow = 0.60f;  // มุมในข้อศอกแคบสุดที่คนพับได้ (ราว 145 องศาจากเหยียดตรง)
constexpr float kWristBend = 1.35f, kWristTilt = 0.65f;  // ข้อมือพับหน้าหลัง และเอียงข้าง
// จุดหมุนหลังคาง: ในหน้ามาตรฐานของ MediaPipe (ซม.) และในตัวละคร (เมตร) ห่างจากตาเท่ากัน
const Vector3f kNeckInFace(0, -4.4f, -5.5f), kNeck(0, 0.233f, 0.009f);

// แกนภาพ (y ลง, z ออกจากกล้อง) เป็นแกนตัวละคร (y ขึ้น, z เข้าหากล้อง)
Vector3f to_actor(const Vector3f& p) { return {p.x(), -p.y(), -p.z()}; }

// มืออยู่ตรงไหนหน้ากล้อง จึงฉายจุดสามมิติลงตรงกับจุดในภาพที่สุด
Vector3f locate(const HandObservation& hand, cv::Size image) {
  const float focal = static_cast<float>(image.height) / 2 / std::tan(kVerticalFov / 2);
  Matrix3f normal = Matrix3f::Zero();
  Vector3f right = Vector3f::Zero();
  for (std::size_t i = 0; i < kHandPoints; ++i) {
    const float u = (hand.points[i].x - static_cast<float>(image.width) / 2) / focal;
    const float v = (hand.points[i].y - static_cast<float>(image.height) / 2) / focal;
    const Vector3f& w = hand.world[i];
    for (const auto& [row, value] : {std::pair{Vector3f(1, 0, -u), u * w.z() - w.x()}, std::pair{Vector3f(0, 1, -v), v * w.z() - w.y()}}) {
      normal += row * row.transpose();
      right += row * value;
    }
  }
  return normal.ldlt().solve(right);
}

Quaternionf turn_to(const Vector3f& from, const Vector3f& to) { return Quaternionf::FromTwoVectors(from, to); }

const Vector3f kTorso(0, -0.14f, -0.01f), kTorsoRadii(0.21f, 0.34f, 0.17f);

// ระยะที่ต้องดันจุดออกมาให้พ้นทรงรี ศูนย์เมื่ออยู่นอกแล้ว
Vector3f push_out(const Vector3f& p, const Vector3f& center, const Vector3f& radii, bool forward = true) {
  const Vector3f q = p - center;
  const float inside = (q.array() / radii.array()).matrix().norm();
  if (inside >= 1) return Vector3f::Zero();
  Vector3f away = (q.array() / radii.array().square()).matrix();
  if (forward) away.z() = std::max(away.z(), 0.0f) + 0.35f * away.norm() + 1e-3f;  // มือมาจากด้านหน้า จึงดันกลับไปด้านหน้า
  return away.normalized() * (1 - inside) * radii.minCoeff();
}
// ลำตัวต่ำกว่าอกหนาเท่าเดิมลงไปถึงสะโพก
Vector3f push_off_torso(const Vector3f& p, bool forward = true) {
  return push_out({p.x(), std::max(p.y(), kTorso.y()), p.z()}, kTorso, kTorsoRadii, forward);
}

// หาท่าต้นแขนและปลายแขนที่ข้อมือไปถึง goal ศอกอยู่ทางที่เห็น ถ้าไม่เห็นให้ตกลงและกางออกเล็กน้อย
void bend(Side side, const Vector3f& goal, const Vector3f& seen_elbow, ArmPose& pose) {
  const ArmSkeleton& rest = arm_skeleton(side);
  const Vector3f upper = rest.elbow - rest.shoulder, lower = rest.wrist - rest.elbow;
  const float a = upper.norm(), b = lower.norm();
  const Vector3f line = goal - rest.shoulder;
  const float nearest = std::sqrt(a * a + b * b - 2 * a * b * std::cos(kFoldedElbow));
  const float distance = std::clamp(line.norm(), nearest, 0.998f * (a + b));
  const Vector3f direction = line.normalized();
  const auto beside = [&](const Vector3f& p) { return Vector3f(p - p.dot(direction) * direction); };
  // แขนที่เกือบเหยียดตรงบอกทางของศอกไม่ได้ ค่าที่เห็นจึงเล็กลงเองจนศอกกลับไปตกตามธรรมชาติ
  const Vector3f natural(side == kLeftSide ? 0.55f : -0.55f, -1.0f, -0.35f);
  const Vector3f outward = ((1 - 0.95f * seen_elbow.norm()) * beside(natural) + 4 * beside(seen_elbow)).normalized();
  const float cosine = std::clamp((a * a + distance * distance - b * b) / (2 * a * distance), -1.0f, 1.0f);
  const Vector3f elbow = a * (cosine * direction + std::sqrt(1 - cosine * cosine) * outward);
  pose.upper = turn_to(upper, elbow);
  const Quaternionf lifted = turn_to(pose.upper * lower, distance * direction - elbow) * pose.upper;
  pose.forearm = pose.upper.conjugate() * lifted;
}

// ข้อมือพับและเอียงได้จำกัด ส่วนการบิดมาจากปลายแขนและไหล่จึงปล่อยไว้
Quaternionf limit_wrist(Side side, const Quaternionf& hand) {
  const ArmSkeleton& rest = arm_skeleton(side);
  const Vector3f along = (rest.wrist - rest.elbow).normalized();
  Quaternionf twist(hand.w(), 0, 0, 0);
  twist.vec() = hand.vec().dot(along) * along;
  if (twist.norm() < 1e-4f) return hand;
  twist.normalize();
  const Eigen::AngleAxisf swing(hand * twist.conjugate());
  Vector3f turn = swing.axis() * (swing.angle() > 3.14159265f ? swing.angle() - 6.2831853f : swing.angle());
  const Vector3f hinge = twist * rest.hand_axes.col(1);  // พับหน้าหลังรอบแกนขวางฝ่ามือ
  const float bent = turn.dot(hinge), tilted = (turn - bent * hinge).norm();
  const float over = std::hypot(bent / kWristBend, tilted / kWristTilt);
  if (over > 1) turn /= over;
  const float angle = turn.norm();
  return (angle > 1e-5f ? Quaternionf(Eigen::AngleAxisf(angle, turn / angle)) : Quaternionf::Identity()) * twist;
}

}  // namespace

Eigen::ArrayXf measure_hand(const HandObservation& hand, Side side, const Vector3f& neck, cv::Size image) {
  Eigen::ArrayXf result(kMeasures);
  const auto at = [&](std::size_t i) { return to_actor(hand.world[i]); };
  const Vector3f wrist = to_actor(hand.world[0] + locate(hand, image));
  result.head<3>() = kNeck + wrist - neck;
  const Matrix3f axes = hand_axes(at(0), at(9), at(5), at(17), side);
  result.segment<3>(3) = axes.col(0);
  result.segment<3>(6) = axes.col(1);
  for (std::size_t bone = 0; bone < kFingers * kFingerBones; ++bone) {
    const std::size_t root = 1 + bone / kFingerBones * 4 + bone % kFingerBones;
    result.segment<3>(9 + 3 * static_cast<Eigen::Index>(bone)) = axes.transpose() * (at(root + 1) - at(root)).normalized();
  }
  return result;
}

Eigen::ArrayXf measure_arm(const ArmObservation& arm, Side side) {
  const ArmSkeleton& rest = arm_skeleton(side);
  const float upper = (rest.elbow - rest.shoulder).norm(), lower = (rest.wrist - rest.elbow).norm();
  // คนกับตัวละครแขนยาวไม่เท่ากัน จึงใช้แต่ทิศ
  Vector3f elbow = rest.shoulder + upper * to_actor(arm.elbow - arm.shoulder).normalized();
  for (int round = 0; round < 6; ++round) {  // ตัวละครอาจตัวหนากว่า ศอกจึงต้องกางให้พ้นลำตัว
    elbow += push_off_torso(elbow, false);
    elbow = rest.shoulder + upper * (elbow - rest.shoulder).normalized();
  }
  Eigen::ArrayXf result(kMeasures + 3);
  result.head<3>() = elbow + lower * to_actor(arm.wrist - arm.elbow).normalized();
  const Matrix3f axes = hand_axes(to_actor(arm.wrist), to_actor((arm.index + arm.little) / 2), to_actor(arm.index), to_actor(arm.little), side);
  result.segment<3>(3) = axes.col(0);
  result.segment<3>(6) = axes.col(1);
  const ArmSkeleton relaxed = posed(side, resting_arm(side));
  const Matrix3f hand = hand_axes(relaxed.wrist, relaxed.fingers[2][0], relaxed.fingers[1][0], relaxed.fingers[4][0], side);
  for (std::size_t f = 0; f < kFingers; ++f) {
    for (std::size_t b = 0; b < kFingerBones; ++b) {
      result.segment<3>(9 + 3 * static_cast<Eigen::Index>(f * kFingerBones + b)) =
          hand.transpose() * (relaxed.fingers[f][b + 1] - relaxed.fingers[f][b]).normalized();
    }
  }
  result.tail<3>() = (elbow - rest.shoulder).normalized();
  return result;
}

ArmPose reach(Side side, const Eigen::ArrayXf& measured, const Vector3f& elbow) {
  const ArmSkeleton& rest = arm_skeleton(side);
  Matrix3f axes;
  axes.col(0) = measured.segment<3>(3).matrix().normalized();
  const Vector3f across = measured.segment<3>(6).matrix();
  axes.col(1) = (across - across.dot(axes.col(0)) * axes.col(0)).normalized();
  axes.col(2) = axes.col(0).cross(axes.col(1)) * (side == kLeftSide ? 1.0f : -1.0f);
  const Quaternionf hand(Matrix3f(axes * rest.hand_axes.transpose()));

  ArmPose pose;
  for (std::size_t f = 0; f < kFingers; ++f) {
    Quaternionf turned = Quaternionf::Identity();  // หมุนไปแล้วเท่าไรในแกนของมือท่าห้อยแขน
    for (std::size_t b = 0; b < kFingerBones; ++b) {
      const std::size_t bone = f * kFingerBones + b;
      const Vector3f seen = rest.hand_axes * measured.segment<3>(9 + 3 * static_cast<Eigen::Index>(bone)).matrix();
      Eigen::AngleAxisf step(turn_to(turned * (rest.fingers[f][b + 1] - rest.fingers[f][b]), seen));
      step.angle() = std::min(step.angle(), kMaxFingerBend);
      const Quaternionf next = Quaternionf(step) * turned;
      pose.fingers[bone] = turned.conjugate() * next;
      turned = next;
    }
  }

  // มือทะลุหน้าหรือตัวได้เพราะระยะจากกล้องเดียวคลาดเคลื่อน จึงดันออกมาจนแตะพอดี
  Vector3f wrist = measured.head<3>().matrix();
  for (int round = 0; round < 8; ++round) {
    bend(side, wrist, elbow, pose);
    pose.hand = limit_wrist(side, (pose.upper * pose.forearm).conjugate() * hand);
    const ArmSkeleton at = posed(side, pose);
    Vector3f push = Vector3f::Zero();
    const auto keep = [&](const Vector3f& joint) {
      for (const Vector3f& out : {push_off_torso(joint), push_out(joint, {0, 0.300f, 0.005f}, {0.092f, 0.135f, 0.128f})}) {
        if (out.squaredNorm() > push.squaredNorm()) push = out;
      }
    };
    keep(at.wrist);
    for (const auto& finger : at.fingers) {
      for (const Vector3f& joint : finger) keep(joint);
    }
    if (push.squaredNorm() < 1e-8f) break;
    wrist = at.wrist + push;
  }
  return pose;
}

void ArmPerformer::Source::see(const Eigen::ArrayXf& measured, double seconds) {
  if (seconds - seen > kHold) filter.reset();
  target = filter(measured, static_cast<float>(std::clamp(seconds - seen, 0.005, 0.1)));
  seen = seconds;
}

bool ArmPerformer::Source::fresh(double seconds) const { return seconds - seen < kHold; }

void ArmPerformer::Source::follow(float dt, bool jump) {
  if (jump || shown.size() == 0) {
    shown = target;
    speed = Eigen::ArrayXf::Zero(target.size());
    return;
  }
  const float decay = std::exp(-kFollow * dt);
  const Eigen::ArrayXf away = shown - target, pull = (speed + kFollow * away) * dt;
  shown = target + (away + pull) * decay;
  speed = (speed - kFollow * pull) * decay;
}

void ArmPerformer::Spring::pull(float goal, float stiffness, float dt) {
  const float decay = std::exp(-stiffness * dt), away = value - goal, drag = (speed + stiffness * away) * dt;
  value = goal + (away + drag) * decay;
  speed = (speed - stiffness * drag) * decay;
}

void ArmPerformer::observe(const std::vector<HandObservation>& hands, const std::optional<BodyObservation>& body,
                           const std::optional<FaceObservation>& face, cv::Size image, double seconds) {
  if (body) {
    for (const Side side : {kLeftSide, kRightSide}) {
      const ArmObservation& arm = body->arms[side];
      if (std::min(arm.visible[1], arm.visible[2]) > kMinVisible) arms_[side].body.see(measure_arm(arm, side), seconds);
    }
  }
  if (face) {
    const Vector3f neck = (face->pose * kNeckInFace.homogeneous()).head<3>() / 100;
    neck_ = neck_ ? Vector3f(*neck_ + 0.35f * (neck - *neck_)) : neck;
  }
  if (!neck_) return;

  // แต่ละข้างใช้มือที่มั่นใจที่สุด ถ้าโมเดลบอกว่าเป็นข้างเดียวกันทั้งคู่ มือที่อยู่ซ้ายกว่าคือข้างซ้าย
  std::array<const HandObservation*, 2> chosen{};
  if (hands.size() == 2 && hands[0].left == hands[1].left) {
    const bool first_is_left = hands[0].points[9].x > hands[1].points[9].x;  // ภาพไม่กลับกระจก
    chosen = {&hands[first_is_left ? 0 : 1], &hands[first_is_left ? 1 : 0]};
  } else {
    for (const HandObservation& hand : hands) chosen[hand.left ? kLeftSide : kRightSide] = &hand;
  }
  for (const Side side : {kLeftSide, kRightSide}) {
    if (chosen[side]) arms_[side].hand.see(measure_hand(*chosen[side], side, *neck_, image), seconds);
  }
}

LimbPose ArmPerformer::pose(double seconds) {
  const auto dt = static_cast<float>(std::clamp(seconds - posed_, 0.0, 0.1));
  posed_ = seconds;
  const auto ease = [dt](float& value, bool on, float time) { value += ((on ? 1.0f : 0.0f) - value) * (1 - std::exp(-dt / time)); };
  LimbPose result = resting_limbs();
  for (const Side side : {kLeftSide, kRightSide}) {
    Arm& arm = arms_[side];
    const bool hand = arm.hand.fresh(seconds), body = arm.body.fresh(seconds), visible = hand || body;
    const bool start = arm.share.value < 0.02f && visible;
    if (start) {
      arm.by_hand = hand ? 1.0f : 0.0f;
      arm.elbow = body ? 1.0f : 0.0f;
    }
    arm.share.pull(visible ? 1.0f : 0.0f, visible ? kRaise : kLower, dt);
    if (visible) {  // ไม่เห็นทั้งคู่ให้แขนลดลงจากท่าสุดท้าย
      ease(arm.by_hand, hand, kSwitch);
      ease(arm.elbow, body, kSwitch);
    }
    arm.hand.follow(dt, start || arm.by_hand < 0.02f);
    arm.body.follow(dt, start || arm.elbow < 0.02f);
    const float share = std::clamp(arm.share.value, 0.0f, 1.0f);
    if (share <= 0.002f) continue;
    const Vector3f elbow = arm.body.shown.size() > 0 ? Vector3f(arm.body.shown.tail<3>().matrix().normalized()) : Vector3f::Zero();
    ArmPose pose;
    if (arm.by_hand > 0.01f) pose = reach(side, arm.hand.shown, arm.elbow * elbow);
    if (arm.by_hand < 0.99f) {
      const ArmPose by_body = reach(side, arm.body.shown, elbow);
      pose = arm.by_hand > 0.01f ? blend(by_body, pose, arm.by_hand) : by_body;
    }
    result[side] = blend(result[side], pose, share);
  }
  return result;
}

}  // namespace cloneface
