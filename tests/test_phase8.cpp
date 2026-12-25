// ตรวจพิธีกร: บทพูด กรอบหน้า การหาหน้านิ่ง และคนในภาพนิ่งต้องอ้าปาก หลับตา หันหน้าตามคนอื่นได้
// ใช้: test_phase8 <โฟลเดอร์โปรเจกต์> [โฟลเดอร์เก็บภาพ]

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdio>
#include <filesystem>
#include <map>
#include <numbers>
#include <opencv2/imgcodecs.hpp>
#include <opencv2/imgproc.hpp>

#include "build_head/gpu.h"
#include "live_face/hair.h"
#include "live_face/outfit.h"
#include "live_face/stage.h"
#include "live_presenter/acting.h"
#include "live_presenter/fine_skin.h"
#include "live_presenter/portrait.h"
#include "live_presenter/script.h"

namespace fs = std::filesystem;
using namespace cloneface;

namespace {

int failures = 0;

void at_most(const std::string& name, double value, double limit) {
  const bool passed = value <= limit;
  failures += !passed;
  std::printf("%s %s: %.4f (เกณฑ์ <= %.4g)\n", passed ? "ผ่าน" : "ไม่ผ่าน", name.c_str(), value, limit);
}
void at_least(const std::string& name, double value, double limit) {
  const bool passed = value >= limit;
  failures += !passed;
  std::printf("%s %s: %.4f (เกณฑ์ >= %.4g)\n", passed ? "ผ่าน" : "ไม่ผ่าน", name.c_str(), value, limit);
}

void test_script(const fs::path& root) {
  const Script script = parse_script("\xEF\xBB\xBFป้าย: C++\r\n// ไม่ขึ้นจอ\r\n# หนึ่ง\r\n- ก\r\n- ข\r\n> พูดก่อน\r\n> พูดหลัง\r\n\r\n# สอง\r\n- ค\r\n");
  at_most("บทพูด: จำนวนแผ่น", std::abs(static_cast<double>(script.slides.size()) - 2), 0);
  at_least("บทพูด: ข้อความตรงกับไฟล์",
           script.badge == "C++" && script.slides[0].title == "หนึ่ง" && script.slides[0].points == std::vector<std::string>{"ก", "ข"} && script.slides[0].captions.back() == "พูดหลัง", 1);
  at_most("บทพูด: แผ่นที่ไม่มีคำบรรยายนับเป็นหนึ่งจุด", std::abs(static_cast<double>(steps_of(script).size()) - 3), 0);
  bool refused = false;
  try {
    parse_script("- ไม่มีหัวข้อ\n");
  } catch (const std::exception&) {
    refused = true;
  }
  at_least("บทพูด: ไม่มีหัวข้อต้องแจ้ง", refused, 1);
  at_least("บทพูด: ไฟล์ที่ให้มาอ่านได้", static_cast<double>(steps_of(load_script(root / "presenters/script.txt")).size()), 2);
}

void test_crop() {
  const FaceCrop crop{{400, 300}, 200, 0.3f};
  const cv::Matx23f m = crop.to_image();
  const cv::Point2f middle(m(0, 0) * 0.5f + m(0, 1) * 0.5f + m(0, 2), m(1, 0) * 0.5f + m(1, 1) * 0.5f + m(1, 2));
  at_most("กรอบหน้า: กลางกรอบอยู่กลางหน้า (พิกเซล)", cv::norm(middle - crop.center), 0.01);
  at_most("กรอบหน้า: ขนาดกรอบ (พิกเซล)", std::abs(std::hypot(m(0, 0), m(1, 0)) - crop.size), 0.01);
  cv::Mat image(600, 800, CV_8UC3, cv::Scalar::all(0));
  const cv::Point2f spot(m(0, 0) * 0.75f + m(0, 1) * 0.25f + m(0, 2), m(1, 0) * 0.75f + m(1, 1) * 0.25f + m(1, 2));
  cv::circle(image, spot, 6, cv::Scalar::all(255), -1);
  cv::Point brightest;
  cv::Mat gray;
  cv::cvtColor(crop.cut(image, 256), gray, cv::COLOR_BGR2GRAY);
  cv::GaussianBlur(gray, gray, {}, 4);
  cv::minMaxLoc(gray, nullptr, nullptr, nullptr, &brightest);
  at_most("กรอบหน้า: ภาพที่ตัดตรงกับตำแหน่ง (พิกเซล)", cv::norm(cv::Point2f(brightest) - cv::Point2f(192, 64)), 2);
}

void test_acting() {
  constexpr double kFrame = 1.0 / 30;
  Motion calm, smile;
  calm.expression(3, 1) = 0.01f;
  smile.expression(3, 1) = 0.05f;
  const auto change = [](const Acting::Pose& pose) { return static_cast<double>(pose.now.expression(3, 1) - pose.neutral.expression(3, 1)); };

  Acting acting;
  double t = 1;
  const auto play = [&](const Motion& motion, bool is_calm, double seconds) {
    Acting::Pose pose;
    for (const double end = t + seconds; t < end; t += kFrame) {
      acting.observe(motion, is_calm, t);
      pose = acting.pose(t);
    }
    return pose;
  };
  play(smile, false, 2);
  at_least("หน้านิ่ง: ไม่จำหน้ายิ้ม", acting.calibrating(), 1);
  play(calm, true, 1.5);
  at_most("หน้านิ่ง: จำได้ใน 1.5 วินาที", acting.calibrating(), 0);
  at_least("หน้านิ่ง: ยิ้มแล้วพิธีกรยิ้มตาม", change(play(smile, false, 1)), 0.038);
  for (int i = 0; i < 60; ++i, t += kFrame) acting.pose(t);
  at_least("ไม่เห็นหน้า: กลับไปหน้านิ่ง", acting.pose(t).resting, 1);

  acting.calibrate();
  play(smile, false, 6);  // ไม่เคยเห็นหน้านิ่งเลย
  at_most("หน้าชั่วคราว: เริ่มขยับได้โดยไม่รอหน้านิ่ง", acting.calibrating(), 0);
  play(calm, true, 6);
  at_least("หน้าชั่วคราว: เปลี่ยนเป็นหน้านิ่งจริงเมื่อเห็น", change(play(smile, false, 1)), 0.038);
}

double mean_difference(const cv::Mat& a, const cv::Mat& b) {
  cv::Mat apart;
  cv::absdiff(a, b, apart);
  const cv::Scalar mean = cv::mean(apart);
  return (mean[0] + mean[1] + mean[2]) / 3;
}

// ความแรงของรายละเอียดเล็กในบริเวณหนึ่ง (0-1 ของภาพ)
double fine_energy(const cv::Mat& image, const cv::Point2f& at) {
  cv::Mat gray, soft, scaled;
  cv::cvtColor(image, gray, cv::COLOR_BGR2GRAY);
  gray.convertTo(gray, CV_32F);
  cv::GaussianBlur(gray, soft, {}, 4);
  const int half = image.cols / 40;
  const cv::Rect box(cvRound(at.x * static_cast<float>(image.cols)) - half, cvRound(at.y * static_cast<float>(image.rows)) - half, 2 * half, 2 * half);
  cv::Scalar mean, spread;
  cv::meanStdDev(cv::Mat(gray - soft)(box), mean, spread);
  return spread[0];
}

void test_fine_skin(const cv::Mat& still, const cv::Mat& drawn, const std::vector<cv::Point2f>& points, const std::string& name) {
  const FineSkin skin = find_fine_skin(still, drawn, points);
  at_least(name + ": ผิวแก้มมีรายละเอียดเพิ่ม", fine_energy(skin.detail, points[50]), 0.5);
  at_most(name + ": ไม่เก็บร่องแก้มตอนยิ้ม", std::max(fine_energy(skin.detail, points[216]), fine_energy(skin.detail, points[436])), 0.3);
  at_most(name + ": ไม่แตะลูกตา", std::max(fine_energy(skin.detail, (points[159] + points[145]) / 2), fine_energy(skin.detail, (points[386] + points[374]) / 2)), 0.3);

  const std::vector<float> still_strength = skin_strength(skin, points);
  at_least(name + ": หน้าตรงใช้รายละเอียดเต็มที่", still_strength[50], 0.99);
  std::vector<cv::Point2f> turned = points;
  for (cv::Point2f& p : turned) p.x = 1 - p.x;  // กลับด้านคือเห็นจากข้างหลัง
  const std::vector<float> behind = skin_strength(skin, turned);
  at_most(name + ": ผิวที่หันหนีไม่มีรายละเอียด", *std::max_element(behind.begin(), behind.end()), 0);
}

// ช่วงที่ตาหรือปากเพิ่งเปิด ข้างในต้องมาจากภาพที่เปิดอยู่ ไม่ใช่ซ้อนสองภาพจนเห็นเป็นเงา
void test_between(const FineSkin& skin, const std::vector<cv::Point2f>& still, const std::vector<cv::Point2f>& blink, const std::vector<cv::Point2f>& open, const std::string& name) {
  const std::vector<Between> same = between_faces(skin, still, still);
  double moved = 0;
  for (const Between& corner : same) moved = std::max(moved, cv::norm(corner.now - corner.before));
  at_least(name + ": ภาพคั่นมีสามเหลี่ยมครบ", static_cast<double>(same.size()), 3);
  at_most(name + ": ภาพคั่นของท่าเดิมไม่เลื่อน", moved + static_cast<double>(same.size() % 3), 0);

  const auto trust_near = [](const std::vector<Between>& corners, const cv::Point2f& at) {
    std::pair<double, double> nearest{1e9, 0};
    for (std::size_t i = 0; i + 2 < corners.size(); i += 3) {
      const cv::Point2f middle = (corners[i].now + corners[i + 1].now + corners[i + 2].now) / 3;
      nearest = std::min(nearest, {cv::norm(middle - at), (corners[i].trust + corners[i + 1].trust + corners[i + 2].trust) / 3.0});
    }
    return nearest.second;
  };
  at_least(name + ": ลืมตาแล้วใช้ลูกตาจากภาพที่ลืม", trust_near(between_faces(skin, blink, still), (still[159] + still[145]) / 2), 0.7);
  at_least(name + ": อ้าปากแล้วใช้ฟันจากภาพที่อ้า", trust_near(between_faces(skin, still, open), (open[13] + open[14]) / 2), 0.7);
}

double degrees_yaw(const FaceObservation& face) {
  const Eigen::Vector3f forward = face.pose.block<3, 1>(0, 2);
  return std::atan2(forward.x(), forward.z()) * 180 / std::numbers::pi;
}

double mouth_openness(const FaceObservation& face) {
  const auto& p = face.points;
  return std::hypot(p[13].x - p[14].x, p[13].y - p[14].y) / std::hypot(p[10].x - p[152].x, p[10].y - p[152].y);
}

// คนแสดงหน้ากล้องคือตัวละครที่เราวาดเอง จึงรู้ว่าทำท่าอะไรอยู่แน่นอน
class TestActor {
 public:
  explicit TestActor(const fs::path& root)
      : model_((root / "models/gnm/gnm_head.npz").string()),
        expressions_((root / "models/gnm/gnm_openxr_head.npz").string()),
        face_(FaceBuilder(model_, expressions_).build(0)),
        color_(GL_RGBA8, kSize, 1),
        target_({&color_}) {
    stage_.set_face(face_, std::make_shared<GpuModel>(face_.parts));
    stage_.set_hair(std::make_shared<GpuModel>(build_hair(0, face_).parts));
    stage_.set_outfit(std::make_shared<GpuModel>(build_outfit(4).parts));
    stage_.set_hair_color(hair_colors()[0].bgr);
    stage_.set_scene(0, 0);
  }

