#pragma once

#include <random>

#include <Eigen/Core>

#include "live_presenter/portrait.h"

namespace cloneface {

enum class Doing { kWaiting, kThinking, kReading, kTalking, kCoaxing };

// สายตาและแววตา: สลับมองกล้องกับอ่านแชทบนจอ ลูกตาไม่จ้องนิ่ง กะพริบตา และทำหน้าอ้อนตอนชวนซื้อ
class Gaze {
 public:
  // เหลือบดูจอเดี๋ยวนี้ เพราะมีข้อความใหม่
  void notice();
  // เติมสายตาลงในท่า เรียกตามลำดับเวลา dt คือวินาทีจากครั้งก่อน
  void move(Motion& motion, double when, float dt, Doing doing);

 private:
  void start(double when, Doing doing);
  void look(double when);
  void fixate(double when);
  float eyelids(double when);
  float brow_flash(double when) const;
  double between(double low, double high) { return std::uniform_real_distribution<double>(low, high)(random_); }

  std::mt19937 random_{std::random_device{}()};
  Doing doing_ = Doing::kWaiting;
  bool at_screen_ = false;
  double look_until_ = 0, fixed_until_ = 0, coaxed_at_ = -1e9, blink_at_ = 0, flash_at_ = -1e9;
  float tilt_ = 1;  // ข้างที่เอียงคอตอนอ้อน
  Eigen::Array2f target_ = Eigen::Array2f::Zero(), eyes_ = Eigen::Array2f::Zero();  // ทิศลูกตา (ขวา, ขึ้น)
  Eigen::Array<float, 5, 1> face_ = Eigen::Array<float, 5, 1>::Zero();
  float head_ = 0;  // 0 หันหากล้อง 1 หันหาจอ
};

}  // namespace cloneface
