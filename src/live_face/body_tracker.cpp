#include "live_face/body_tracker.h"

#include <algorithm>
#include <cmath>
#include <opencv2/imgproc.hpp>

#include "core/zip.h"
#include "live_face/model_image.h"

namespace cloneface {
namespace {

constexpr int kThreads = 2;
constexpr int kDetectorSize = 224;
constexpr int kLandmarkerSize = 256;
constexpr float kMinConfidence = 0.5f;
constexpr float kMinOverlap = 0.3f;     // กรอบที่ซ้อนกันเกินนี้คือคนเดียวกัน
constexpr std::size_t kBoxValues = 12;  // กรอบ 4 ค่า ตามด้วยจุด 4 จุด (0 กลางสะโพก, 1 จุดบอกขนาดและทิศของทั้งตัว)
constexpr float kBodyScale = 1.25f;
constexpr std::size_t kPointValues = 5;  // x, y, z, เห็นชัดไหม, อยู่ในภาพไหม
constexpr std::size_t kHipCenter = 33, kBodySize = 34;  // จุดเสริมที่ใช้ตีกรอบภาพถัดไป
// ไหล่ ศอก ข้อมือ โคนนิ้วก้อย โคนนิ้วชี้
constexpr std::array<std::array<std::size_t, 5>, 2> kArmPoints = {{{11, 13, 15, 17, 19}, {12, 14, 16, 18, 20}}};

// จุดกลางช่องของตาราง 28, 14 และ 7 ช่อง
std::vector<cv::Point2f> make_anchors() {
  std::vector<cv::Point2f> anchors;
  for (const auto& [cells, repeat] : {std::pair{28, 2}, std::pair{14, 2}, std::pair{7, 6}}) {
    for (int y = 0; y < cells; ++y) {
      for (int x = 0; x < cells; ++x) {
        const cv::Point2f center((static_cast<float>(x) + 0.5f) / static_cast<float>(cells),
                                 (static_cast<float>(y) + 0.5f) / static_cast<float>(cells));
        anchors.insert(anchors.end(), static_cast<std::size_t>(repeat), center);
      }
    }
  }
  return anchors;
}

struct Person {
  float score;
  cv::Rect2f box;  // สัดส่วน 0-1 ของภาพที่ส่งเข้าโมเดล
  cv::Point2f hips, size_point;
};

// กรอบเอียงตามตัว กึ่งกลางที่สะโพก ศีรษะชี้ขึ้น
cv::RotatedRect around_body(cv::Point2f hips, cv::Point2f size_point) {
  const cv::Point2f up = size_point - hips;
  const auto side = static_cast<float>(2 * kBodyScale * cv::norm(up));
  return {hips, {side, side}, std::atan2(up.x, -up.y) * 180 / static_cast<float>(CV_PI)};
}

}  // namespace

BodyTracker::BodyTracker(const std::string& task_path) : BodyTracker(read_zip(task_path)) {}

BodyTracker::BodyTracker(std::map<std::string, std::vector<char>> files)
    : detector_(take(files, "pose_detector.tflite"), kThreads),
      landmarker_(take(files, "pose_landmarks_detector.tflite"), kThreads) {}

std::optional<BodyObservation> BodyTracker::track(const cv::Mat& bgr) {
  cv::Mat rgb;
  cv::cvtColor(bgr, rgb, cv::COLOR_BGR2RGB);
  if (region_) {
    if (const auto body = read(rgb, *region_)) return body;
  }
  region_ = detect(rgb);
  return region_ ? read(rgb, *region_) : std::nullopt;
}

std::optional<cv::RotatedRect> BodyTracker::detect(const cv::Mat& rgb) {
  const auto side = static_cast<float>(std::max(rgb.cols, rgb.rows));
  const cv::Point2f center(static_cast<float>(rgb.cols) / 2, static_cast<float>(rgb.rows) / 2);
  set_image(detector_, crop(rgb, {center, {side, side}, 0}, kDetectorSize, cv::BORDER_CONSTANT), 1 / 127.5, -1);
  detector_.run();
  const std::vector<float> boxes = detector_.output("Identity");
  const std::vector<float> scores = detector_.output("Identity_1");

  static const std::vector<cv::Point2f> anchors = make_anchors();
  std::vector<Person> people;
  for (std::size_t i = 0; i < anchors.size(); ++i) {
    const float score = sigmoid(std::clamp(scores.at(i), -100.0f, 100.0f));
    if (score < kMinConfidence) continue;
    const float* raw = &boxes.at(i * kBoxValues);
    const auto point = [&](int at) { return cv::Point2f(raw[at], raw[at + 1]) / kDetectorSize + anchors[i]; };
    const cv::Point2f half = cv::Point2f(raw[2], raw[3]) / (2 * kDetectorSize);
    people.push_back({score, cv::Rect2f(point(0) - half, point(0) + half), point(4), point(6)});
  }
  if (people.empty()) return std::nullopt;
  const Person best = *std::max_element(people.begin(), people.end(), [](const Person& a, const Person& b) { return a.score < b.score; });
  float total = 0;
  cv::Point2f hips, size_point;
  for (const Person& person : people) {
    if (overlap(person.box, best.box) <= kMinOverlap) continue;
    total += person.score;
    hips += person.score * person.hips;
    size_point += person.score * person.size_point;
  }
  const cv::Point2f origin = center - cv::Point2f(side, side) / 2;
  return around_body(origin + hips * (side / total), origin + size_point * (side / total));
}

std::optional<BodyObservation> BodyTracker::read(const cv::Mat& rgb, const cv::RotatedRect& region) {
  set_image(landmarker_, crop(rgb, region, kLandmarkerSize, cv::BORDER_CONSTANT), 1 / 255.0, 0);
  landmarker_.run();
  if (landmarker_.output("Identity_1").at(0) < kMinConfidence) {
    region_.reset();
    return std::nullopt;
  }
  const std::vector<float> raw = landmarker_.output("Identity");
  const std::vector<float> world = landmarker_.output("Identity_4");
  const float angle = region.angle * static_cast<float>(CV_PI) / 180, c = std::cos(angle), s = std::sin(angle);
  const auto turn = [&](float x, float y) { return cv::Point2f(c * x - s * y, s * x + c * y); };
  const auto pixel = [&](std::size_t i) {
    const float x = raw.at(kPointValues * i) / kLandmarkerSize - 0.5f, y = raw.at(kPointValues * i + 1) / kLandmarkerSize - 0.5f;
    return region.center + region.size.width * turn(x, y);
  };
  const auto place = [&](std::size_t i) {
    const cv::Point2f flat = turn(world.at(3 * i), world.at(3 * i + 1));
    return Eigen::Vector3f(flat.x, flat.y, world.at(3 * i + 2));
  };
  const cv::Rect2f frame(0, 0, static_cast<float>(rgb.cols), static_cast<float>(rgb.rows));
  BodyObservation body;
  for (std::size_t side = 0; side < body.arms.size(); ++side) {
    ArmObservation& arm = body.arms[side];
    const auto& at = kArmPoints[side];
    arm.shoulder = place(at[0]);
    arm.elbow = place(at[1]);
    arm.wrist = place(at[2]);
    arm.little = place(at[3]);
    arm.index = place(at[4]);
    for (std::size_t j = 0; j < arm.points.size(); ++j) {
      arm.points[j] = pixel(at[j]);
      const float* value = &raw.at(kPointValues * at[j]);
      arm.visible[j] = frame.contains(arm.points[j]) ? std::min(sigmoid(value[3]), sigmoid(value[4])) : 0.0f;
    }
  }
  region_ = around_body(pixel(kHipCenter), pixel(kBodySize));
  return body;
}

}  // namespace cloneface
