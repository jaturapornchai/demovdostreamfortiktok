#include "live_presenter/blend.h"

#include <opencv2/imgproc.hpp>
#include <opencv2/video/tracking.hpp>

namespace cloneface {
namespace {

constexpr double kHalf = 0.5;
const cv::Size kThumbnail(64, 112), kLook(16, 28), kPatches(8, 14);  // สัดส่วนเดียวกับวิดีโอ
constexpr float kFar = 20;  // ภาพย่อต่างกันเกินนี้ (ระดับสี) ผสมแล้วเห็นเงาแน่นอน

// เลื่อนแต่ละจุดของภาพไปเป็นสัดส่วน share ของ flow ซึ่งหาจากภาพที่เล็กกว่าได้
cv::Mat shifted(const cv::Mat& picture, const cv::Mat& flow, double share) {
  cv::Mat map;
  cv::resize(flow, map, picture.size());
  map *= share * picture.cols / flow.cols;
  for (int y = 0; y < map.rows; ++y) {
    cv::Vec2f* row = map.ptr<cv::Vec2f>(y);
    for (int x = 0; x < map.cols; ++x) row[x] += cv::Vec2f(static_cast<float>(x), static_cast<float>(y));
  }
  cv::Mat result;
  cv::remap(picture, result, map, cv::noArray(), cv::INTER_LINEAR, cv::BORDER_REPLICATE);
  return result;
}

float clash(const cv::Mat& a, const cv::Mat& b) {
  cv::Mat apart;
  cv::absdiff(shifted(a, movement(b, a), kHalf), shifted(b, movement(a, b), kHalf), apart);
  cv::resize(apart, apart, kPatches, 0, 0, cv::INTER_AREA);
  double worst = 0;
  cv::minMaxLoc(apart, nullptr, &worst);
  return static_cast<float>(worst);
}

// ความต่างของทุกคู่แถว เฉลี่ยแบบกำลังสองต่อช่อง
cv::Mat differences(const cv::Mat& looks) {
  cv::Mat product;
  cv::mulTransposed(looks, product, false, cv::noArray(), 1, CV_32F);
  const cv::Mat squares = product.diag().clone();
  cv::Mat result = cv::repeat(squares, 1, looks.rows) + cv::repeat(squares.t(), looks.rows, 1) - 2 * product;
  cv::max(result / looks.cols, 0, result);
  cv::sqrt(result, result);
  return result;
}

}  // namespace

cv::Mat movement(const cv::Mat& from, const cv::Mat& to) {
  static thread_local const cv::Ptr<cv::DISOpticalFlow> finder = cv::DISOpticalFlow::create(cv::DISOpticalFlow::PRESET_FAST);
  cv::Mat flow;
  finder->calc(from, to, flow);
  return flow;
}

cv::Mat small_gray(const cv::Mat& picture) {
  cv::Mat small;
  cv::resize(picture, small, {}, kHalf, kHalf, cv::INTER_AREA);
  cv::cvtColor(small, small, cv::COLOR_BGR2GRAY);
  return small;
}

cv::Mat between(const cv::Mat& from, const cv::Mat& to, double share) {
  const cv::Mat a = small_gray(from), b = small_gray(to);
  cv::Mat result;
  cv::addWeighted(shifted(from, movement(b, a), share), 1 - share, shifted(to, movement(a, b), 1 - share), share, 0, result);
  return result;
}

cv::Mat thumbnail(const cv::Mat& picture) {
  cv::Mat small;
  cv::resize(picture, small, kThumbnail, 0, 0, cv::INTER_AREA);
  return small;
}

cv::Mat clashes(const std::vector<cv::Mat>& pictures) {
  cv::Mat looks;
  std::vector<cv::Mat> grays;
  for (const cv::Mat& picture : pictures) {
    const cv::Mat small = thumbnail(picture);
    cv::Mat look;
    cv::resize(small, look, kLook, 0, 0, cv::INTER_AREA);
    look.convertTo(look, CV_32F);
    looks.push_back(look.reshape(1, 1));
    cv::cvtColor(small, grays.emplace_back(), cv::COLOR_BGR2GRAY);
  }
  cv::Mat result = differences(looks);
  const int count = result.rows;
  // แถวท้ายๆ มีคู่ให้ลองน้อยกว่า จึงแบ่งงานทีละแถว
  cv::parallel_for_({0, count}, [&](const cv::Range& rows) {
    for (int i = rows.start; i < rows.end; ++i) {
      float* row = result.ptr<float>(i);
      for (int j = i; j < count; ++j) row[j] = row[j] < kFar ? clash(grays[static_cast<std::size_t>(i)], grays[static_cast<std::size_t>(j)]) : kNotTried + row[j];
    }
  }, count);
  cv::completeSymm(result);
  return result;
}

}  // namespace cloneface
