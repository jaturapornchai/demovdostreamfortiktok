#pragma once

#include <cstdint>
#include <deque>
#include <functional>
#include <mutex>
#include <optional>
#include <span>
#include <thread>
#include <vector>

namespace cloneface {

// ต่อเสียงพูดเป็นคิวบนเส้นเวลาที่เดินต่อเนื่อง จึงรู้ล่วงหน้าว่าจะได้ยินอะไรเมื่อไร และวาดปากรอไว้ได้
class Speaker {
 public:
  // ภายในเวลานี้จากปัจจุบันไม่มีอะไรเปลี่ยนแล้ว เสียงใหม่เริ่มเร็วสุดหลังจากนี้
  static constexpr double kSettled = 0.6;
  // เสียงช่วงสั้นๆ กับเวลาของ now_seconds ที่ควรเริ่มได้ยิน เรียกล่วงหน้าตามลำดับเวลาจาก thread อื่น ช่วงที่ไม่มีใครพูดไม่เรียก
  using Outlet = std::function<void(double when, std::span<const std::int16_t> samples)>;

  explicit Speaker(Outlet outlet = {});

  struct Turn {
    int id;        // เพิ่มขึ้นเรื่อยๆ เริ่มที่ 1
    double start;  // เวลาของ now_seconds ที่จะเริ่มได้ยิน
  };
  // ต่อท้ายคิว
  Turn play(std::vector<std::int16_t> samples);
  // ทิ้งที่จะเริ่มหลังจาก kSettled
  void drop_waiting();

  struct Playing {
    int id;
    double seconds;  // นับจากต้นเสียง
  };
  // ที่ได้ยิน ณ เวลา when ของ now_seconds ล่วงหน้าไม่เกิน kSettled จึงแน่นอน
  std::optional<Playing> playing(double when) const;
  // วินาทีของเสียงที่เหลืออยู่ในคิว รวมที่กำลังเล่น
  double remaining() const;
  // จำนวนที่ยังไม่เริ่มได้ยิน
  std::size_t waiting() const;

 private:
  // ตำแหน่งนับเป็นตัวอย่างเสียงจาก origin_
  struct Clip {
    int id;
    std::int64_t start;
    std::vector<std::int16_t> samples;
    std::int64_t end() const { return start + static_cast<std::int64_t>(samples.size()); }
  };

  void run(std::stop_token stop);
  void send_block();
  double heard_at(std::int64_t sample) const;
  std::int64_t sample_at(double when) const;

  const Outlet outlet_;
  const double origin_;
  mutable std::mutex mutex_;
  std::deque<Clip> clips_;
  std::int64_t sent_ = 0;
  int last_ = 0;
  std::jthread thread_;  // ท้ายสุด จึงหยุดก่อนของอื่นถูกทำลาย
};

}  // namespace cloneface
