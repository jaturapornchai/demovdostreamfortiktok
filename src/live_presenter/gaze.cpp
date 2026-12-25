#include "live_presenter/gaze.h"

#include <algorithm>
#include <cmath>

namespace cloneface {
namespace {

using Face = Eigen::Array<float, 5, 1>;  // ยกคิ้ว คิ้วด้านในยก ยิ้ม หรี่ตา (ติดลบคือตาใส) เอียงคอ (องศา)
const Face kWarm{{2, 1, 0.45f, -3, 0}}, kBusy{{0, 0, 0.3f, 0, 0}}, kCoax{{5, 3, 0.9f, -5, 3}};
constexpr float kFlash = 7;

constexpr double kShutting = 0.07, kShut = 0.04, kOpening = 0.14;
constexpr float kEyeTime = 0.04f, kHeadTime = 0.22f, kFaceTime = 0.35f;  // วินาที ตาไปก่อน หัวและสีหน้าตาม
constexpr double kCoaxLeft = 1, kFlashTime = 0.45;
// ท่ามองจอซึ่งอยู่ใต้กล้อง: ก้มเงย หันข้าง เอียง (องศา)
const Eigen::Vector3f kScreenTurn(0.4f, 0.8f, 1.5f);
constexpr float kLineStart = -7, kLineEnd = 3, kFirstLine = -7, kLastLine = -9.5f;  // ทิศลูกตาตอนไล่อ่านแชท

// มองกล้องและมองจอนานเท่าไร (วินาที) ตามสิ่งที่ทำอยู่ คนขายมองลูกค้าเป็นหลัก แต่อ่านแชทไปด้วย
struct Rhythm {
  double camera_least, camera_most, screen_least, screen_most;
};
constexpr Rhythm rhythm(Doing doing) {
  switch (doing) {
    case Doing::kThinking: return {0.8, 1.4, 1.2, 2.2};
    case Doing::kReading: return {0.4, 0.8, 1.4, 2.4};
    case Doing::kTalking: return {2, 4, 0.7, 1.3};
    case Doing::kCoaxing: return {3, 5, 0, 0};
    default: return {2, 3.5, 0.9, 1.8};
  }
}

float eased(double share) {
  const float t = static_cast<float>(std::clamp(share, 0.0, 1.0));
  return t * t * (3 - 2 * t);
}

float approach(float dt, float time) { return 1 - std::exp(-dt / time); }

// จุดของ LivePortrait ที่ขยับลูกตา คิ้ว และมุมปาก ขนาดจากเครื่องมือแต่งหน้าของผู้สร้าง (update_delta_new ใน gradio)
void turn_eyes(KeyPoints& face, float right, float up) {
  face(11, 0) += right * (right > 0 ? 0.0007f : 0.001f);
  face(15, 0) += right * (right > 0 ? 0.001f : 0.0007f);
  for (const int eye : {11, 15}) face(eye, 1) -= 0.0005f * up;
  for (const int lid : {13, 16}) face(lid, 1) -= 0.00015f * up;
}

void squint(KeyPoints& face, float amount) {
  for (const int eye : {11, 15}) face(eye, 1) += 0.001f * amount;
  for (const int lid : {13, 16}) face(lid, 1) -= 0.0003f * amount;
}

void raise_brows(KeyPoints& face, float whole, float inner) {
  face(1, 0) += 0.001f * inner;
  face(2, 0) -= 0.001f * inner;
  face(1, 1) += 0.001f * whole - 0.0003f * inner;
  face(2, 1) -= 0.001f * whole - 0.0003f * inner;
}

// ปากที่กำลังพูดยิ้มได้น้อยกว่าแก้มและตา ไม่อย่างนั้นปิดปากเสียง ม บ ป ไม่สนิท
void smile(KeyPoints& face, float eyes, float mouth) {
  face(20, 1) -= 0.01f * mouth;
  face(14, 1) -= 0.02f * mouth;
  face(17, 1) += 0.0065f * mouth;
  face(17, 2) += 0.003f * mouth;
  for (const int cheek : {13, 16}) face(cheek, 1) -= 0.00275f * eyes;
  for (const int cheek : {3, 7}) face(cheek, 1) -= 0.0035f * kWarm[2];  // คงที่ เพราะแก้มล่างขยับแล้วกรามกว้างๆ แคบๆ
}

}  // namespace

void Gaze::notice() {
  at_screen_ = false;
  look_until_ = 0;
}

// เปลี่ยนสิ่งที่ทำ: อ่านก็มองจอเลย เลิกอ่านหรือจะอ้อนก็เงยมาสบตาเลย นอกนั้นมองต่อตามจังหวะเดิม
void Gaze::start(double when, Doing doing) {
  const bool read = doing_ == Doing::kReading;
  doing_ = doing;
  if (doing == Doing::kReading || (doing == Doing::kThinking && !read)) notice();
  if (doing == Doing::kCoaxing || (read && doing == Doing::kTalking)) {
    at_screen_ = true;
    look_until_ = 0;
  }
  if (doing == Doing::kCoaxing && when > coaxed_at_ + kCoaxLeft) tilt_ = between(0, 1) < 0.5 ? -1.0f : 1.0f;
  if (doing == Doing::kTalking && between(0, 1) < 0.4) flash_at_ = when;
}

// ย้ายที่มอง
void Gaze::look(double when) {
  const Rhythm times = rhythm(doing_);
  at_screen_ = !at_screen_ && times.screen_most > 0;
  look_until_ = when + (at_screen_ ? between(times.screen_least, times.screen_most) : between(times.camera_least, times.camera_most));
  if (at_screen_) target_ = {kLineEnd, kFirstLine};
  fixed_until_ = 0;
  if (!at_screen_ && between(0, 1) < 0.4) flash_at_ = when;
  if (blink_at_ > when + 0.6 && between(0, 1) < 0.5) blink_at_ = when;  // คนเรามักกะพริบตาตอนเปลี่ยนที่มอง
}

// ลูกตาคนกระโดดไปทีละจุด: อ่านแชทไล่จากซ้ายไปขวาแล้วขึ้นบรรทัดใหม่ มองคนก็ย้ายไปมารอบดวงตา
void Gaze::fixate(double when) {
  if (at_screen_) {
    target_.x() += static_cast<float>(between(2, 3.5));
    if (target_.x() > kLineEnd) target_ = {kLineStart, target_.y() <= kLastLine ? kFirstLine : target_.y() - 0.8f};
    fixed_until_ = when + between(0.2, 0.34);
  } else {
    const float side = target_.x() > 0 ? -1.0f : 1.0f;  // สลับตาซ้ายกับตาขวาของคนดูทุกครั้ง สุ่มเฉยๆ แล้วบางทีได้จุดเดิมจนดูจ้องค้าง
    target_ = {side * static_cast<float>(between(0.6, 1.6)), static_cast<float>(between(-0.8, 1.2))};
    fixed_until_ = when + between(0.5, 1.6);
  }
}

// 1 ลืมตา 0 หลับสนิท
float Gaze::eyelids(double when) {
  const double t = when - blink_at_;
  if (t > kShutting + kShut + kOpening) blink_at_ = when + between(2.2, 5.5);
  if (t < 0) return 1;
  return t < kShutting ? 1 - eased(t / kShutting) : eased((t - kShutting - kShut) / kOpening);
}

float Gaze::brow_flash(double when) const {
  const double t = (when - flash_at_) / kFlashTime;
  return t < 0 || t > 1 ? 0 : kFlash * (t < 0.3 ? eased(t / 0.3) : 1 - eased((t - 0.3) / 0.7));
}

void Gaze::move(Motion& motion, double when, float dt, Doing doing) {
  if (doing == Doing::kWaiting && when < coaxed_at_ + kCoaxLeft) doing = Doing::kCoaxing;  // ยังอ้อนค้างอยู่หลังพูดจบ
  else if (doing == Doing::kCoaxing) coaxed_at_ = when;
  if (doing != doing_) start(when, doing);
  if (when > look_until_) look(when);
  if (when > fixed_until_) fixate(when);

  eyes_ += (target_ - eyes_) * approach(dt, kEyeTime);
  const float turned = !at_screen_ ? 0 : doing == Doing::kTalking ? 0.5f : 1.0f;  // เหลือบระหว่างพูดไม่ต้องหันทั้งหัว
  head_ += (turned - head_) * approach(dt, kHeadTime);
  Face goal = doing == Doing::kCoaxing ? kCoax : at_screen_ ? kBusy : kWarm;
  goal[4] *= tilt_;
  face_ += (goal - face_) * approach(dt, kFaceTime);

  motion.angles += head_ * kScreenTurn;
  motion.angles[2] += face_[4];
  turn_eyes(motion.expression, eyes_.x(), eyes_.y());
  squint(motion.expression, face_[3]);
  raise_brows(motion.expression, face_[0] + brow_flash(when), face_[1]);
  const float still = 1 - motion.relaxed;
  smile(motion.expression, face_[2], face_[2] * still * still);
  motion.eyes = Eigen::Array2f::Constant(eyelids(when));
}

}  // namespace cloneface
