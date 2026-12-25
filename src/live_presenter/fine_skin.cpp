#include "live_presenter/fine_skin.h"

#include <algorithm>
#include <cmath>
#include <map>
#include <opencv2/imgproc.hpp>
#include <span>
#include <stdexcept>

namespace cloneface {
namespace {

constexpr int kPixels = 1024;
constexpr std::size_t kPoints = 468;
constexpr double kFinest = 10;  // พิกเซล หยาบกว่านี้เป็นแสงเงาซึ่งโมเดลวาดเองถูกแล้ว
constexpr float kStrongest = 26;

// ลำดับจุดของ MediaPipe Face Mesh
constexpr int kOval[] = {10,  338, 297, 332, 284, 251, 389, 356, 454, 323, 361, 288, 397, 365, 379, 378, 400, 377,
                         152, 148, 176, 149, 150, 136, 172, 58,  132, 93,  234, 127, 162, 21,  54,  103, 67,  109};
constexpr int kEyeA[] = {33, 7, 163, 144, 145, 153, 154, 155, 133, 173, 157, 158, 159, 160, 161, 246};
constexpr int kEyeB[] = {263, 249, 390, 373, 374, 380, 381, 382, 362, 398, 384, 385, 386, 387, 388, 466};
constexpr int kBrowA[] = {70, 63, 105, 66, 107, 55, 65, 52, 53, 46};
constexpr int kBrowB[] = {300, 293, 334, 296, 336, 285, 295, 282, 283, 276};
constexpr int kInnerLips[] = {78, 95, 88, 178, 87, 14, 317, 402, 318, 324, 308, 415, 310, 311, 312, 13, 82, 81, 80, 191};
// ร่องแก้มกับมุมปากสองข้าง และปีกจมูก
constexpr int kFoldA[] = {129, 203, 207, 192, 214, 202, 61, 92, 165};
constexpr int kFoldB[] = {358, 423, 427, 416, 434, 422, 291, 322, 391};
constexpr int kNostrils[] = {49, 129, 98, 2, 327, 358, 279};

std::vector<cv::Point> outline(std::span<const int> loop, const std::vector<cv::Point2f>& points, float grow, float raise = 0) {
  cv::Point2f middle(0, 0);
  for (const int i : loop) middle += points[static_cast<std::size_t>(i)] * (1.0f / static_cast<float>(loop.size()));
  std::vector<cv::Point> polygon;
  for (const int i : loop) polygon.emplace_back((middle + (points[static_cast<std::size_t>(i)] - middle) * grow - cv::Point2f(0, raise)) * kPixels);
  return polygon;
}

// เฉพาะผิวล้วน ขนตา คิ้ว และปากขยับไม่ตรงกับผิว รายละเอียดของมันจึงซ้อนเป็นเงาถ้าใส่
cv::Mat skin_only(const std::vector<cv::Point2f>& points) {
  cv::Mat mask(kPixels, kPixels, CV_8U, cv::Scalar(0));
  cv::fillPoly(mask, std::vector{outline(kOval, points, 0.94f)}, cv::Scalar(255));
  for (const std::span<const int> eye : {std::span<const int>(kEyeA), std::span<const int>(kEyeB)}) {
    // เผื่อขนตาบนที่งอนขึ้นและขนตาล่าง
    for (const float raise : {0.016f, -0.016f}) cv::fillPoly(mask, std::vector{outline(eye, points, 1.6f, raise)}, cv::Scalar(0));
  }
  for (const std::span<const int> brow : {std::span<const int>(kBrowA), std::span<const int>(kBrowB)}) {
    cv::fillPoly(mask, std::vector{outline(brow, points, 1.2f)}, cv::Scalar(0));
  }
  // รูปนิ่งยิ้มอยู่ พอหุบยิ้มร่องแก้มจะค้างเป็นเส้นเหมือนแผลเป็น
  for (const std::span<const int> fold : {std::span<const int>(kFoldA), std::span<const int>(kFoldB), std::span<const int>(kNostrils)}) {
    std::vector<cv::Point> whole;
    cv::convexHull(outline(fold, points, 1.2f), whole);
    cv::fillConvexPoly(mask, whole, cv::Scalar(0));
  }
  const std::vector<std::vector<cv::Point>> lips = {outline(kInnerLips, points, 1.05f)};
  cv::fillPoly(mask, lips, cv::Scalar(0));
  cv::polylines(mask, lips, true, cv::Scalar(0), 14);
  cv::GaussianBlur(mask, mask, {}, 7);
  return mask;
}

float area(const std::vector<cv::Point2f>& points, const cv::Vec3i& t) {
  const cv::Point2f a = points[static_cast<std::size_t>(t[0])];
  return static_cast<float>((points[static_cast<std::size_t>(t[1])] - a).cross(points[static_cast<std::size_t>(t[2])] - a));
}

// เติม triangles กับ mouth จาก points
void connect(FineSkin& skin) {
  constexpr float kUnit = 4096;
  const std::vector<cv::Point2f>& points = skin.points;
  const auto key = [](float x, float y) { return std::pair(cvRound(x * 8), cvRound(y * 8)); };
  cv::Subdiv2D mesh(cv::Rect(0, 0, static_cast<int>(kUnit), static_cast<int>(kUnit)));
  std::map<std::pair<int, int>, int> index;
  for (std::size_t i = 0; i < points.size(); ++i) {
    const cv::Point2f p = points[i] * kUnit;
    if (p.x < 0 || p.y < 0 || p.x >= kUnit || p.y >= kUnit) throw std::runtime_error("หน้าในภาพพิธีกรชิดขอบภาพเกินไป");
    index[key(p.x, p.y)] = static_cast<int>(i);
    mesh.insert(p);
  }
  std::vector<cv::Vec6f> corners;
  mesh.getTriangleList(corners);
  const auto on_lips = [](int i) { return std::find(std::begin(kInnerLips), std::end(kInnerLips), i) != std::end(kInnerLips); };
  for (const cv::Vec6f& c : corners) {
    cv::Vec3i triangle;
    bool known = true;  // จุดมุมนอกสุดเป็นของ Subdiv2D เอง
    for (int k = 0; k < 3; ++k) {
      const auto found = index.find(key(c[2 * k], c[2 * k + 1]));
      known = known && found != index.end();
      if (known) triangle[k] = found->second;
    }
    if (!known) continue;
    // ช่องปากแยกไว้ อ้าแล้วต้องเห็นฟันและลิ้นที่โมเดลวาด
    const bool inside = on_lips(triangle[0]) && on_lips(triangle[1]) && on_lips(triangle[2]);
    (inside ? skin.mouth : skin.triangles).push_back(triangle);
  }
}

}  // namespace

std::vector<cv::Point2f> skin_points(const std::vector<cv::Point3f>& points, cv::Size image) {
  std::vector<cv::Point2f> result;
  for (std::size_t i = 0; i < kPoints; ++i) result.emplace_back(points.at(i).x / static_cast<float>(image.width), points.at(i).y / static_cast<float>(image.height));
  return result;
}

FineSkin find_fine_skin(const cv::Mat& still, const cv::Mat& drawn, std::vector<cv::Point2f> points) {
  if (points.size() != kPoints) throw std::invalid_argument("จำนวนจุดบนหน้าไม่ถูกต้อง");
  cv::Mat sharp, soft, coarse;
  cv::resize(still, sharp, {kPixels, kPixels}, 0, 0, cv::INTER_CUBIC);
  cv::resize(drawn, soft, {kPixels, kPixels}, 0, 0, cv::INTER_CUBIC);
  sharp.convertTo(sharp, CV_32F);
  soft.convertTo(soft, CV_32F);
  cv::Mat lost = sharp - soft;
  cv::GaussianBlur(lost, coarse, {}, kFinest);
  lost -= coarse;
  const cv::Mat mask = skin_only(points);
  FineSkin skin;
  skin.detail.create(lost.size(), CV_8UC3);
  for (int y = 0; y < lost.rows; ++y) {
    for (int x = 0; x < lost.cols; ++x) {
      const float share = static_cast<float>(mask.at<uchar>(y, x)) / 255;
      for (int c = 0; c < 3; ++c) {
        const float value = kStrongest * std::tanh(lost.at<cv::Vec3f>(y, x)[c] / kStrongest);
        skin.detail.at<cv::Vec3b>(y, x)[c] = cv::saturate_cast<uchar>(128 + share * value);
      }
    }
  }
  skin.points = std::move(points);
  connect(skin);
  return skin;
}

std::vector<float> skin_strength(const FineSkin& skin, const std::vector<cv::Point2f>& now) {
  constexpr float kGone = 0.25f, kFull = 0.7f;  // พื้นที่ที่เห็นเทียบกับภาพนิ่ง
  std::vector<float> before(now.size(), 0), after(now.size(), 0);
  for (const cv::Vec3i& triangle : skin.triangles) {
    const float was = area(skin.points, triangle), is = area(now, triangle) * (was < 0 ? -1.0f : 1.0f);
    for (int k = 0; k < 3; ++k) {
      before[static_cast<std::size_t>(triangle[k])] += std::abs(was);
      after[static_cast<std::size_t>(triangle[k])] += std::max(is, 0.0f);  // พลิกไปอีกด้านคือมองไม่เห็น
    }
  }
  for (std::size_t i = 0; i < after.size(); ++i) after[i] = before[i] > 0 ? std::clamp((after[i] / before[i] - kGone) / (kFull - kGone), 0.0f, 1.0f) : 0;
  return after;
}

std::vector<Between> between_faces(const FineSkin& skin, const std::vector<cv::Point2f>& before, const std::vector<cv::Point2f>& now) {
  constexpr float kStill = 1.9f;  // ขอบที่นิ่ง เทียบกับหน้า พ้นผมออกไป
  constexpr float kTiny = 1e-5f;  // พื้นที่เล็กกว่านี้เป็นความคลาดเคลื่อนของจุด
  std::vector<Between> result;
  for (const std::vector<cv::Vec3i>* part : {&skin.triangles, &skin.mouth}) {
    for (const cv::Vec3i& triangle : *part) {
      // ยกกำลังให้ภาพที่เปิดกว้างกว่าชนะขาด
      const float was = std::pow(std::abs(area(before, triangle)) + kTiny, 3.0f), is = std::pow(std::abs(area(now, triangle)) + kTiny, 3.0f);
      for (int k = 0; k < 3; ++k) result.push_back({before[static_cast<std::size_t>(triangle[k])], now[static_cast<std::size_t>(triangle[k])], is / (was + is)});
    }
  }
  cv::Point2f middle(0, 0);
  for (const int i : kOval) middle += now[static_cast<std::size_t>(i)] * (1.0f / static_cast<float>(std::size(kOval)));
  const auto still = [&](std::size_t i) {
    const cv::Point2f p = middle + (now[i] - middle) * kStill;
    return Between{p, p, 0.5f};
  };
  for (std::size_t k = 0; k < std::size(kOval); ++k) {
    const std::size_t a = static_cast<std::size_t>(kOval[k]), b = static_cast<std::size_t>(kOval[(k + 1) % std::size(kOval)]);
    const Between inner_a{before[a], now[a], 0.5f}, inner_b{before[b], now[b], 0.5f};
    result.insert(result.end(), {inner_a, inner_b, still(a), inner_b, still(b), still(a)});
  }
  return result;
}

}  // namespace cloneface