  cv::Mat play(const std::map<std::string, float>& expression, float yaw) {
    ActorPose pose;
    pose.expression.assign(face_.expression_names.size(), 0.0f);
    for (const auto& [name, value] : expression) {
      for (std::size_t i = 0; i < face_.expression_names.size(); ++i) {
        if (face_.expression_names[i].find(name) != std::string::npos) pose.expression[i] = value;
      }
    }
    pose.rotations.col(0) = Eigen::Vector3f(0, 0.4f * yaw, 0);
    pose.rotations.col(1) = Eigen::Vector3f(0, 0.6f * yaw, 0);
    StageView view;
    view.seconds = 20;
    view.mirrored = false;
    view.zoom = 0.12f;
    for (int i = 0; i < 20; ++i) stage_.draw(pose, view, target_.id(), kSize);
    cv::Mat image = color_.read(CV_8UC3);
    cv::flip(image, image, 0);
    return image;
  }

 private:
  inline static const cv::Size kSize{1280, 720};
  GnmModel model_, expressions_;
  Face face_;
  Stage stage_;
  GpuTexture color_;
  GpuTarget target_;
};

void test_presenters(const fs::path& root, const std::string& output) {
  FaceTracker tracker((root / "models/mediapipe/face_landmarker.task").string());
  const auto find = [&tracker](const cv::Mat& image) {
    tracker.reset();
    tracker.track(image);  // ครั้งแรกหาหน้าทั้งภาพ ครั้งต่อไปแม่นกว่า
    const std::optional<FaceObservation> face = tracker.track(image);
    if (!face) throw std::runtime_error("ไม่พบหน้าในภาพที่วาด");
    return *face;
  };

  NeuralRuntime runtime(root / "models/liveportrait/cache");
  MotionReader reader(runtime, root / "models/liveportrait");
  Portrait portrait(runtime, root / "models/liveportrait");

  enum { kNeutral, kJaw, kBlink, kSmile, kTurn, kActs };
  std::array<cv::Mat, kActs> acts;
  {
    TestActor actor(root);
    acts = {actor.play({}, 0), actor.play({{"jaw_drop", 0.8f}}, 0), actor.play({{"eyes_closed", 1.0f}}, 0), actor.play({{"lip_corner_puller", 1.0f}}, 0), actor.play({}, 0.4f)};
  }
  const FaceObservation neutral_face = find(acts[kNeutral]);
  at_least("หน้านิ่ง: รับหน้าตรงเฉยๆ", is_calm(neutral_face), 1);
  at_most("หน้านิ่ง: ไม่รับตอนอ้าปาก", is_calm(find(acts[kJaw])), 0);
  at_most("หน้านิ่ง: ไม่รับตอนยิ้ม", is_calm(find(acts[kSmile])), 0);
  at_most("หน้านิ่ง: ไม่รับตอนหลับตา", is_calm(find(acts[kBlink])), 0);

  const auto read = [&](const cv::Mat& image, const FaceCrop& crop) {
    Motion motion = reader.read(crop.cut(image, kFacePixels));
    motion.eyes = eye_openness(find(image).points);
    return motion;
  };
  const FaceCrop crop = crop_face(neutral_face.points, 2.2f, 0.1f, false);
  std::array<Motion, kActs> motions;
  for (std::size_t i = 0; i < kActs; ++i) motions[i] = read(acts[i], crop);

  std::vector<fs::path> people;
  for (const auto& entry : fs::directory_iterator(root / "presenters")) {
    if (entry.path().extension() == ".png") people.push_back(entry.path());
  }
  at_least("จำนวนพิธีกร", static_cast<double>(people.size()), 1);
  for (const fs::path& person : people) {
    const std::string name = "พิธีกร " + person.stem().string();
    const cv::Mat picture = cv::imread(person.string());
    portrait.set_person(picture, find(picture).points, reader);
    std::array<cv::Mat, kActs> drawn;
    std::array<FaceObservation, kActs> faces;
    for (std::size_t i = 0; i < kActs; ++i) {
      drawn[i] = portrait.draw(motions[i], motions[kNeutral]);
      faces[i] = find(drawn[i]);
      if (!output.empty()) cv::imwrite(output + "/" + person.stem().string() + "_" + std::to_string(i) + ".png", drawn[i]);
    }
    const cv::Mat still = portrait.crop().cut(picture, 2 * kPortraitPixels);
    cv::Mat small_still;
    cv::resize(still, small_still, {kPortraitPixels, kPortraitPixels}, 0, 0, cv::INTER_AREA);
    at_most(name + ": หน้านิ่งเหมือนภาพเดิม (ระดับสี 0-255)", mean_difference(drawn[kNeutral], small_still), 8);
    at_least(name + ": อ้าปากตาม", mouth_openness(faces[kJaw]) - mouth_openness(faces[kNeutral]), 0.04);
    at_most(name + ": หลับตาสนิท", eye_openness(faces[kBlink].points).maxCoeff(), 0.12);
    at_least(name + ": หน้านิ่งลืมตา", eye_openness(faces[kNeutral].points).minCoeff(), 0.2);
    const double turn = degrees_yaw(find(acts[kTurn])) - degrees_yaw(neutral_face);
    at_least(name + ": หันตามทิศเดียวกัน (ส่วนของคนแสดง)", (degrees_yaw(faces[kTurn]) - degrees_yaw(faces[kNeutral])) / turn, 0.5);

    // โมเดลอ่านสีหน้าได้อ่อน เช่นคนตกกระหรือตาเล็ก ก็ต้องหลับตาได้สนิท และขยิบได้ทีละข้าง
    Motion faint = motions[kNeutral];
    faint.eyes *= 0.1f;
    at_most(name + ": หลับตาสนิทแม้สีหน้าอ่านได้อ่อน", eye_openness(find(portrait.draw(faint, motions[kNeutral])).points).maxCoeff(), 0.12);
    Motion wink = motions[kNeutral];
    wink.eyes[0] *= 0.1f;
    const Eigen::Array2f winking = eye_openness(find(portrait.draw(wink, motions[kNeutral])).points);
    at_least(name + ": ขยิบตาข้างเดียว", winking[1] / winking[0], 1.4);

    const auto points = [&](std::size_t act) { return skin_points(faces[act].points, drawn[act].size()); };
    test_fine_skin(still, drawn[kNeutral], points(kNeutral), name);
    test_between(find_fine_skin(still, drawn[kNeutral], points(kNeutral)), points(kNeutral), points(kBlink), points(kJaw), name);
  }
}

}  // namespace

int main(int argc, char** argv) try {
  std::setvbuf(stdout, nullptr, _IONBF, 0);
  if (argc < 2) throw std::invalid_argument("ใช้: test_phase8 <โฟลเดอร์โปรเจกต์> [โฟลเดอร์เก็บภาพ]");
  test_script(argv[1]);
  test_crop();
  test_acting();
  Gpu gpu;
  test_presenters(argv[1], argc > 2 ? argv[2] : "");
  std::printf("ไม่ผ่านรวม %d ข้อ\n", failures);
  return failures == 0 ? 0 : 1;
} catch (const std::exception& error) {
  std::fprintf(stderr, "ผิดพลาด: %s\n", error.what());
  return 2;
}
