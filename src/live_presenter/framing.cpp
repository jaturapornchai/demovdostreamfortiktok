#include "live_presenter/framing.h"

#include <algorithm>

namespace cloneface {
namespace {

constexpr double kStay = 5;       // วินาที อย่างน้อยก่อนเปลี่ยนภาพอีกครั้ง
constexpr float kQuickness = 1.7f;  // ต่อวินาที ใช้ราว 3 วินาทีกว่าจะนิ่ง
constexpr float kLongest = 0.1f;  // วินาที ภาพที่หายไปนานไม่ทำให้กล้องกระโดด

// เร่งแล้วผ่อนโดยไม่เลยเป้า
void ease(float& value, float& speed, float aim, float dt) {
  speed += (kQuickness * kQuickness * (aim - value) - 2 * kQuickness * speed) * dt;
  value += speed * dt;
}

}  // namespace

Framing::Shot Framing::follow(const Shot& wanted, double now) {
  if ((wanted.closeup != aim_.closeup || wanted.low != aim_.low) && now - aimed_at_ >= kStay) {
    aim_ = wanted;
    aimed_at_ = now;
  }
  const float dt = at_ > 0 ? std::clamp(static_cast<float>(now - at_), 0.0f, kLongest) : 0;
  at_ = now;
  ease(shot_.closeup, speed_.closeup, aim_.closeup, dt);
  ease(shot_.low, speed_.low, aim_.low, dt);
  return shot_;
}

}  // namespace cloneface
