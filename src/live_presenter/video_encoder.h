#pragma once

#include <condition_variable>
#include <cstdint>
#include <deque>
#include <exception>
#include <functional>
#include <mutex>
#include <opencv2/core.hpp>
#include <thread>
#include <vector>

namespace cloneface {

// บีบภาพเป็นวิดีโอ H.264 ด้วยวงจรบนการ์ดจอ ทำงานบน thread ของตัวเอง
class VideoEncoder {
 public:
  struct Format {
    cv::Size size;       // เลขคู่ทั้งสองด้าน
    int rate = 60;       // ภาพต่อวินาที
    int megabits = 6;    // ต่อวินาที
  };
  struct Picture {
    double when;
    bool key;            // เริ่มถอดรหัสจากภาพนี้ได้ มีค่าตั้งต้นของวิดีโอนำหน้า
    std::vector<std::uint8_t> bytes;  // H.264 แบบ Annex B หนึ่งภาพ
  };
  // เรียกจาก thread ของตัวบีบ ตามลำดับที่ส่งเข้ามา
  using Receive = std::function<void(Picture)>;

  VideoEncoder(Format format, Receive receive);

  // picture เป็น BGR ห้ามแก้หลังส่ง key คือขอให้เริ่มถอดรหัสจากภาพนี้ได้
  void encode(cv::Mat picture, double when, bool key);
  // โยนข้อผิดพลาดของ thread
  void check() const;

 private:
  struct Waiting {
    cv::Mat picture;
    double when;
    bool key;
  };

  void run(std::stop_token stop);

  const Format format_;
  const Receive receive_;
  mutable std::mutex mutex_;
  std::condition_variable_any changed_;
  std::deque<Waiting> waiting_;
  std::exception_ptr failure_;
  std::jthread thread_;  // ท้ายสุด จึงหยุดก่อนของอื่นถูกทำลาย
};

}  // namespace cloneface
