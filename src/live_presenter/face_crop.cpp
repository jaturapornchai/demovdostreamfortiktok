#include "live_presenter/face_crop.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <opencv2/imgproc.hpp>
#include <stdexcept>

namespace cloneface {
namespace {

// เลขจุดของ MediaPipe Face Mesh: ขอบหน้าจากหูถึงหู คิ้ว ตา ปาก (ไม่รวมหน้าผาก เพราะ LivePortrait วัดจากคิ้วลงมา)
constexpr std::array<int, 29> kOutline = {234, 93,  132, 58,  172, 136, 150, 149, 176, 148, 152, 377, 400, 378, 379,
                                          365, 397, 288, 361, 323, 454, 70,  63,  105, 66,  296, 334, 293, 300};
constexpr std::array<int, 4> kEyeCorners = {33, 133, 263, 362};
constexpr std::array<int, 4> kLips = {61, 291, 0, 17};

template <std::size_t N>
cv::Point2f middle(const std::vector<cv::Point3f>& points, const std::array<int, N>& indices) {
  cv::Point2f sum;
  for (const int i : indices) sum += cv::Point2f(points[i].x, points[i].y);
  return sum / static_cast<float>(N);
}

}  // namespace

cv::Matx23f FaceCrop::to_image() const {
  const float c = size * std::cos(roll), s = size * std::sin(roll);
  return {c, -s, center.x - (c - s) / 2,  //
          s, c,  center.y - (s + c) / 2};
}

cv::Mat FaceCrop::cut(const cv::Mat& image, int pixels) const {
  // ย่อมากต้องเฉลี่ยก่อน ไม่งั้นเส้นผมแตกเป็นจุด
  cv::Mat source = image;
  cv::Matx23f map = to_image();
  float shrink = size / static_cast<float>(pixels);
  while (shrink > 1.5f && source.cols > 1 && source.rows > 1) {
    cv::Mat half;
    cv::resize(source, half, {}, 0.5, 0.5, cv::INTER_AREA);
    source = half;
    map = map * 0.5f;
    shrink /= 2;
  }
  // warpAffine นับจากกลางพิกเซล
  const float step = 1 / static_cast<float>(pixels);
  const cv::Matx23f lookup(map(0, 0) * step, map(0, 1) * step, map(0, 2) + (map(0, 0) + map(0, 1)) * step / 2 - 0.5f,
                           map(1, 0) * step, map(1, 1) * step, map(1, 2) + (map(1, 0) + map(1, 1)) * step / 2 - 0.5f);
  cv::Mat result;
  cv::warpAffine(source, result, lookup, {pixels, pixels}, cv::INTER_LINEAR | cv::WARP_INVERSE_MAP, cv::BORDER_REPLICATE);
  return result;
}

FaceCrop crop_face(const std::vector<cv::Point3f>& points, float scale, float raise, bool upright) {
  if (points.size() < 468) throw std::invalid_argument("จุดบนหน้าไม่ครบ");
  // แกนหน้า: จากกึ่งกลางตาลงไปปาก ใช้ได้แม้หันข้าง
  const cv::Point2f down = middle(points, kLips) - middle(points, kEyeCorners);
  const float roll = upright ? std::atan2(-down.x, down.y) : 0.0f;
  const cv::Point2f across(std::cos(roll), std::sin(roll)), along(-std::sin(roll), std::cos(roll));
  cv::Point2f low(1e9f, 1e9f), high(-1e9f, -1e9f);
  for (const int i : kOutline) {
    const cv::Point2f p(points[i].x, points[i].y);
    const cv::Point2f q(p.dot(across), p.dot(along));
    low = {std::min(low.x, q.x), std::min(low.y, q.y)};
    high = {std::max(high.x, q.x), std::max(high.y, q.y)};
  }
  FaceCrop crop;
  crop.size = scale * std::max(high.x - low.x, high.y - low.y);
  crop.roll = roll;
  const cv::Point2f center = (low + high) / 2;
  crop.center = across * center.x + along * (center.y - raise * crop.size);
  return crop;
}

}  // namespace cloneface
