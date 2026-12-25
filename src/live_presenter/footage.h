#pragma once

#include <condition_variable>
#include <cstddef>
#include <deque>
#include <exception>
#include <filesystem>
#include <mutex>
#include <opencv2/core.hpp>
#include <optional>
#include <random>
#include <stop_token>
#include <thread>
#include <vector>

namespace cloneface {

class FaceTracker;

// สับลำดับแบบสำรับไพ่: ครบทุกใบก่อนจึงเริ่มใหม่ และไม่ได้ใบเดิมสองครั้งติดกัน
class Deck {
 public:
  Deck(std::size_t cards, unsigned seed) : cards_(cards), random_(seed) {}
  std::size_t draw();

 private:
  std::size_t cards_;
  std::vector<std::size_t> left_;
  std::optional<std::size_t> last_;
  std::mt19937 random_;
};

// วิดีโอของพิธีกรหลายตอนที่ต่อกันไม่รู้จบ ทุกตอนต้องเริ่มและจบที่ท่าเดียวกัน อ่านล่วงหน้าบน thread ของตัวเอง
class Footage {
 public:
  struct Frame {
    cv::Mat picture;                  // BGR
    cv::Mat flow;                     // CV_32FC2 แต่ละจุดเลื่อนจากภาพก่อนมาเท่าไร เทียบกับขนาดภาพ ว่างคือภาพแรก
    std::vector<cv::Point3f> points;  // จาก FaceTracker ว่างคือไม่เห็นหน้า
    std::size_t film = 0;             // เลขของตอน
  };
  static constexpr std::size_t kJoin = 8;  // ภาพท้ายตอนก่อนที่ผสมกับหัวตอนถัดไป

  Footage(std::vector<std::filesystem::path> films, std::filesystem::path face_model, unsigned seed = std::random_device{}());

  // ภาพถัดไป รอถ้ายังอ่านไม่ทัน โยนข้อผิดพลาดของ thread ที่อ่าน
  Frame next();

 private:
  void run(std::stop_token stop);
  void play(std::size_t film, FaceTracker& tracker, std::stop_token stop);
  void hand_over(cv::Mat picture, std::size_t film, FaceTracker& tracker, std::stop_token stop);

  const std::vector<std::filesystem::path> films_;
  const std::filesystem::path face_model_;
  Deck deck_;
  std::deque<cv::Mat> tail_;  // ท้ายตอนก่อน ยังไม่ได้ส่งออก
  cv::Mat before_;            // ภาพก่อนแบบเล็กสีเทา

  std::mutex mutex_;
  std::condition_variable_any changed_;
  std::deque<Frame> frames_;
  std::exception_ptr failure_;
  std::jthread thread_;  // ท้ายสุด จึงหยุดก่อนของอื่นถูกทำลาย
};

}  // namespace cloneface
