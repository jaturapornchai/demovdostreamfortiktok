#pragma once

#include <condition_variable>
#include <cstddef>
#include <deque>
#include <exception>
#include <filesystem>
#include <memory>
#include <mutex>
#include <opencv2/core.hpp>
#include <stop_token>
#include <thread>
#include <vector>

#include "live_presenter/moves.h"
#include "live_presenter/reel.h"

namespace cloneface {

class FaceTracker;

// เล่นวิดีโอหลายตอนของพิธีกรไม่รู้จบ เลือกภาพให้ท่าตรงกับที่วางแผนไว้ อ่านล่วงหน้าบน thread ของตัวเอง
class Footage {
 public:
  struct Script {
    std::vector<Film> films;
    std::vector<Move> moves;
    CueSheet* cues = nullptr;  // ว่างคือไม่มีแผน อยู่แต่ท่าพัก
  };
  struct Frame {
    cv::Mat picture;                  // BGR
    cv::Mat flow;                     // CV_32FC2 แต่ละจุดเลื่อนจากภาพก่อนมาเท่าไร เทียบกับขนาดภาพ ว่างคือภาพแรก
    std::vector<cv::Point3f> points;  // จาก FaceTracker ว่างคือไม่เห็นหน้า
    MovePlanner::Place at;            // ภาพในวิดีโอ ระหว่างข้ามคือภาพที่เห็นชัดกว่า
  };

  Footage(Script script, std::filesystem::path face_model);
  ~Footage();

  // ภาพถัดไป ซึ่งจะเห็นตอน when ของ now_seconds รอถ้ายังอ่านไม่ทัน โยนข้อผิดพลาดของ thread ที่อ่าน
  Frame next(double when);
  // อ่านและวางทางเดินครบแล้ว next จะไม่ต้องรอนาน
  bool ready() const;

 private:
  void run(std::stop_token stop);
  void play(const MovePlanner::Leg& leg, std::stop_token stop);
  void hand_over(cv::Mat picture, const MovePlanner::Place& at, std::stop_token stop);
  // เวลาที่จะเห็นภาพถัดไปที่ยังไม่ได้เตรียม
  double due();

  const Script script_;
  const std::filesystem::path face_model_;
  std::vector<Reel> films_;
  std::unique_ptr<FaceTracker> tracker_;
  cv::Mat before_;  // ภาพก่อนแบบเล็กสีเทา

  mutable std::mutex mutex_;
  std::condition_variable_any changed_;
  std::deque<Frame> frames_;
  double asked_ = 0;  // เวลาของภาพล่าสุดที่ถูกหยิบไป
  std::exception_ptr failure_;
  std::jthread thread_;  // ท้ายสุด จึงหยุดก่อนของอื่นถูกทำลาย
};

}  // namespace cloneface
