#pragma once

#include <Eigen/Core>
#include <array>
#include <map>
#include <opencv2/core.hpp>
#include <optional>
#include <string>
#include <vector>

#include "core/tflite_model.h"

namespace cloneface {

// ข้อต่อแขนหนึ่งข้าง
struct ArmObservation {
  // เมตร แกนกล้อง: x ขวาภาพ, y ลง, z ออกจากกล้อง เทียบกับกลางสะโพก
  Eigen::Vector3f shoulder, elbow, wrist, little, index;
  std::array<cv::Point2f, 3> points;       // ไหล่ ศอก ข้อมือ เป็นพิกเซลในภาพ
  std::array<float, 3> visible{};          // 0-1 ต่ำเมื่อถูกบังหรืออยู่นอกภาพ
};

struct BodyObservation {
  std::array<ArmObservation, 2> arms;  // เรียงตาม Side ซ้ายขวาของเจ้าของแขน
};

// จับไหล่ ศอก และข้อมือของคนเดียวจากภาพต่อเนื่อง ขั้นตอนเดียวกับ MediaPipe Pose Landmarker
class BodyTracker {
 public:
  explicit BodyTracker(const std::string& task_path);

  // ว่างเมื่อไม่เห็นคน
  std::optional<BodyObservation> track(const cv::Mat& bgr);
  // ลืมตำแหน่งเดิม ใช้เมื่อเปลี่ยนไปภาพที่ไม่ต่อเนื่องกัน
  void reset() { region_.reset(); }

 private:
  explicit BodyTracker(std::map<std::string, std::vector<char>> files);

  std::optional<cv::RotatedRect> detect(const cv::Mat& rgb);
  std::optional<BodyObservation> read(const cv::Mat& rgb, const cv::RotatedRect& region);

  TfliteModel detector_;
  TfliteModel landmarker_;
  std::optional<cv::RotatedRect> region_;
};

}  // namespace cloneface
