#pragma once

namespace cloneface {

// มีคนดูอยู่จริงไหม ไม่มีก็ไม่ต้องวาด คิด หรือพูด และไม่ต้องจองหน่วยความจำไว้
class Audience {
 public:
  // วินาที เปิดหน้าไว้นานเท่านี้แล้วยังไม่กดเข้าดู ถือว่าไม่ได้ดู
  static constexpr double kDoor = 60;
  // วินาที เก็บโมเดลไว้เผื่อคนที่โหลดหน้าใหม่หรือเน็ตหลุดกลับมา นานกว่านี้คืนหน่วยความจำ
  static constexpr double kLinger = 30;

  // viewers คือหน้าเว็บที่ต่ออยู่ arrivals คือจำนวนครั้งที่มีหน้าเว็บต่อเข้ามา
  void follow(int viewers, int arrivals, double now);
  void enter() { entered_ = true; }

  bool watching() const { return entered_; }  // มีคนกดเข้าดูแล้ว
  bool looking() const { return looking_; }   // มีคนเห็นภาพอยู่ รวมคนที่เพิ่งเปิดหน้าเข้ามา
  bool needed() const { return needed_; }     // ต้องมีโมเดลพร้อมใช้

 private:
  bool entered_ = false, looking_ = false, needed_ = false;
  int arrivals_ = 0;
  double arrived_at_ = 0, looked_at_ = 0;
};

}  // namespace cloneface
