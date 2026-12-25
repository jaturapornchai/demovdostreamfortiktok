#include "capture/camera_source.h"

#include <algorithm>
#include <filesystem>
#include <opencv2/imgcodecs.hpp>
#include <stdexcept>
#include <thread>

#include "capture/cameras.h"

namespace cloneface {
namespace {

const cv::Size kCameraSize(1280, 720);  // พอสำหรับจับหน้า และกล้องส่งได้ถี่
constexpr int kCameraRate = 60;         // กล้องที่ทำไม่ได้จะใช้ค่าใกล้ที่สุดของมัน

}  // namespace

CameraSource::CameraSource(std::string path) : path_(std::move(path)) {
  if (path_.empty() || !std::filesystem::is_directory(path_)) return;
  for (const std::filesystem::directory_entry& entry : std::filesystem::directory_iterator(path_)) {
    const std::string extension = entry.path().extension().string();
    if (extension == ".jpg" || extension == ".png") images_.push_back(entry.path().string());
  }
  std::sort(images_.begin(), images_.end());
  if (images_.empty()) throw std::runtime_error("โฟลเดอร์นี้ไม่มีรูป .jpg หรือ .png: " + path_);
}

bool CameraSource::read(cv::Mat& frame) {
  if (!images_.empty()) {
    pace();
    frame = cv::imread(images_[next_++ % images_.size()]);
    return !frame.empty();
  }
  if (!path_.empty()) pace();
  if (capture_.isOpened() && capture_.read(frame) && !frame.empty()) return true;
  // เปิดใหม่ ทั้งกล้องที่หลุดและวิดีโอที่จบแล้ว (MSMF ย้อนกลับต้นไฟล์ไม่ได้)
  open();
  return capture_.isOpened() && capture_.read(frame) && !frame.empty();
}

void CameraSource::open() {
  capture_.release();
  if (!path_.empty()) {
    capture_.open(path_, cv::CAP_MSMF);
    const double fps = capture_.get(cv::CAP_PROP_FPS);
    if (fps > 1) interval_ = 1 / fps;
    return;
  }
  // เลือกแบบเดียวกับ capture_photos คือกล้อง USB ตัวแรก ไม่ใช่กล้องเสมือน
  const std::vector<CameraDevice> cameras = list_cameras();
  if (cameras.empty()) return;
  const auto usb = std::find_if(cameras.begin(), cameras.end(), [](const auto& camera) { return camera.is_usb; });
  capture_.open(usb == cameras.end() ? 0 : static_cast<int>(usb - cameras.begin()), cv::CAP_MSMF);
  capture_.set(cv::CAP_PROP_FRAME_WIDTH, kCameraSize.width);
  capture_.set(cv::CAP_PROP_FRAME_HEIGHT, kCameraSize.height);
  capture_.set(cv::CAP_PROP_FPS, kCameraRate);
}

// ไฟล์อ่านได้เร็วเกินจริง จึงหน่วงให้เท่ากล้อง ตื่นช้าไปบ้างก็ชดเชยในภาพถัดไป
void CameraSource::pace() {
  std::this_thread::sleep_until(due_);
  const auto interval = std::chrono::duration_cast<std::chrono::steady_clock::duration>(std::chrono::duration<double>(interval_));
  due_ = std::max(due_ + interval, std::chrono::steady_clock::now());
}

}  // namespace cloneface
