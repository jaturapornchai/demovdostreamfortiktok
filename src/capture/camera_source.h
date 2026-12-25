#pragma once

#include <chrono>
#include <opencv2/core.hpp>
#include <opencv2/videoio.hpp>
#include <string>
#include <vector>

namespace cloneface {

// ภาพจากกล้อง วิดีโอ หรือโฟลเดอร์รูป
class CameraSource {
 public:
  // path ว่างคือใช้กล้อง
  explicit CameraSource(std::string path);

  // false เมื่อไม่มีภาพ ครั้งถัดไปจะเปิดใหม่
  bool read(cv::Mat& frame);

 private:
  void open();
  void pace();

  std::string path_;
  cv::VideoCapture capture_;
  std::vector<std::string> images_;
  std::size_t next_ = 0;
  double interval_ = 1.0 / 30;
  std::chrono::steady_clock::time_point due_{};
};

}  // namespace cloneface
