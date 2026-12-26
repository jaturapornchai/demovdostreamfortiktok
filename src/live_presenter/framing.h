#pragma once

namespace cloneface {

// กล้องที่ค่อยๆ เลื่อนเข้าหาสิ่งที่กำลังพูดถึงแล้วถอยกลับ ช้าพอให้รู้สึกว่ามีคนถือ ไม่ใช่หัวใหญ่ขึ้นเล็กลง
class Framing {
 public:
  struct Shot {
    float closeup;  // ขยายกี่เท่า
    float low;      // กล้องก้มลงหาของในมือ 0-1
  };
  static constexpr Shot kWide{1.03f, 0}, kFace{1.12f, 0}, kHands{1.15f, 0.8f};

  // เรียกทุกภาพตามลำดับเวลา wanted คือภาพที่เข้ากับสิ่งที่พูดอยู่ ซึ่งเปลี่ยนตามได้เมื่ออยู่ภาพเดิมนานพอแล้ว
  Shot follow(const Shot& wanted, double now);

 private:
  Shot aim_ = kWide, shot_ = kWide, speed_{0, 0};
  double aimed_at_ = 0, at_ = 0;
};

}  // namespace cloneface
