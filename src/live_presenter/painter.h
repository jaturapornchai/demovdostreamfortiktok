#pragma once

#include <condition_variable>
#include <deque>
#include <exception>
#include <filesystem>
#include <functional>
#include <memory>
#include <mutex>
#include <opencv2/core.hpp>
#include <optional>
#include <string>
#include <thread>
#include <vector>

#include "live_presenter/acting.h"
#include "live_presenter/fine_skin.h"
#include "live_presenter/footage.h"
#include "live_presenter/portrait.h"

namespace cloneface {

// วาดพิธีกรบน thread แยก หน้าต่างจึงไม่ต้องรอโมเดล
class Painter {
 public:
  struct Cue {
    cv::Mat face;         // BGR ขนาด kFacePixels ว่างคือไม่เห็นหน้า
    Eigen::Array2f eyes;  // จาก eye_openness
    bool calm = false;
    double seconds = 0;   // เวลาที่ได้ภาพ
  };
  struct Frame {
    PaintedFace face;
    std::size_t person;
    double seconds;      // เวลาของ Cue ที่ใช้ หรือเวลาที่ควรเห็นท่าจาก PoseSource
    double paint_ms;
    std::optional<MovePlanner::Place> filmed = {};  // ภาพของวิดีโอที่ใช้ ว่างคือใช้ภาพนิ่ง
  };
  enum class State { kLoading, kCalibrating, kActing };

  // เมื่อมี PoseSource ภาพห่างกันเท่านี้เสมอ วินาที
  static constexpr double kBeat = kFilmBeat;
  // และวาดล่วงหน้าไว้เท่านี้ การ์ดจอช้าไปชั่วครู่ภาพจึงยังออกตรงเวลา
  static constexpr double kAhead = 0.5;
  // ภาพต้องพร้อมก่อนเวลาที่ควรเห็นเท่านี้ คนแสดงผลหยิบไปล่วงหน้า ช้ากว่านี้ปากจะตามหลังเสียง
  static constexpr double kReady = 0.15;
  // ท่าที่ควรเห็น ณ เวลาหนึ่งของ now_seconds เรียกจาก thread ที่วาด ตามลำดับเวลา
  using PoseSource = std::function<Acting::Pose(double when)>;

  // people คือไฟล์ภาพนิ่งของพิธีกรแต่ละคน source ว่างคือทำตามคนหน้ากล้องที่ส่งมาทาง cue
  // footage คือวิดีโอของพิธีกรคนเดียวกันมุมกล้องเดียวกับภาพนิ่ง ใช้กับ source ได้การขยับตัวจากวิดีโอ ส่วนปากกับสีหน้ามาจากท่า
  Painter(std::filesystem::path models, std::vector<std::filesystem::path> people, PoseSource source = {}, Footage::Script footage = {});

  void choose(std::size_t person);
  void calibrate();   // หาหน้านิ่งของคนหน้ากล้องใหม่
  void cue(Cue cue);  // แทนของเก่าที่ยังไม่ได้วาด
  void rest(bool resting);  // ไม่มีคนดูก็หยุดวาด คืนการ์ดจอ
  void yield(bool yielding);  // ให้คนอื่นใช้การ์ดจอก่อน จนกว่าภาพที่วาดล่วงหน้าไว้ใกล้หมด

  // ภาพใหม่ล่าสุดที่ถึงเวลาเห็นแล้ว ณ เวลา when ว่างคือยังเป็นภาพเดิม
  std::optional<Frame> take(double when);
  State state() const;
  // โมเดลของตัววาดอยู่บนการ์ดจอครบแล้ว อาจยังรออ่านวิดีโอ
  bool settled() const;
  // ภาพนิ่งที่ใช้ไม่ได้ ว่างคือไม่มีปัญหา
  std::string trouble() const;
  // โยนข้อผิดพลาดของ thread ที่วาด
  void check() const;

 private:
  struct Request {
    std::optional<std::size_t> person;
    std::optional<Cue> cue;
    bool calibrate = false;
    bool any() const { return person || cue || calibrate; }
  };

  void run(std::stop_token stop);
  // คืนรายละเอียดผิวของคนนั้น ว่างคือภาพใช้ไม่ได้
  std::shared_ptr<const FineSkin> load(std::size_t person, FaceTracker& tracker, Portrait& portrait, MotionReader& reader);
  void publish(Frame frame);

  const std::filesystem::path models_;
  const std::vector<std::filesystem::path> people_;
  const PoseSource source_;
  const Footage::Script footage_;
  mutable std::mutex mutex_;
  std::condition_variable_any changed_;
  Request request_;
  bool resting_ = false, yielding_ = false, settled_ = false;
  std::deque<Frame> frames_;  // เรียงตามเวลา
  State state_ = State::kLoading;
  std::string trouble_;
  std::exception_ptr failure_;
  std::jthread thread_;  // ท้ายสุด จึงหยุดก่อนของอื่นถูกทำลาย
};

}  // namespace cloneface
