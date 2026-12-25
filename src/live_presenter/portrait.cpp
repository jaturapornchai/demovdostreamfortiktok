#include "live_presenter/portrait.h"

#include <algorithm>
#include <cmath>
#include <numbers>
#include <opencv2/imgproc.hpp>
#include <span>
#include <stdexcept>

namespace cloneface {
namespace {

// กรอบหน้าของภาพนิ่ง กว้างกว่าที่ใช้สอนโมเดลเล็กน้อย (2.3 กับ 0.125 ใน crop_config.py ของ LivePortrait) ให้มีที่เหนือผมเมื่อหัวขยับ
constexpr float kPersonScale = 2.5f, kPersonRaise = 0.15f;

// จุดหลักของเปลือกตาบนและล่าง ตาทางซ้ายแล้วขวาของภาพ
constexpr int kEyelids[2][2] = {{11, 13}, {15, 16}};
// ช่องตาเทียบกับตอนหน้านิ่ง ที่เริ่มนับว่าปิดและที่ปิดสนิท
constexpr float kClosing = 0.7f, kClosed = 0.2f;
constexpr float kNothing = 1e-6f;
constexpr int kLips[] = {6, 12, 14, 17, 19, 20};
constexpr int kPupils[] = {11, 15};

std::vector<float> to_planes(const cv::Mat& bgr) {
  if (bgr.size() != cv::Size(kFacePixels, kFacePixels) || bgr.type() != CV_8UC3) throw std::invalid_argument("ขนาดภาพหน้าไม่ถูกต้อง");
  constexpr std::size_t kArea = static_cast<std::size_t>(kFacePixels) * kFacePixels;
  std::vector<float> planes(3 * kArea);
  for (int y = 0; y < bgr.rows; ++y) {
    const cv::Vec3b* row = bgr.ptr<cv::Vec3b>(y);
    for (int x = 0; x < bgr.cols; ++x) {
      const std::size_t at = static_cast<std::size_t>(y) * kFacePixels + x;
      for (std::size_t c = 0; c < 3; ++c) planes[c * kArea + at] = static_cast<float>(row[x][2 - static_cast<int>(c)]) / 255;
    }
  }
  return planes;
}

cv::Mat to_picture(std::vector<float>& planes) {
  constexpr std::size_t kArea = static_cast<std::size_t>(kPortraitPixels) * kPortraitPixels;
  const auto plane = [&planes](std::size_t c) { return cv::Mat(kPortraitPixels, kPortraitPixels, CV_32F, planes.data() + c * kArea); };
  cv::Mat merged, picture;
  cv::merge(std::vector<cv::Mat>{plane(2), plane(1), plane(0)}, merged);
  merged.convertTo(picture, CV_8U, 255);
  return picture;
}

// โมเดลแบ่งมุมเป็น 66 ช่อง ช่องละ 3 องศา ค่าที่ได้คือค่าเฉลี่ยถ่วงด้วยความน่าจะเป็น
float degrees(const std::vector<float>& bins) {
  const Eigen::Map<const Eigen::ArrayXf> scores(bins.data(), static_cast<Eigen::Index>(bins.size()));
  const Eigen::ArrayXf weights = (scores - scores.maxCoeff()).exp();
  const Eigen::ArrayXf index = Eigen::ArrayXf::LinSpaced(weights.size(), 0, static_cast<float>(weights.size() - 1));
  return (weights * index).sum() / weights.sum() * 3 - 97.5f;
}

// เมทริกซ์สำหรับคูณทางขวาของแถว
Eigen::Matrix3f rotation(const Eigen::Vector3f& angles) {
  const Eigen::Array3f radians = angles.array() * std::numbers::pi_v<float> / 180;
  const Eigen::Array3f c = radians.cos(), s = radians.sin();
  Eigen::Matrix3f x, y, z;
  x << 1, 0, 0, 0, c[0], -s[0], 0, s[0], c[0];
  y << c[1], 0, s[1], 0, 1, 0, -s[1], 0, c[1];
  z << c[2], -s[2], 0, s[2], c[2], 0, 0, 0, 1;
  return (z * y * x).transpose();
}

KeyPoints place(const Motion& motion, const Eigen::Matrix3f& turn) {
  KeyPoints points = motion.scale * (motion.canonical * turn + motion.expression);
  points.rowwise() += Eigen::RowVector3f(motion.shift.x(), motion.shift.y(), 0);
  return points;
}

std::span<const float> values(const KeyPoints& points) { return {points.data(), static_cast<std::size_t>(points.size())}; }

}  // namespace

Eigen::Array2f eye_openness(const std::vector<cv::Point3f>& points) {
  const auto distance = [&points](std::size_t a, std::size_t b) { return std::hypot(points.at(a).x - points.at(b).x, points.at(a).y - points.at(b).y); };
  return {distance(159, 145) / distance(33, 133), distance(386, 374) / distance(362, 263)};
}

MotionReader::MotionReader(NeuralRuntime& runtime, const std::filesystem::path& models) : net_(runtime, models / "motion-extractor-fp16.onnx") {}

Motion MotionReader::read(const cv::Mat& face) {
  const std::vector<float> image = to_planes(face);
  const auto out = net_.run({{"img", image}}, {"pitch", "yaw", "roll", "t", "scale", "kp", "exp"});
  Motion motion;
  motion.angles = {degrees(out[0]), degrees(out[1]), degrees(out[2])};
  motion.shift = Eigen::Map<const Eigen::Vector3f>(out[3].data());
  motion.scale = out[4].front();
  motion.canonical = Eigen::Map<const KeyPoints>(out[5].data());
  motion.expression = Eigen::Map<const KeyPoints>(out[6].data());
  return motion;
}

Portrait::Portrait(NeuralRuntime& runtime, const std::filesystem::path& models)
    : appearance_(runtime, models / "appearance-feature-extractor.onnx"),
      warp_(runtime, models / "warping-spade-4d-mixed.onnx"),
      stitching_(runtime, models / "stitching.onnx", false),
      eyelids_(runtime, models / "stitching-eye.onnx", false) {}

void Portrait::set_person(const cv::Mat& picture, const std::vector<cv::Point3f>& points, MotionReader& reader) {
  crop_ = crop_face(points, kPersonScale, kPersonRaise, true);
  width_ = picture.cols;
  look_ = study(crop_.cut(picture, kFacePixels), eye_openness(points), reader);
  still_ = look_.motion;
}

Look Portrait::look_at(const cv::Mat& picture, const std::vector<cv::Point3f>& points, MotionReader& reader) {
  const float scale = static_cast<float>(picture.cols) / static_cast<float>(width_);
  return study(FaceCrop{crop_.center * scale, crop_.size * scale, crop_.roll}.cut(picture, kFacePixels), eye_openness(points), reader);
}

// 1 คือหันหน้าลืมตาอย่างในภาพ set_person 0 คือกำลังก้มหรือหันไปมองอย่างอื่น สายตาตอนนั้นต้องเป็นของภาพเอง
float Portrait::attention() const {
  const auto falling = [](float value, float from, float to) {
    const float t = std::clamp((value - from) / (to - from), 0.0f, 1.0f);
    return 1 - t * t * (3 - 2 * t);
  };
  const float turned = (look_.motion.angles - still_.angles).head<2>().cwiseAbs().maxCoeff();
  return falling(turned, 4, 10) * falling(1 - (look_.motion.eyes / still_.eyes).minCoeff(), 0.15f, 0.5f);
}

Look Portrait::study(const cv::Mat& face, const Eigen::Array2f& open, MotionReader& reader) {
  Look look;
  look.motion = reader.read(face);
  look.motion.eyes = open;
  look.rest = place(look.motion, rotation(look.motion.angles));
  std::vector<float> eyes(values(look.rest).begin(), values(look.rest).end());
  eyes.insert(eyes.end(), {open[0], open[1], 0});  // ท้ายสุดคือความกว้างที่ต้องการ
  look.shut = Eigen::Map<const KeyPoints>(eyelids_.run({{"input", eyes}}, {"output"}).front().data()) / look.motion.scale;
  const std::vector<float> image = to_planes(face);
  look.features = std::move(appearance_.run({{"img", image}}, {"output"}).front());
  return look;
}

// ปรับจุดให้คอและไหล่อยู่ที่เดิม ภาพที่วาดจึงต่อกับภาพนิ่งได้สนิท
KeyPoints Portrait::stitch(const KeyPoints& moved) {
  std::vector<float> pair(values(look_.rest).begin(), values(look_.rest).end());
  pair.insert(pair.end(), values(moved).begin(), values(moved).end());
  const std::vector<float> change = stitching_.run({{"input", pair}}, {"output"}).front();
  KeyPoints result = moved + Eigen::Map<const KeyPoints>(change.data());
  result.rowwise() += Eigen::RowVector3f(change[63], change[64], 0);
  return result;
}

void Portrait::close_eyes(KeyPoints& change, const Eigen::Array2f& openness) const {
  for (int eye = 0; eye < 2; ++eye) {
    float done = 0, whole = 0;
    for (const int lid : kEyelids[eye]) {
      done += change.row(lid).dot(look_.shut.row(lid));
      whole += look_.shut.row(lid).squaredNorm();
    }
    const float wanted = std::clamp((kClosing - openness[eye]) / (kClosing - kClosed), 0.0f, 1.0f);
    if (whole < kNothing) continue;  // ในภาพนั้นหลับตาอยู่แล้ว
    const float missing = std::max(wanted - done / whole, 0.0f);
    for (const int lid : kEyelids[eye]) change.row(lid) += missing * look_.shut.row(lid);
  }
}

cv::Mat Portrait::draw(const Motion& now, const Motion& neutral) {
  if (look_.features.empty()) throw std::logic_error("ยังไม่ได้เลือกพิธีกร");
  Motion motion = look_.motion;
  KeyPoints change = now.expression - neutral.expression;
  for (const int i : kLips) change.row(i) += still_.expression.row(i) - look_.motion.expression.row(i) + now.relaxed * (neutral.expression.row(i) - still_.expression.row(i));
  for (const int i : kPupils) change.row(i) *= attention();
  close_eyes(change, now.eyes / neutral.eyes);
  motion.expression += change;
  motion.shift += now.shift - neutral.shift;
  motion.scale *= now.scale / neutral.scale;
  const Eigen::Matrix3f turn = rotation(now.angles) * rotation(neutral.angles).transpose() * rotation(look_.motion.angles);
  const KeyPoints moved = stitch(place(motion, turn));
  auto out = warp_.run({{"feature_3d", look_.features}, {"kp_driving", values(moved)}, {"kp_source", values(look_.rest)}}, {"out"});
  return to_picture(out.front());
}

}  // namespace cloneface
