#pragma once

#include <opencv2/core.hpp>
#include <vector>

namespace cloneface {

// กรอบสี่เหลี่ยมจัตุรัสรอบหน้าในภาพเต็ม
struct FaceCrop {
  cv::Point2f center;
  float size = 0;  // พิกเซล
  float roll = 0;  // เรเดียน หัวเอียงตามเข็มเป็นบวก

  // จากตำแหน่งในกรอบ (0-1) ไปพิกเซลในภาพเต็ม
  cv::Matx23f to_image() const;
  cv::Mat cut(const cv::Mat& image, int pixels) const;
};

// points คือ 478 จุดของ FaceTracker
// scale คือขนาดกรอบเทียบกับหน้าตั้งแต่คิ้วถึงคาง raise คือสัดส่วนของกรอบที่เลื่อนขึ้นให้พอดีผม
FaceCrop crop_face(const std::vector<cv::Point3f>& points, float scale, float raise, bool upright);

}  // namespace cloneface
