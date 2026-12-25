#include <Eigen/Geometry>
#include <algorithm>
#include <array>
#include <cmath>
#include <functional>
#include <map>
#include <opencv2/imgproc.hpp>
#include <stdexcept>

#include "build_head/head_mesh.h"
#include "build_head/render.h"
#include "live_face/face.h"
#include "live_face/noise.h"
#include "live_face/outfit.h"
#include "live_face/skin_detail.h"

namespace cloneface {
namespace {

constexpr int kSkinSize = 4096;
constexpr int kMapSize = 2048;  // แผนที่ตำแหน่งบนหัว ละเอียดน้อยกว่าผิวได้เพราะคาดค่าระหว่างจุด
constexpr int kEyeSize = 2048;

struct FaceStyle {
  const wchar_t* name;
  // รูปทรง 1 = เท่าโมเดลกลาง
  float eyes, nose, jaw, chin, lips, cranium, brow_ridge, ear_tips;
  // สี BGR 0-1
  cv::Vec3f skin, blush, lips_color, brow_color, iris, iris_edge;
  float iris_size;
  // คิ้วในผัง uv: หนา, เอียง (บวก = หางคิ้วสูง), ความเข้ม
  float brow_width, brow_tilt, brow_strength;
  float lashes;     // ความยาวเป็นเมตร
  float eyeshadow, stubble, freckles;
  bool tusks, marks;
  // ส่วนที่มีเฉพาะบางหน้า
  float human = 1;                    // ปรับโครงกลางให้ได้สัดส่วนที่วัดจากคนจริง 0 = หน้าแฟนตาซี
  bool female = false;                // คอเล็ก ไม่มีลูกกระเดือก ไหล่และเอวแคบ สะโพกกว้าง
  float width = 1, nose_width = 1, ears = 1;
  float bones = 0;                    // โหนกแก้มและแนวกรามชัด
  float cheeks = 0, double_chin = 0;  // ระยะที่ป่องออก (เมตร)
  float squint = 0;                   // 0 ลืมตาปกติ 1 หลับสนิท
  float wrinkles = 0.15f;
  float flush = 0;                    // แก้มและจมูกแดง
  int whiskers = 0;                       // จำนวนเส้นหนวดเคราห่างๆ
  std::array<cv::Vec3f, 3> moles = {};    // x, y บนหัวกลาง และรัศมี (เมตร)
  std::optional<Signature> signature = {};
};

const std::array<FaceStyle, 6> kStyles = {{
    {L"นที", 1.03f, 0.98f, 0.99f, 1.0f, 1.0f, 1.0f, 0.0f, 0.0f,
     {0.50f, 0.64f, 0.86f}, {0.36f, 0.40f, 0.80f}, {0.42f, 0.45f, 0.74f}, {0.07f, 0.09f, 0.13f},
     {0.050f, 0.085f, 0.150f}, {0.020f, 0.028f, 0.042f}, 0.121f, 0.0120f, 0.006f, 0.85f, 0.0035f, 0.12f, 0.17f, 0.0f, false, false,
     1, false, 0.94f, 1.05f, 1, 1.0f, 0, 0, 0.06f},
    {L"มะลิ", 1.08f, 0.86f, 0.89f, 0.87f, 1.05f, 0.98f, 0.0f, 0.0f,
     {0.66f, 0.76f, 0.95f}, {0.48f, 0.46f, 0.94f}, {0.40f, 0.34f, 0.84f}, {0.085f, 0.105f, 0.150f},
     {0.085f, 0.165f, 0.235f}, {0.035f, 0.055f, 0.070f}, 0.123f, 0.0075f, 0.004f, 0.80f, 0.0072f, 0.35f, 0.0f, 0.25f, false, false,
     1, true, 0.91f, 1.02f, 0.96f, 0.30f},
    {L"เอลฟ์", 1.22f, 0.82f, 0.83f, 0.95f, 1.0f, 1.02f, 0.0f, 1.0f,
     {0.70f, 0.75f, 0.86f}, {0.72f, 0.58f, 0.88f}, {0.56f, 0.44f, 0.74f}, {0.52f, 0.56f, 0.62f},
     {0.40f, 0.25f, 0.30f}, {0.16f, 0.07f, 0.11f}, 0.127f, 0.0070f, 0.014f, 0.85f, 0.0070f, 0.45f, 0.0f, 0.0f, false, true, 0, true},
    {L"ยักษ์เขียว", 1.10f, 1.18f, 1.16f, 1.12f, 1.12f, 1.0f, 1.0f, 0.45f,
     {0.30f, 0.60f, 0.44f}, {0.24f, 0.44f, 0.46f}, {0.24f, 0.38f, 0.40f}, {0.05f, 0.08f, 0.07f},
     {0.07f, 0.34f, 0.54f}, {0.02f, 0.12f, 0.24f}, 0.124f, 0.0170f, 0.010f, 1.0f, 0.0f, 0.30f, 0.0f, 0.30f, true, false, 0, false, 1, 1, 1, 0, 0, 0, 0, 0.5f},
    {.name = L"โดม", .eyes = 1.0f, .nose = 1.10f, .jaw = 1.10f, .chin = 0.96f, .lips = 0.96f, .cranium = 1.02f, .brow_ridge = 0.35f, .ear_tips = 0.0f,
     .skin = {0.47f, 0.60f, 0.79f}, .blush = {0.38f, 0.42f, 0.74f}, .lips_color = {0.46f, 0.46f, 0.69f}, .brow_color = {0.21f, 0.21f, 0.23f},
     .iris = {0.06f, 0.08f, 0.12f}, .iris_edge = {0.020f, 0.028f, 0.040f}, .iris_size = 0.123f,
     .brow_width = 0.0135f, .brow_tilt = -0.004f, .brow_strength = 0.70f, .lashes = 0.0030f, .eyeshadow = 0.20f, .stubble = 0.12f, .freckles = 0.10f,
     .tusks = false, .marks = false, .width = 1.05f, .nose_width = 1.34f, .cheeks = 0.0050f, .double_chin = 0.010f, .squint = 0.10f, .wrinkles = 1.0f,
     .moles = {{{-0.047f, 0.262f, 0.0010f}, {0.052f, 0.262f, 0.0011f}, {0.060f, 0.281f, 0.0008f}}}, .signature = Signature{5, 8, 4}},
    {.name = L"เอ๋อ", .eyes = 0.92f, .nose = 1.24f, .jaw = 1.10f, .chin = 0.94f, .lips = 0.98f, .cranium = 1.02f, .brow_ridge = 0.0f, .ear_tips = 0.0f,
     .skin = {0.55f, 0.72f, 0.95f}, .blush = {0.36f, 0.45f, 0.92f}, .lips_color = {0.45f, 0.50f, 0.83f}, .brow_color = {0.07f, 0.07f, 0.09f},
     .iris = {0.06f, 0.10f, 0.17f}, .iris_edge = {0.020f, 0.028f, 0.045f}, .iris_size = 0.129f,
     .brow_width = 0.0100f, .brow_tilt = -0.002f, .brow_strength = 1.0f, .lashes = 0.0030f, .eyeshadow = 0.10f, .stubble = 0.0f, .freckles = 0.0f,
     .tusks = false, .marks = false, .width = 1.05f, .nose_width = 1.32f, .ears = 1.16f, .cheeks = 0.0125f, .double_chin = 0.009f, .squint = 0.50f, .wrinkles = 0.10f, .flush = 1.0f,
     .whiskers = 420, .moles = {{{0.044f, 0.3165f, 0.0011f}}}, .signature = Signature{6, 0, 5}},
}};

float bump(const Eigen::Vector3f& p, const Eigen::Vector3f& center, float radius) {
  return std::exp(-(p - center).squaredNorm() / (radius * radius));
}

float line(float distance, float width) { return std::exp(-(distance * distance) / (width * width)); }

cv::Vec3f mix(const cv::Vec3f& a, const cv::Vec3f& b, float t) { return a + (b - a) * std::clamp(t, 0.0f, 1.0f); }

// บิดพื้นที่ทั้งหัวให้เป็นรูปหน้าตามแบบ ใช้กับตำแหน่งหลังขยับสีหน้าด้วย จึงได้สีหน้าที่เข้ากับรูปหน้าใหม่
class Sculptor {
 public:
  Sculptor(const FaceStyle& style, const Points& joints)
      : style_(style), left_(joints.row(kLeftEye).transpose()), right_(joints.row(kRightEye).transpose()) {}

  Eigen::Vector3f operator()(const Eigen::Vector3f& p) const {
    const float face = smooth(0.17f, 0.21f, p.y());  // คอและไหล่คงเดิม ให้เข้ากับเสื้อทุกตัว
    Eigen::Vector3f moved = Eigen::Vector3f::Zero();
    // ตาขยายเท่ากันทุกทิศในรัศมีเปลือกตา ลูกตาจึงยังกลมและหมุนได้
    for (const Eigen::Vector3f& eye : {left_, right_}) {
      const float near = 1 - smooth(0.0185f, 0.062f, (p - eye).norm());
      moved += near * (style_.eyes - 1) * (p - eye);
      moved.x() += near * 0.0022f * (style_.eyes - 1) / 0.3f * (eye.x() > 0 ? 1 : -1);
      moved.z() -= near * 0.004f * (style_.eyes - 1) / 0.3f;
    }
    const Eigen::Vector3f nose(0, 0.272f, 0.118f);
    moved += bump(p, {0, 0.268f, 0.136f}, 0.026f) * (style_.nose - 1) * (p - nose);
    const float low = face * (1 - smooth(0.215f, 0.285f, p.y()));
    moved.x() += low * (style_.jaw - 1) * p.x();
    const float side = p.x() > 0 ? 1.0f : -1.0f;
    const Eigen::Vector3f half(std::abs(p.x()), p.y(), p.z());
    // กว้างแคบเฉพาะโหนกแก้มออกไปถึงหู ตา จมูก และปากไม่ถูกบีบตาม
    moved.x() += face * (style_.width - 1) * 0.074f * side * smooth(0.044f, 0.074f, half.x()) * (1 - 0.6f * smooth(0.31f, 0.37f, p.y()));
    moved.x() += bump(p, {0, 0.266f, 0.128f}, 0.024f) * (style_.nose_width - 1) * p.x();
    moved += style_.human * likeness(half).cwiseProduct(Eigen::Vector3f(side, 1, 1));
    moved += throat(half).cwiseProduct(Eigen::Vector3f(side, 1, 1));
    moved += face * style_.bones * (0.0016f * bump(half, {0.056f, 0.283f, 0.090f}, 0.017f) * Eigen::Vector3f(0.6f * side, 0.1f, 0.8f) -
                                    0.0022f * bump(half, {0.053f, 0.246f, 0.098f}, 0.018f) * Eigen::Vector3f(0.6f * side, 0, 0.7f) +
                                    0.0020f * bump(half, {0.057f, 0.214f, 0.058f}, 0.016f) * Eigen::Vector3f(0.9f * side, -0.4f, 0));
    moved += face * style_.cheeks * bump(half, {0.050f, 0.259f, 0.094f}, 0.034f) * Eigen::Vector3f(0.75f * side, 0.05f, 0.65f);
    moved += face * style_.double_chin * (bump(p, {0, 0.187f, 0.088f}, 0.034f) * Eigen::Vector3f(0, -0.35f, 0.75f) +
                                          bump(half, {0.048f, 0.203f, 0.050f}, 0.034f) * Eigen::Vector3f(0.8f * side, -0.35f, 0.35f));
    moved.y() += (style_.chin - 1) * (p.y() - 0.235f) * face * (1 - smooth(0.19f, 0.235f, p.y())) *
                 smooth(0.04f, 0.09f, p.z());
    const Eigen::Vector3f mouth(0, 0.2325f, 0.122f);
    moved += bump(p, mouth, 0.022f) * (style_.lips - 1) * (p - mouth);
    const Eigen::Vector3f skull(0, 0.32f, 0.02f);
    moved += smooth(0.30f, 0.37f, p.y()) * (style_.cranium - 1) * (p - skull);
    const float ridge = std::exp(-std::pow((p.y() - 0.323f) / 0.009f, 2.0f)) * smooth(0.085f, 0.11f, p.z());
    moved.z() += 0.006f * style_.brow_ridge * ridge;
    return onto_bust(p, p + moved);
  }

  // 1 = จุดนี้ของคอเป็นผิวเดียวกับอก, p คือตำแหน่งก่อนปั้น
  static float joined(const Eigen::Vector3f& p) {
    const float behind = 0.035f * smooth(0.02f, -0.06f, p.z());
    return smooth(0.152f + behind, 0.112f + behind, p.y());
  }
  static Eigen::Vector3f bust_normal(const Eigen::Vector3f& p) {
    constexpr float kStep = 0.0015f;
    Eigen::Vector3f slope;
    for (int axis = 0; axis < 3; ++axis) slope[axis] = bust_distance(p + kStep * Eigen::Vector3f::Unit(axis)) - bust_distance(p - kStep * Eigen::Vector3f::Unit(axis));
    return slope.normalized();
  }

  // ลูกตาต้องกลมเสมอ จึงย้ายทั้งลูกแทนการบิดทีละจุด
  Eigen::Vector3f eyeball(const Eigen::Vector3f& p) const {
    const Eigen::Vector3f& center = p.x() > 0 ? left_ : right_;
    return (*this)(center) + style_.eyes * (p - center);
  }

 private:
  // โมเดลกลางหัวตาห่างไป หางตาไม่เชิด ปากแคบมุมตก และไม่มีร่องใต้จมูก เทียบกับค่าเฉลี่ยของคนจริง
  static Eigen::Vector3f likeness(const Eigen::Vector3f& p) {
    Eigen::Vector3f moved = Eigen::Vector3f::Zero();
    moved += bump(p, {0.0212f, 0.3015f, 0.108f}, 0.0085f) * Eigen::Vector3f(-0.0042f, -0.0008f, 0);  // หัวตา
    moved += bump(p, {0.0443f, 0.3020f, 0.104f}, 0.0100f) * Eigen::Vector3f(0.0006f, 0.0015f, 0);    // หางตา
    moved += bump(p, {0.0217f, 0.2310f, 0.120f}, 0.0110f) * Eigen::Vector3f(0.0026f, 0.0013f, -0.0004f);  // มุมปาก
    const float philtrum = smooth(0.2405f, 0.2445f, p.y()) * smooth(0.2570f, 0.2510f, p.y()) * smooth(0.10f, 0.12f, p.z());
    moved.z() += philtrum * (0.0006f * line(p.x() - 0.0056f, 0.0024f) - 0.0011f * line(p.x(), 0.0032f));
    return moved;
  }

  // คอ: รอบคอหญิงเล็กกว่าชายราวหนึ่งในหก (ANSUR II) กล้ามเนื้อจากหลังหูลงมาหัวไหปลาร้า และลูกกระเดือก
  Eigen::Vector3f throat(const Eigen::Vector3f& p) const {
    const Eigen::Vector3f from_axis(p.x(), 0, p.z() + 0.012f), outward = from_axis.normalized();
    Eigen::Vector3f moved = Eigen::Vector3f::Zero();
    const float neck = smooth(0.100f, 0.135f, p.y()) * smooth(0.235f, 0.190f, p.y()) * smooth(0.085f, 0.055f, p.z());
    if (neck <= 0) return moved;
    if (style_.female) moved -= 0.14f * neck * from_axis;
    const Eigen::Vector3f behind_ear(0.062f, 0.228f, -0.006f), collarbone(0.012f, 0.112f, 0.046f), along = collarbone - behind_ear;
    const float t = std::clamp((p - behind_ear).dot(along) / along.squaredNorm(), 0.0f, 1.0f);
    moved += neck * (style_.female ? 0.0012f : 0.0022f) * line((p - behind_ear - t * along).norm(), 0.0095f) * outward;
    if (!style_.female) moved.z() += neck * (0.0036f * bump(p, {0, 0.166f, 0.052f}, 0.0115f) - 0.0010f * bump(p, {0, 0.176f, 0.052f}, 0.007f));
    return moved;
  }

  // ชายล่างของคอวางทาบบนผิวอกแล้วมุดลงใต้ผิวที่ปลายสุด รอยต่อจึงไม่เป็นขอบ
  static Eigen::Vector3f onto_bust(const Eigen::Vector3f& p, const Eigen::Vector3f& moved) {
    const float on = joined(p);
    if (on <= 0) return moved;
    const float behind = 0.035f * smooth(0.02f, -0.06f, p.z()), sunk = 0.0002f - 0.0042f * smooth(0.100f + behind, 0.085f + behind, p.y());
    Eigen::Vector3f target = moved;
    for (int step = 0; step < 3; ++step) target += (sunk - bust_distance(target)) * bust_normal(target);
    return moved + on * (target - moved);
  }

  const FaceStyle& style_;
  Eigen::Vector3f left_, right_;
};

cv::Mat eye_texture(const FaceStyle& style) {
  cv::Mat3b image(kEyeSize, kEyeSize);
  image.forEach([&](cv::Vec3b& pixel, const int* at) {
    const float x = (at[1] + 0.5f) / kEyeSize - 0.5f, y = (at[0] + 0.5f) / kEyeSize - 0.5f;
    const float radius = std::hypot(x, y) / style.iris_size;  // 1 = ขอบม่านตา
    const float angle = std::atan2(y, x);
    const Eigen::Vector3f around(std::cos(angle), std::sin(angle), 0);
    // เส้นใยม่านตาแผ่จากขอบรูม่านตา หยาบถึงละเอียดสามชั้น ช่วงในกับช่วงนอกคนละสี
    const float wander = 0.05f * noise({x * 60, y * 60, 11});
    const Eigen::Vector3f fan(std::cos(angle + wander), std::sin(angle + wander), 0);
    const float coarse = noise(fan * 24 + Eigen::Vector3f(0, 0, radius * 1.6f)), middle = noise(fan * 62 + Eigen::Vector3f(0, 0, radius * 2.4f));
    const float thin = noise(fan * 150 + Eigen::Vector3f(0, 0, radius * 3.0f));
    const float fibers = 0.40f * coarse + 0.35f * middle + 0.35f * thin;
    const float ring = 0.47f + 0.045f * noise(around * 7) + 0.03f * noise(around * 19);  // ขอบหยักรอบรูม่านตา
    cv::Vec3f iris = mix(style.iris * 0.92f, style.iris * 1.70f, 0.42f * smooth(0.98f, 0.50f, radius) + 0.62f * fibers + 0.10f);
    iris = mix(iris, cv::Vec3f(style.iris[0] * 1.05f, style.iris[1] * 1.45f, style.iris[2] * 1.75f), 0.45f * smooth(ring + 0.03f, ring - 0.05f, radius));
    iris = mix(iris, style.iris * 1.9f, 0.35f * line(radius - ring, 0.030f) * (0.6f + 0.6f * middle));
    // หลุมเล็กๆ ในม่านตา
    iris = mix(iris, style.iris * 0.45f, 0.55f * smooth(0.35f, 0.75f, noise(fan * 13 + Eigen::Vector3f(3, 1, radius * 7.0f))) * smooth(ring, ring + 0.08f, radius) * smooth(0.92f, 0.80f, radius));
    iris = mix(iris, style.iris * 0.55f, smooth(0.15f, -0.9f, y / style.iris_size) * 0.65f);  // เงาเปลือกตาบน
    iris = mix(iris, style.iris_edge, 0.72f * smooth(0.80f, 1.0f, radius + 0.05f * middle + 0.03f * coarse));
    // รูม่านตาในห้องสว่างกว้างราว 3.4 มม. จากม่านตา 11.7 มม.
    iris = mix(cv::Vec3f(0.012f, 0.010f, 0.010f), iris, smooth(0.270f, 0.315f, radius + 0.018f * middle + 0.010f * thin));
    // ขาวตาอมชมพูไปทางหัวตาหางตา มีเส้นเลือดฝอยคดเคี้ยว
    const float bend = 0.30f * noise({x * 34, y * 34, 3}) + 0.12f * noise({x * 90, y * 90, 8});
    const float vein = line(noise({(angle + bend) * 6.0f, radius * 0.8f, 5}), 0.055f) * smooth(-0.1f, 0.5f, noise({x * 22, y * 22, 6}));
    const float twig = line(noise({(angle + 1.6f * bend) * 17.0f, radius * 2.2f, 9}), 0.045f) * smooth(0.0f, 0.5f, noise({x * 40, y * 40, 2}));
    cv::Vec3f white = mix({0.625f, 0.645f, 0.670f}, {0.42f, 0.485f, 0.60f}, smooth(1.2f, 3.0f, radius) * 0.85f);
    white *= 1 + 0.035f * noise({x * 70, y * 70, 4}) + 0.02f * noise({x * 260, y * 260, 7});
    white = mix(white, {0.30f, 0.33f, 0.70f}, (0.50f * vein + 0.30f * twig) * smooth(1.15f, 2.2f, radius));
    // ขอบม่านตาฟุ้งเข้าหาตาขาวช้าๆ ไม่ตัดเป็นเส้น
    pixel = mix(iris, white, smooth(0.93f, 1.12f, radius + 0.015f * coarse)) * 255.0f;
  });
  return image;
}

struct Skin {
  cv::Mat color;   // BGR
  cv::Mat relief;  // 16 บิตสองช่อง: ความนูน ค่าเต็มคือ kReliefRange และความมัน
};

// ช่องที่แบ่งแบบสุ่มเหมือนลายผิวหนัง ระยะหน่วยเป็นขนาดช่อง
struct Cells {
  float nearest = 9, second = 9;  // ระยะถึงกลางช่องที่ใกล้สุดและรองลงมา
  float chance = 0;               // ค่าสุ่มประจำช่อง
};

Cells cells(float x, float y, std::uint32_t salt) {
  const int cx = cvFloor(x), cy = cvFloor(y);
  Cells result;
  for (int j = -1; j <= 1; ++j) {
    for (int i = -1; i <= 1; ++i) {
      const std::uint32_t id = static_cast<std::uint32_t>((cx + i) * 73856093) ^ static_cast<std::uint32_t>((cy + j) * 19349663) ^ salt;
      const float d = std::hypot(static_cast<float>(cx + i) + random_at(id) - x, static_cast<float>(cy + j) + random_at(id + 0x9e3779b9u) - y);
      if (d < result.nearest) {
        result.second = result.nearest;
        result.nearest = d;
        result.chance = random_at(id + 77);
      } else {
        result.second = std::min(result.second, d);
      }
    }
  }
  return result;
}

// บริเวณที่ขึ้นหนวดเครา
float beard_area(const Eigen::Vector3f& p) {
  const float x = std::abs(p.x());
  const float jaw = smooth(0.250f, 0.236f, p.y() + 0.10f * std::max(0.0f, 0.10f - p.z())) * smooth(0.165f, 0.195f, p.y());
  // เว้นใต้มุมปากและแก้ม ให้หนาที่เหนือปากและคาง
  const float mustache = smooth(0.036f, 0.026f, x) * smooth(0.2360f, 0.2400f, p.y()) * smooth(0.256f, 0.250f, p.y());
  return std::max(jaw * (1 - 0.45f * bump({x, p.y(), p.z()}, {0.040f, 0.235f, 0.10f}, 0.014f)), mustache) * smooth(0.02f, 0.06f, p.z());
}

// ร่องของหน้าเป็นมิลลิเมตร ติดลบคือลึกลงไป
float folds(const FaceStyle& style, const Eigen::Vector3f& p) {
  if (p.z() < 0.03f || p.y() < 0.17f) return 0;
  const float x = std::abs(p.x()), sway = 0.0016f * noise({p.x() * 45, 1.5f, 0}) + 0.0006f * noise({p.x() * 170, 4.5f, 0});
  float deep = 0;
  for (const float y : {0.3440f, 0.3515f, 0.3595f}) {  // หน้าผาก
    const float broken = 0.45f + 0.55f * smooth(-0.35f, 0.25f, noise({p.x() * 38, y * 900, 0}));
    deep += 0.30f * line(p.y() - y - sway + 0.9f * x * x, 0.0009f) * smooth(0.050f, 0.028f, x) * broken;
  }
  deep += 0.22f * line(x - 0.0058f - 0.16f * (p.y() - 0.318f), 0.0008f) * line(p.y() - 0.320f, 0.009f);  // หว่างคิ้ว
  const float angle = std::atan2(p.y() - 0.302f, x - 0.044f), reach = std::hypot(p.y() - 0.302f, x - 0.044f);
  deep += 0.16f * smooth(0.0f, 1.0f, std::cos(angle * 13 + 0.8f)) * smooth(0.55f, 0.2f, std::abs(angle)) * smooth(0.006f, 0.011f, reach) * smooth(0.023f, 0.014f, reach);  // หางตา
  const float cheek = x - (0.0185f + 0.62f * (0.262f - p.y()));  // ข้างจมูกถึงมุมปาก
  deep += 0.34f * line(cheek, 0.0014f) * smooth(0.232f, 0.242f, p.y()) * smooth(0.268f, 0.258f, p.y());
  float result = -style.wrinkles * deep;
  // ใต้ตา ทุกคนมีเล็กน้อย
  const float under = std::hypot((x - 0.031f) / 1.25f, p.y() - 0.304f);
  if (p.y() < 0.300f) result -= (0.05f + 0.16f * style.wrinkles) * (line(under - 0.0135f, 0.0006f) + 0.6f * line(under - 0.0165f, 0.0007f)) * smooth(0.052f, 0.042f, x);
  return result;
}

// วาดผิวลงผัง uv โดยรู้ตำแหน่งบนหัวของทุกพิกเซล
class SkinPainter {
 public:
  explicit SkinPainter(const GnmModel& model) : positions_(kMapSize, kMapSize, cv::Vec3f(0, -1, 0)) {
    const Points vertices = model.vertices(model.neutral());
    const MeshPart skin = select_part(model, "skin");
    rasterize(skin, [&](cv::Point at, const std::array<int, 3>& v, const cv::Vec3f& w) {
      const Eigen::RowVector3f p = w[0] * vertices.row(v[0]) + w[1] * vertices.row(v[1]) + w[2] * vertices.row(v[2]);
      positions_(at) = {p.x(), p.y(), p.z()};
    });
    upper_lip_ = mask(model, "upper_lip", 5);
    lower_lip_ = mask(model, "lower_lip", 5);
    mouth_ = mask(model, "mouth_sock", 3);
    near_mouth_ = mask(model, "mouth_sock", 9);
    sockets_ = mask(model, "eye_sockets", 3);
  }

  Skin paint(const FaceStyle& style) const {
    cv::Mat3b image(kSkinSize, kSkinSize);
    cv::Mat relief(kSkinSize, kSkinSize, CV_16UC2);
    image.forEach([&](cv::Vec3b& pixel, const int* at) {
      const Eigen::Vector3f p = position(at[0], at[1]);
      const float u = (at[1] + 0.5f) / kSkinSize, v = (at[0] + 0.5f) / kSkinSize;
      const float side = std::abs(u - 0.5f);  // ผังซ้ายขวาสมมาตร
      const Eigen::Vector3f half(std::abs(p.x()), p.y(), p.z());
      const float bow = 1 - 0.9f * line(p.x(), 0.0030f) * smooth(0.2392f, 0.2412f, p.y());  // กระจับปากเว้าลงตรงกลาง
      const float upper = bow * sample(upper_lip_, at[0], at[1]), lips = std::max(upper, sample(lower_lip_, at[0], at[1]));
      const float nose = bump(half, {0, 0.268f, 0.138f}, 0.020f), cheek = bump(half, {0.036f, 0.268f, 0.118f}, 0.026f);
      const float beard = beard_area(p);
      const Cells pores = cells(u * 330, v * 330, 11), grain = cells(u * 700, v * 700, 29);
      const float blotch = noise(p * 55), fine = noise(p * 900);

      // สีผิวไม่เท่ากันทั้งหน้า: หน้าผากเหลือง กลางหน้าแดง คางหม่น
      cv::Vec3f color = style.skin * (1 + 0.040f * noise(p * 26) + 0.030f * noise(p * 130) + 0.025f * noise(p * 420) + 0.022f * fine);
      color = mix(color, cv::Vec3f(color[0] * 0.93f, color[1] * 1.0f, color[2] * 1.01f), smooth(0.325f, 0.350f, p.y()));
      color = mix(color, cv::Vec3f(color[0] * 0.99f, color[1] * 0.96f, color[2] * 0.93f), 0.8f * smooth(0.225f, 0.205f, p.y()));
      const float warm = 0.30f * bump(half, {0.047f, 0.268f, 0.112f}, 0.022f) + 0.30f * bump(half, {0, 0.268f, 0.142f}, 0.016f) +
                         0.34f * bump(half, {0.086f, 0.275f, 0.01f}, 0.028f) + 0.18f * bump(half, {0, 0.198f, 0.125f}, 0.014f) +
                         style.flush * (0.42f * bump(half, {0.048f, 0.268f, 0.108f}, 0.027f) + 0.22f * bump(half, {0, 0.268f, 0.142f}, 0.020f));
      color = mix(color, style.blush, warm * (1 + 0.45f * blotch) + 0.05f * blotch);
      // เส้นเลือดฝอยข้างจมูกและแก้ม
      const float vessel = line(noise(p * 210 + Eigen::Vector3f(3, 7, 1)), 0.07f) * smooth(0.15f, 0.55f, noise(p * 75));
      color = mix(color, cv::Vec3f(style.blush[0] * 0.85f, style.blush[1] * 0.80f, style.blush[2]), 0.20f * vessel * std::max(nose, cheek));
      const float lid = bump(half, {0.031f, 0.310f, 0.112f}, 0.0125f);
      color = mix(color, mix(style.skin * 0.55f, style.blush * 0.7f, 0.5f), style.eyeshadow * lid);
      color = mix(color, cv::Vec3f(style.skin[0] * 0.80f, style.skin[1] * 0.76f, style.skin[2] * 0.82f),
                  (0.30f + 0.35f * std::min(1.0f, style.wrinkles)) * bump(half, {0.030f, 0.289f, 0.112f}, 0.009f));  // ใต้ตา
      // จุดด่างดำเล็กๆ ที่ทุกคนมี และกระ
      const Cells spots = cells(u * 95, v * 95, 53);
      const cv::Vec3f melanin(style.skin[0] * 0.50f, style.skin[1] * 0.58f, style.skin[2] * 0.72f);
      if (spots.chance > 0.90f) color = mix(color, melanin, 0.45f * smooth(0.10f + 0.5f * (spots.chance - 0.9f), 0.03f, spots.nearest));
      if (style.freckles > 0) {
        // กระกลมๆ เล็กใหญ่ไม่เท่ากัน เข้มไม่เท่ากัน
        const Cells freckle = cells(u * 210, v * 210, 137);
        const float radius = 0.10f + 0.24f * freckle.chance;
        const float dots = smooth(radius, 0.35f * radius, freckle.nearest) * smooth(0.45f, 0.80f, freckle.chance) * bump(half, {0.030f, 0.274f, 0.125f}, 0.030f);
        color = mix(color, melanin, std::min(1.0f, style.freckles * 2.2f) * dots);
      }
      for (const cv::Vec3f& mole : style.moles) {
        if (mole[2] <= 0 || p.z() < 0.03f) continue;
        const float edge = std::hypot(p.x() - mole[0], p.y() - mole[1]) + 0.0002f * noise(p * 2500);
        color = mix(color, {0.09f, 0.12f, 0.20f}, 0.85f * smooth(mole[2] * 1.25f, mole[2] * 0.7f, edge));
      }
      // ตอหนวดทีละเส้น บนพื้นที่หม่นลงเล็กน้อย
      const Cells follicle = cells(u * 470, v * 470, 91);
      if (style.stubble > 0) {
        color = mix(color, mix(style.brow_color, color, 0.5f), 0.55f * style.stubble * beard);
        const float dot = smooth(0.12f + 0.16f * follicle.chance, 0.05f, follicle.nearest) * follicle.chance;
        color = mix(color, mix(style.brow_color, color, 0.25f), std::min(1.0f, 3.2f * style.stubble) * beard * dot * smooth(-0.6f, 0.3f, blotch));
      }
      if (style.marks) {  // ลายใต้ตาและหน้าผาก
        const float away = std::abs(half.y() - 0.268f - 0.35f * (half.x() - 0.045f));
        const float stripe = smooth(0.0016f, 0.0009f, away) + smooth(0.0016f, 0.0009f, std::abs(away - 0.006f));
        const float gem = smooth(0.0050f, 0.0042f, std::abs(half.x()) * 1.7f + std::abs(half.y() - 0.336f));
        color = mix(color, {0.86f, 0.46f, 0.42f},
                    0.85f * (stripe * smooth(0.036f, 0.042f, half.x()) * smooth(0.066f, 0.058f, half.x()) + gem) *
                        smooth(0.03f, 0.05f, p.z()));
      }
      color = mix(color, mix(style.brow_color, color, 0.35f), 0.42f * style.brow_strength * brow_area(style, side, v));
      // ริมฝีปากมีร่องตั้งละเอียด ปากบนเข้มกว่า ใกล้รอยต่อปากเข้มและแดงขึ้น
      const float crease = 0.6f * noise({p.x() * 1000, p.y() * 110, 0}) + 0.4f * noise({p.x() * 2300 + 0.8f * blotch, p.y() * 260, 4});
      cv::Vec3f lip = style.lips_color * (1 + 0.055f * crease + 0.07f * noise(p * 300) + 0.05f * noise(p * 1400));
      lip = mix(lip, style.lips_color * 0.76f, upper * 0.6f);
      const float seam = sample(near_mouth_, at[0], at[1]);
      lip = mix(lip, cv::Vec3f(style.lips_color[0] * 0.62f, style.lips_color[1] * 0.56f, style.lips_color[2] * 0.80f), 0.75f * smooth(0.10f, 0.55f, seam));
      color = mix(color, lip, 0.86f * smooth(0.10f, 0.95f, lips + 0.10f * noise(p * 700) * lips));
      // ขอบตา: เส้นเข้มชิดโคนขนตาด้านบน จางลงด้านล่าง
      const float ring = std::hypot((side - 0.0736f) / 0.0215f, (v - 0.3714f) / 0.0165f);
      const float top = smooth(0.376f, 0.366f, v);
      color = mix(color, cv::Vec3f(0.08f, 0.08f, 0.12f), smooth(1.32f, 1.10f, ring) * (0.10f + 0.70f * top * (0.32f + 0.68f * smooth(0.0035f, 0.0070f, style.lashes))));
      color = mix(color, {0.42f, 0.42f, 0.70f}, sample(sockets_, at[0], at[1]) * 0.8f);
      color = mix(color, {0.10f, 0.08f, 0.26f}, sample(mouth_, at[0], at[1]));

      // รอยพับเปลือกตาบน เนื้อเหนือรอยหย่อนลงมาทับ
      const float turn = std::atan2((0.3714f - v) / 0.0165f, (side - 0.0736f) / 0.0215f), over = std::sin(std::clamp(turn, 0.0f, 3.1416f));
      const float gap = std::hypot((side - 0.0736f) / 0.0215f, (v - 0.3714f) / 0.0165f) - 1.10f - 0.38f * std::sqrt(over);
      const float lidded = smooth(0.06f, 0.55f, over) * (1 - style.squint);
      const float fold = lidded * line(gap, 0.045f), eyelid = 0.30f * lidded * line(gap - 0.13f, 0.085f);
      color = mix(color, cv::Vec3f(color[0] * 0.66f, color[1] * 0.64f, color[2] * 0.67f), 0.60f * fold);

      // ความนูน (มิลลิเมตร): รูขุมขน ลายผิว ร่อง และเนื้อใต้ผิวที่ไม่เรียบ
      const float open = 0.25f + 0.75f * std::min(1.0f, nose + cheek + 0.5f * bump(half, {0, 0.345f, 0.115f}, 0.035f));
      float height = -0.075f * open * smooth(0.36f, 0.08f, pores.nearest) * (0.4f + 0.6f * pores.chance);
      height -= 0.026f * smooth(0.22f, 0.02f, grain.second - grain.nearest);
      height += 0.030f * noise(p * 420) + 0.055f * noise(p * 170) + 0.012f * fine;
      height *= 1 - 0.8f * lips;
      height += lips * (0.050f * crease - 0.11f * smooth(0.35f, 0.75f, std::abs(noise({p.x() * 330, p.y() * 40, 5}))) + 0.016f * noise(p * 1800));
      height += folds(style, p) + eyelid - 0.30f * fold;
      for (const cv::Vec3f& mole : style.moles) {
        if (mole[2] > 0 && p.z() > 0.03f) height += 0.22f * line(std::hypot(p.x() - mole[0], p.y() - mole[1]), mole[2]);
      }
      if (style.stubble > 0) height += 0.05f * beard * smooth(0.30f, 0.14f, follicle.nearest);
      // ความมัน: กลางหน้าผาก สันและปลายจมูก โหนกแก้ม คาง ขอบเปลือกตา และริมฝีปากล่างที่ชื้น
      float oil = 0.24f + 0.42f * bump(half, {0, 0.348f, 0.115f}, 0.036f) + 0.55f * bump(half, {0, 0.274f, 0.140f}, 0.014f) + 0.25f * bump(half, {0, 0.300f, 0.128f}, 0.013f) +
                  0.24f * bump(half, {0.046f, 0.285f, 0.105f}, 0.020f) + 0.22f * bump(half, {0, 0.205f, 0.125f}, 0.016f) + 0.20f * lid;
      oil *= 0.80f + 0.35f * blotch + 0.25f * noise(p * 320);
      oil = std::max(oil * (1 - lips), lips * (upper > 0.5f ? 0.62f : 0.98f) * (0.92f + 0.12f * crease));
      const float lid_ring = std::hypot((side - 0.0736f) / 0.0215f, (v - 0.3714f) / 0.0165f);
      oil = std::max(oil, 0.80f * smooth(1.16f, 1.02f, lid_ring));
      relief.at<cv::Vec2w>(at[0], at[1]) = {cv::saturate_cast<std::uint16_t>((0.5f + height / 1000 / kReliefRange) * 65535), cv::saturate_cast<std::uint16_t>(oil * 65535)};

      // รูขุมขนเข้มกว่าผิวรอบๆ เล็กน้อย
      color *= 1 - 0.10f * open * (1 - lips) * smooth(0.26f, 0.06f, pores.nearest) * pores.chance;
      pixel = color * 255.0f;
    });
    return {image, relief};
  }

  // ความหนาแน่นของคิ้ว 0-1 side คือระยะจากกลางผัง uv
  static float brow_area(const FaceStyle& style, float side, float v) {
    // หัวคิ้ว -> ยอด -> หาง
    const float along = (side - 0.027f) / 0.112f;
    if (along < -0.1f || along > 1.1f) return 0;
    const float width = style.brow_width * (0.65f + 0.55f * smooth(0, 0.3f, along)) * smooth(1.04f, 0.45f, along);
    const float across = (v - brow_line(style, along)) / std::max(width, 1e-4f);
    return smooth(1.05f, 0.35f, std::abs(across)) * smooth(-0.05f, 0.10f, along);
  }

  static float brow_line(const FaceStyle& style, float along) {
    return 0.338f - 0.024f * std::sin(std::clamp(along * 0.92f + 0.12f, 0.0f, 1.0f) * 3.1416f * 0.78f) - style.brow_tilt * (along - 0.35f);
  }

 private:
  static float place_on_map(int pixel) { return std::max(0.0f, (static_cast<float>(pixel) + 0.5f) * kMapSize / kSkinSize - 0.5f); }

  Eigen::Vector3f position(int row, int column) const {
    const float y = place_on_map(row), x = place_on_map(column);
    const int y0 = static_cast<int>(y), x0 = static_cast<int>(x), y1 = std::min(y0 + 1, kMapSize - 1), x1 = std::min(x0 + 1, kMapSize - 1);
    const cv::Vec3f a = positions_(y0, x0), b = positions_(y0, x1), c = positions_(y1, x0), d = positions_(y1, x1);
    const float fx = x - static_cast<float>(x0), fy = y - static_cast<float>(y0);
    // ชิดขอบผัง จุดข้างๆ ไม่มีตำแหน่ง
    const bool whole = std::min({a[1], b[1], c[1], d[1]}) > -0.9f;
    const cv::Vec3f p = whole ? (a * (1 - fx) + b * fx) * (1 - fy) + (c * (1 - fx) + d * fx) * fy : positions_(fy < 0.5f ? y0 : y1, fx < 0.5f ? x0 : x1);
    return {p[0], p[1], p[2]};
  }

  static float sample(const cv::Mat1f& map, int row, int column) {
    const float y = place_on_map(row), x = place_on_map(column);
    const int y0 = static_cast<int>(y), x0 = static_cast<int>(x), y1 = std::min(y0 + 1, kMapSize - 1), x1 = std::min(x0 + 1, kMapSize - 1);
    const float fx = x - static_cast<float>(x0), fy = y - static_cast<float>(y0);
    return (map(y0, x0) * (1 - fx) + map(y0, x1) * fx) * (1 - fy) + (map(y1, x0) * (1 - fx) + map(y1, x1) * fx) * fy;
  }

  template <typename Paint>
  static void rasterize(const MeshPart& part, const Paint& paint) {
    const auto place = [&](std::uint32_t i) {
      return cv::Point2f(part.uvs[i].x() * kMapSize - 0.5f, part.uvs[i].y() * kMapSize - 0.5f);
    };
    for (std::size_t t = 0; t < part.triangles.size(); t += 3) {
      const std::uint32_t* c = &part.triangles[t];
      const cv::Point2f a = place(c[0]), b = place(c[1]), d = place(c[2]);
      const double area = (b - a).cross(d - a);
      if (std::abs(area) < 1e-6) continue;
      const cv::Rect box = cv::Rect(cv::Point(cvFloor(std::min({a.x, b.x, d.x})) - 1, cvFloor(std::min({a.y, b.y, d.y})) - 1),
                                    cv::Point(cvCeil(std::max({a.x, b.x, d.x})) + 2, cvCeil(std::max({a.y, b.y, d.y})) + 2)) &
                           cv::Rect(0, 0, kMapSize, kMapSize);
      for (int y = box.y; y < box.br().y; ++y) {
        for (int x = box.x; x < box.br().x; ++x) {
          const cv::Point2f p(static_cast<float>(x), static_cast<float>(y));
          const cv::Vec3f w(cv::Vec3d((d - b).cross(p - b), (a - d).cross(p - d), (b - a).cross(p - a)) / area);
          if (std::min({w[0], w[1], w[2]}) < -0.15f) continue;  // เผื่อขอบกันรอยต่อ
          paint({x, y}, {part.vertices[c[0]], part.vertices[c[1]], part.vertices[c[2]]}, w);
        }
      }
    }
  }

  static cv::Mat1f mask(const GnmModel& model, const std::string& group, int blur) {
    cv::Mat1f result(kMapSize, kMapSize, 0.0f);
    rasterize(select_part(model, group), [&](cv::Point at, const std::array<int, 3>&, const cv::Vec3f&) { result(at) = 1; });
    cv::GaussianBlur(result, result, {}, blur);
    return result;
  }

  cv::Mat3f positions_;
  cv::Mat1f upper_lip_, lower_lip_, mouth_, near_mouth_, sockets_;
};

// สีจริงของผิวช่วงคอถึงอก ให้แขนขาและอกของชุดต่อกับหัวได้โดยไม่เห็นรอย
cv::Vec3f chest_tone(const ModelPart& skin, const cv::Vec3f& fallback) {
  cv::Vec3d sum;
  int samples = 0;
  for (Eigen::Index v = 0; v < skin.positions.rows(); ++v) {
    if (skin.positions(v, 1) > 0.13f || skin.positions(v, 2) < 0.02f) continue;
    const Eigen::Vector2f& uv = skin.uvs[static_cast<std::size_t>(v)];
    const cv::Vec3b& color = skin.texture.at<cv::Vec3b>(std::clamp(cvFloor(uv.y() * skin.texture.rows), 0, skin.texture.rows - 1),
                                                        std::clamp(cvFloor(uv.x() * skin.texture.cols), 0, skin.texture.cols - 1));
    for (int c = 0; c < 3; ++c) sum[c] += color[c] * skin.tints(v, c) / 255.0;
    ++samples;
  }
  return samples ? cv::Vec3f(sum / samples) : fallback;
}

}  // namespace

struct FaceBuilder::Data {
  Data(const GnmModel& base, const GnmModel& expression_model)
      : model(base),
        expression_names(expression_model.expression_names()),
        neutral(base.vertices(base.neutral())),
        joints(base.joints(base.neutral().identity)),
        painter(base) {
    if (expression_model.triangles() != base.triangles()) {
      throw std::invalid_argument("blendshape กับหัวใช้ mesh คนละแบบ");
    }
    for (std::size_t i = 0; i < expression_names.size(); ++i) {
      offsets.push_back(expression_model.expression_offsets(static_cast<Eigen::Index>(i)));
    }
    ears.assign(static_cast<std::size_t>(neutral.rows()), false);
    for (const int v : base.group("ears")) ears[static_cast<std::size_t>(v)] = true;
    eyeballs.assign(static_cast<std::size_t>(neutral.rows()), false);
    for (const int v : select_part(base, "eye_exteriors").vertices) eyeballs[static_cast<std::size_t>(v)] = true;
    for (const std::size_t side : {0, 1}) eyelids[side] = eyelid_edges(side == 0);
  }

  // จุดขอบเปลือกตาบนและล่าง เรียงจากหัวตาไปหางตา
  std::array<std::vector<int>, 2> eyelid_edges(bool left) const {
    std::map<std::pair<int, int>, int> uses;
    const MeshPart outside = select_part(model, "skin_exterior");
    for (std::size_t t = 0; t < outside.triangles.size(); t += 3) {
      for (std::size_t k = 0; k < 3; ++k) {
        const int a = outside.vertices[outside.triangles[t + k]], b = outside.vertices[outside.triangles[t + (k + 1) % 3]];
        ++uses[{std::min(a, b), std::max(a, b)}];
      }
    }
    const Eigen::RowVector3f eye = joints.row(left ? kLeftEye : kRightEye);
    std::vector<int> loop;
    for (const auto& [edge, count] : uses) {
      if (count != 1) continue;
      for (const int v : {edge.first, edge.second}) {
        if ((neutral.row(v) - eye).norm() < 0.022f) loop.push_back(v);
      }
    }
    std::sort(loop.begin(), loop.end());
    loop.erase(std::unique(loop.begin(), loop.end()), loop.end());
    if (loop.size() < 12) throw std::runtime_error("หาขอบเปลือกตาในโมเดลไม่เจอ");
    const auto inward = [&](int v) { return left ? neutral(v, 0) : -neutral(v, 0); };
    const auto [inner, outer] = std::minmax_element(loop.begin(), loop.end(), [&](int a, int b) { return inward(a) < inward(b); });
    const int inner_corner = *inner, outer_corner = *outer;
    std::array<std::vector<int>, 2> lids;
    for (const int v : loop) {
      const float t = (inward(v) - inward(inner_corner)) / (inward(outer_corner) - inward(inner_corner));
      const float over = neutral(v, 1) - neutral(inner_corner, 1) - t * (neutral(outer_corner, 1) - neutral(inner_corner, 1));
      if (over >= -1e-6f) lids[0].push_back(v);
      if (over <= 1e-6f) lids[1].push_back(v);
    }
    for (std::vector<int>& lid : lids) std::sort(lid.begin(), lid.end(), [&](int a, int b) { return inward(a) < inward(b); });
    return lids;
  }

  const GnmModel& model;
  std::vector<std::string> expression_names;
  Points neutral;
  Points joints;
  std::vector<Points> offsets;
  std::vector<bool> ears, eyeballs;
  std::array<std::array<std::vector<int>, 2>, 2> eyelids;  // ตาซ้ายขวา, เปลือกบนล่าง
  SkinPainter painter;
};

namespace {

// ผิวหลังปั้นแล้ว เรียงจุดตาม GNM
struct Sculpted {
  Points positions, normals;
  JointWeights weights;
  std::vector<Points> offsets, normal_offsets;
};

// จุดที่เกาะระหว่างจุดของ GNM สามจุด จึงขยับตามสีหน้าไปด้วยกัน
struct Attached {
  std::array<int, 3> on;
  Eigen::Vector3f share;
  Eigen::RowVector3f position, normal;
  float tint = 1;

  Eigen::RowVectorXf blend(const auto& rows) const { return share[0] * rows.row(on[0]) + share[1] * rows.row(on[1]) + share[2] * rows.row(on[2]); }
};

ModelPart attach(const Sculpted& head, const std::vector<Attached>& points, std::vector<std::uint32_t> triangles) {
  ModelPart part;
  const auto count = static_cast<Eigen::Index>(points.size());
  part.positions.resize(count, 3);
  part.normals.resize(count, 3);
  part.weights.resize(count, kJointCount);
  part.tints.resize(count, 3);
  part.uvs.assign(points.size(), Eigen::Vector2f(0.5f, 0.5f));
  part.triangles = std::move(triangles);
  for (Eigen::Index i = 0; i < count; ++i) {
    const Attached& point = points[static_cast<std::size_t>(i)];
    part.positions.row(i) = point.position;
    part.normals.row(i) = point.normal;
    part.weights.row(i) = point.blend(head.weights);
    part.tints.row(i).setConstant(point.tint);
  }
  for (const Points& offset : head.offsets) {
    Points& moved = part.offsets.emplace_back(count, 3);
    part.normal_offsets.push_back(Points::Zero(count, 3));
    for (Eigen::Index i = 0; i < count; ++i) {
      moved.row(i) = points[static_cast<std::size_t>(i)].blend(offset);
    }
  }
  return part;
}

Points pick_rows(const Points& source, const std::vector<int>& vertices) {
  Points result(static_cast<Eigen::Index>(vertices.size()), 3);
  for (Eigen::Index i = 0; i < result.rows(); ++i) result.row(i) = source.row(vertices[static_cast<std::size_t>(i)]);
  return result;
}

ModelPart pick(const Sculpted& head, const MeshPart& mesh, const std::string& name, const cv::Mat& texture, Surface surface) {
  ModelPart part;
  part.name = name;
  const auto count = static_cast<Eigen::Index>(mesh.vertices.size());
  const auto rows = [&](const Points& source) { return pick_rows(source, mesh.vertices); };
  part.positions = rows(head.positions);
  part.normals = rows(head.normals);
  part.weights.resize(count, kJointCount);
  for (Eigen::Index i = 0; i < count; ++i) part.weights.row(i) = head.weights.row(mesh.vertices[static_cast<std::size_t>(i)]);
  part.tints = Points::Ones(count, 3);
  part.uvs = mesh.uvs;
  part.triangles = mesh.triangles;
  for (std::size_t c = 0; c < head.offsets.size(); ++c) {
    part.offsets.push_back(rows(head.offsets[c]));
    part.normal_offsets.push_back(rows(head.normal_offsets[c]));
  }
  part.texture = texture;
  part.surface = surface;
  return part;
}

cv::Mat plain(const cv::Vec3f& bgr) { return cv::Mat(1, 1, CV_8UC3, cv::Scalar(bgr * 255.0f)); }

// จุดบนขอบเปลือกตา along 0 คือหัวตา 1 คือหางตา
struct LidPoint {
  std::array<int, 3> on;
  Eigen::Vector3f share;
  Eigen::RowVector3f position;
};

LidPoint on_lid(const Sculpted& head, const std::vector<int>& edge, float along) {
  const auto corners = static_cast<float>(edge.size() - 1);
  const float at = std::clamp(along * corners, 0.0f, corners - 1e-3f), t = at - std::floor(at);
  const int first = edge[static_cast<std::size_t>(at)], second = edge[static_cast<std::size_t>(at) + 1];
  return {{first, second, second}, {1 - t, t, 0}, (1 - t) * head.positions.row(first) + t * head.positions.row(second)};
}

struct LashRow {
  int count;
  float length, half_width, down, curl;  // down คือทิศที่ชี้ลงก่อนงอน ลบคือชี้ขึ้น
};

ModelPart eyelashes(const Sculpted& head, const std::vector<int>& edge, const Eigen::RowVector3f& eye, const LashRow& row) {
  constexpr int kSteps = 9;
  constexpr float kPerTuft = 3.0f;  // ปลายขนตาจับกันเป็นกอ
  std::vector<Attached> points;
  std::vector<std::uint32_t> triangles;
  const float side = eye.x() > 0 ? 1.0f : -1.0f;
  for (int i = 0; i < row.count; ++i) {
    const auto seed = static_cast<std::uint32_t>(i) * 7 + static_cast<std::uint32_t>(row.count);
    const float order = static_cast<float>(i) + 0.8f * random_at(seed);
    const float along = 0.08f + 0.91f * order / static_cast<float>(row.count);
    const LidPoint root = on_lid(head, edge, along);
    const Eigen::RowVector3f outward = (root.position - eye).normalized();
    const float tuft = (std::floor(order / kPerTuft) + 0.5f) * kPerTuft - order;
    // กอเดียวกันเอนและยาวไปทางเดียวกัน แต่ละกอไม่เท่ากัน และแผ่ออกทางหางตา
    const auto clump = static_cast<std::uint32_t>(order / kPerTuft) * 13 + static_cast<std::uint32_t>(row.count) * 5;
    const float lean = 2.0f * (along - 0.38f) + 0.75f * (random_at(clump) - 0.5f) + 0.30f * (random_at(seed + 1) - 0.5f);
    const Eigen::RowVector3f forward = (outward + Eigen::RowVector3f(side * lean, -row.down + 0.55f * (random_at(clump + 1) - 0.5f) + 0.25f * (random_at(seed + 2) - 0.5f), 2.2f)).normalized();
    const float reach = row.length * (0.45f + 0.75f * std::sin(along * 2.6f)) * (0.55f + 0.35f * random_at(clump + 2) + 0.35f * random_at(seed + 3));
    const auto start = static_cast<std::uint32_t>(points.size());
    for (int s = 0; s <= kSteps; ++s) {
      const float u = static_cast<float>(s) / kSteps;
      Eigen::RowVector3f center = root.position + reach * (u * forward + row.curl * (0.35f * u * u + 0.65f * u * u * u) * Eigen::RowVector3f(0, 1, 0));
      center.x() += side * 0.00022f * tuft * u;
      const float half = row.half_width * std::sqrt(1.0f - 0.96f * u);
      for (const float edge_side : {-1.0f, 1.0f}) points.push_back({root.on, root.share, center + edge_side * half * Eigen::RowVector3f(1, 0, 0), outward});
      if (s == kSteps) break;
      const std::uint32_t k = start + static_cast<std::uint32_t>(2 * s);
      triangles.insert(triangles.end(), {k, k + 1, k + 2, k + 1, k + 3, k + 2});
    }
  }
  ModelPart part = attach(head, points, std::move(triangles));
  part.name = "lashes";
  part.texture = plain({0.03f, 0.03f, 0.04f});
  part.surface = Surface::kSkin;
  return part;
}

// หลับตาแล้วขนตาบนต้องพับลงมาทับรอยปิด ไม่ใช่ชี้ขึ้นเหมือนตอนลืมตา
void fold_when_closed(ModelPart& lashes, const Eigen::RowVector3f& eye, std::size_t closed) {
  Points& moved = lashes.offsets[closed];
  // จุดของเส้นเดียวกันเรียงจากโคน ซึ่งชิดลูกตาที่สุด
  Eigen::Index root = 0;
  for (Eigen::Index i = 0; i < lashes.positions.rows(); ++i) {
    if (i == 0 || (lashes.positions.row(i) - eye).norm() + 0.0004f < (lashes.positions.row(i - 1) - eye).norm()) root = i;
    const float rise = lashes.positions(i, 1) - lashes.positions(root, 1);
    moved.row(i) += Eigen::RowVector3f(0, -0.0016f - 1.5f * rise, 0.0008f);
  }
}

// ลูกตาห่างจากจุดหมุนเท่าไรในทิศนี้
float eyeball_radius(const ModelPart& eyes, const Eigen::RowVector3f& eye, const Eigen::RowVector3f& direction) {
  constexpr float kSpread = 0.0015f, kReach = 0.03f;  // กว้างพอให้ผิวเรียบ และไม่ไปถึงตาอีกข้าง
  float sum = 0, total = 0;
  for (Eigen::Index v = 0; v < eyes.positions.rows(); ++v) {
    const Eigen::RowVector3f from = eyes.positions.row(v) - eye;
    const float radius = from.norm();
    if (radius > kReach || from.dot(direction) <= 0) continue;
    const float share = std::exp(-(from - radius * direction).squaredNorm() / (kSpread * kSpread));
    sum += share * radius;
    total += share;
  }
  if (total <= 0) throw std::runtime_error("ไม่พบผิวลูกตาใต้เปลือกตา");
  return sum / total;
}

// น้ำตาที่คลออยู่ตามรอยต่อเปลือกตาล่างกับลูกตา เห็นเป็นเส้นเงาบางๆ
ModelPart tear_line(const Sculpted& head, const ModelPart& eyes, const std::vector<int>& edge, const Eigen::RowVector3f& eye) {
  constexpr int kAlong = 64, kAcross = 5;
  constexpr float kWidth = 0.00065f, kThick = 0.00030f;
  std::vector<Attached> points;
  std::vector<std::uint32_t> triangles;
  for (int i = 0; i <= kAlong; ++i) {
    const float along = 0.12f + 0.85f * static_cast<float>(i) / kAlong, ends = smooth(0.12f, 0.30f, along) * smooth(0.97f, 0.80f, along);
    const LidPoint lid = on_lid(head, edge, along);
    const Eigen::RowVector3f outward = (lid.position - eye).normalized();
    const float radius = eyeball_radius(eyes, eye, outward);
    const Eigen::RowVector3f up = (Eigen::RowVector3f(0, 1, 0) - outward.y() * outward).normalized();
    for (int k = 0; k <= kAcross; ++k) {
      const float t = static_cast<float>(k) / kAcross;
      // ผิวน้ำโค้งเว้าจากขอบเปลือกตาขึ้นไปแนบลูกตา
      const Eigen::RowVector3f direction = (outward + up * (kWidth * (0.15f + 0.85f * ends) * (t - 0.15f) / radius)).normalized();
      const Eigen::RowVector3f position = eye + direction * (radius - 0.0002f + 0.00024f * smooth(0.0f, 0.3f, ends) + kThick * ends * (1 - t) * (1 - t));
      points.push_back({lid.on, lid.share, position, (direction * (0.5f + 0.5f * t) + up * (0.8f * (1 - t))).normalized()});
    }
  }
  for (std::uint32_t i = 0; i < kAlong; ++i) {
    for (std::uint32_t k = 0; k < kAcross; ++k) {
      const std::uint32_t a = i * (kAcross + 1) + k, b = a + kAcross + 1;
      triangles.insert(triangles.end(), {a, b, a + 1, a + 1, b, b + 1});
    }
  }
  ModelPart part = attach(head, points, std::move(triangles));
  part.name = "tears";
  part.texture = plain({0.46f, 0.49f, 0.60f});
  part.surface = Surface::kGloss;
  return part;
}

// เนื้อชมพูที่หัวตา ขึงระหว่างเปลือกตาบนกับล่างแล้วมุดเข้าใต้ลูกตา
ModelPart eye_corner(const Sculpted& head, const ModelPart& eyes, const std::vector<int>& upper, const std::vector<int>& lower, const Eigen::RowVector3f& eye) {
  constexpr int kAlong = 32, kAcross = 12;
  constexpr float kReach = 0.42f, kBeyond = 0.12f;  // สัดส่วนของช่องตานับจากหัวตา และส่วนที่เลยเข้าไปอุดมุม
  std::vector<Attached> points;
  std::vector<Eigen::Vector2f> uvs;
  std::vector<std::uint32_t> triangles;
  for (int i = 0; i <= kAlong; ++i) {
    const float run = -kBeyond + (kReach + kBeyond) * static_cast<float>(i) / kAlong, along = std::max(run, 0.0f);
    LidPoint above = on_lid(head, upper, along), below = on_lid(head, lower, along);
    const Eigen::RowVector3f past = 0.5f * (above.position + below.position - on_lid(head, upper, kBeyond).position - on_lid(head, lower, kBeyond).position) * std::max(-run, 0.0f) / kBeyond;
    above.position += past;
    below.position += past;
    for (int k = 0; k <= kAcross; ++k) {
      const float t = -0.12f + 1.24f * static_cast<float>(k) / kAcross;  // เลยเข้าใต้เปลือกตาทั้งสองข้าง
      const Eigen::RowVector3f across = below.position + t * (above.position - below.position), out = (across - eye).normalized();
      const float globe = eyeball_radius(eyes, eye, out) - 0.0006f, mound = 0.0008f * bump({along - 0.09f, 0.6f * (t - 0.45f), 0}, Eigen::Vector3f::Zero(), 0.09f);
      const float radius = std::lerp(std::max((across - eye).norm() - 0.0014f, globe), globe, smooth(0.10f, 0.32f, along)) + mound;
      const float share = std::clamp(t, 0.0f, 1.0f);
      Attached point{{below.on[below.share[1] > 0.5f ? 1 : 0], above.on[0], above.on[1]}, {1 - share, share * above.share[0], share * above.share[1]}, eye + radius * out, out};
      point.tint = 0.85f + 0.15f * smooth(0.0f, 0.10f, along);
      points.push_back(point);
      uvs.emplace_back((static_cast<float>(i) + 0.5f) / (kAlong + 1), (static_cast<float>(k) + 0.5f) / (kAcross + 1));
    }
  }
  constexpr std::uint32_t kRow = kAcross + 1;
  std::vector<Eigen::Vector3f> normals(points.size(), Eigen::Vector3f::Zero());
  for (std::uint32_t i = 0; i < kAlong; ++i) {
    for (std::uint32_t k = 0; k < kAcross; ++k) {
      const std::uint32_t a = i * kRow + k, b = a + kRow;
      triangles.insert(triangles.end(), {a, b, a + 1, a + 1, b, b + 1});
      const Eigen::Vector3f face = Eigen::Vector3f((points[b].position - points[a].position).transpose()).cross(Eigen::Vector3f((points[a + 1].position - points[a].position).transpose()));
      for (const std::uint32_t v : {a, b, a + 1, b + 1}) normals[v] += face.dot(points[a].normal.transpose()) < 0 ? Eigen::Vector3f(-face) : face;
    }
  }
  for (std::size_t v = 0; v < points.size(); ++v) {
    if (normals[v].norm() > 0) points[v].normal = (0.5f * normals[v].normalized().transpose() + points[v].normal).normalized();
  }
  ModelPart part = attach(head, points, std::move(triangles));
  part.name = "eye corners";
  // เนื้อชมพูกว้างราว 3 มม. แล้วค่อยๆ กลายเป็นขาวตา รอยที่มุดใต้ลูกตาจึงไม่เห็นเป็นเส้น
  part.uvs = std::move(uvs);
  cv::Mat3b flesh(32, 128);
  flesh.forEach([&](cv::Vec3b& pixel, const int* at) {
    const float along = -kBeyond + (kReach + kBeyond) * (static_cast<float>(at[1]) + 0.5f) / 128, across = static_cast<float>(at[0]) / 32;
    const float uneven = noise({along * 60, across * 5, 2}) + 0.5f * noise({along * 170, across * 14, 6});
    pixel = mix(cv::Vec3f(0.46f, 0.47f, 0.70f) * (1 + 0.07f * uneven), {0.50f, 0.54f, 0.62f}, smooth(0.06f, 0.17f, along + 0.02f * uneven)) * 255.0f;
  });
  part.texture = flesh;
  part.surface = Surface::kWet;
  return part;
}

// เส้นขนบนผิว: ปลูกตามความหนาแน่น แล้วเอนไปตามทิศที่กำหนด
struct Fuzz {
  std::string name;
  float per_area;     // เส้นต่อตารางเมตรที่ความหนาแน่น 1
  float half_width;   // เมตร
  cv::Vec3f color;
  // รับตำแหน่งบนหัวกลาง uv และค่าสุ่ม คืนความยาวเป็นเมตร (0 = ไม่มีขน) และทิศ
  std::function<std::pair<float, Eigen::Vector3f>(const Eigen::Vector3f&, const Eigen::Vector2f&, std::uint32_t)> grow;
};

ModelPart plant(const Sculpted& head, const MeshPart& skin, const Points& neutral, const Fuzz& fuzz) {
  constexpr int kSteps = 4;
  std::vector<Attached> points;
  std::vector<std::uint32_t> triangles;
  std::uint32_t seed = 1;
  for (std::size_t t = 0; t < skin.triangles.size(); t += 3) {
    const std::uint32_t* c = &skin.triangles[t];
    const std::array<int, 3> on = {skin.vertices[c[0]], skin.vertices[c[1]], skin.vertices[c[2]]};
    if (neutral(on[0], 1) < 0.17f || neutral(on[0], 2) < 0.03f) continue;
    const auto corner = [&](const Points& rows, std::size_t k) { return Eigen::Vector3f(rows.row(on[k]).transpose()); };
    const Eigen::Vector3f a = corner(head.positions, 0), b = corner(head.positions, 1), d = corner(head.positions, 2);
    const float wanted = 0.5f * (b - a).cross(d - a).norm() * fuzz.per_area;
    const int tries = static_cast<int>(wanted + random_at(static_cast<std::uint32_t>(t) + 31));
    for (int i = 0; i < tries; ++i, seed += 8) {
      float x = random_at(seed), y = random_at(seed + 1);
      if (x + y > 1) x = 1 - x, y = 1 - y;
      const Eigen::Vector3f share(1 - x - y, x, y);
      const Eigen::Vector3f rest = share[0] * corner(neutral, 0) + share[1] * corner(neutral, 1) + share[2] * corner(neutral, 2);
      const Eigen::Vector2f uv = share[0] * skin.uvs[c[0]] + share[1] * skin.uvs[c[1]] + share[2] * skin.uvs[c[2]];
      const auto [length, lean] = fuzz.grow(rest, uv, seed + 2);
      if (length <= 0) continue;
      const Eigen::Vector3f normal = (share[0] * corner(head.normals, 0) + share[1] * corner(head.normals, 1) + share[2] * corner(head.normals, 2)).normalized();
      const Eigen::Vector3f flow = (lean - lean.dot(normal) * normal).normalized();
      const Eigen::Vector3f across = flow.cross(normal);
      const Eigen::Vector3f root = share[0] * a + share[1] * b + share[2] * d;
      const float shade = 0.65f + 0.8f * random_at(seed + 6), bend = 0.5f * (random_at(seed + 7) - 0.5f);
      const auto start = static_cast<std::uint32_t>(points.size());
      for (int s = 0; s <= kSteps; ++s) {
        const float u = static_cast<float>(s) / kSteps;
        // โผล่พ้นผิวแล้วเอนราบลง
        const Eigen::Vector3f center = root + length * (u * flow + (0.34f * u - 0.22f * u * u) * normal + bend * u * u * across);
        const float half = fuzz.half_width * (1 - 0.8f * u * u);
        points.push_back({on, share, (center - half * across).transpose(), normal.transpose(), shade});
        points.push_back({on, share, (center + half * across).transpose(), normal.transpose(), shade});
        if (s == kSteps) break;
        const std::uint32_t k = start + static_cast<std::uint32_t>(2 * s);
        triangles.insert(triangles.end(), {k, k + 1, k + 2, k + 1, k + 3, k + 2});
      }
    }
  }
  ModelPart part = attach(head, points, std::move(triangles));
  part.name = fuzz.name;
  part.texture = plain(fuzz.color);
  part.surface = Surface::kFuzz;
  return part;
}

ModelPart eyebrows(const Sculpted& head, const MeshPart& skin, const Points& neutral, const FaceStyle& style) {
  const auto grow = [&style](const Eigen::Vector3f& p, const Eigen::Vector2f& uv, std::uint32_t seed) -> std::pair<float, Eigen::Vector3f> {
    const float side = std::abs(uv.x() - 0.5f), density = SkinPainter::brow_area(style, side, uv.y());
    if (random_at(seed) >= density) return {0, Eigen::Vector3f::Zero()};
    const float along = std::clamp((side - 0.027f) / 0.112f, 0.0f, 1.0f);
    const float above = (SkinPainter::brow_line(style, along) - uv.y()) / style.brow_width;  // บวกคือขอบบน
    // หัวคิ้วชี้ขึ้น ขนบนกับขนล่างลู่เข้าหากันไปทางหางคิ้ว
    const float up = 1.5f * smooth(0.30f, 0.0f, along) + 0.25f - 0.55f * above - 0.65f * along + 0.5f * (random_at(seed + 1) - 0.5f);
    const float length = (0.0052f + 0.0035f * random_at(seed + 2)) * (0.6f + 0.4f * density) * (1 - 0.35f * along);
    return {length, Eigen::Vector3f(p.x() > 0 ? 1.0f : -1.0f, up, 0)};
  };
  return plant(head, skin, neutral, {"brows", 3.0e6f * style.brow_strength, 0.000050f, style.brow_color, grow});
}

ModelPart whiskers(const Sculpted& head, const MeshPart& skin, const Points& neutral, const FaceStyle& style) {
  constexpr float kBeardArea = 0.0085f;  // ตารางเมตรโดยประมาณ ใช้แปลงจำนวนเส้นเป็นความหนาแน่น
  const auto grow = [](const Eigen::Vector3f& p, const Eigen::Vector2f&, std::uint32_t seed) -> std::pair<float, Eigen::Vector3f> {
    const float area = beard_area(p) * (p.y() > 0.235f ? 1.0f : bump({p.x(), p.y(), p.z()}, {0, 0.208f, 0.12f}, 0.032f));
    if (random_at(seed) >= area) return {0, Eigen::Vector3f::Zero()};
    return {0.0016f + 0.0022f * random_at(seed + 1), Eigen::Vector3f(18 * p.x() + 0.6f * (random_at(seed + 2) - 0.5f), -1, 0)};
  };
  return plant(head, skin, neutral, {"whiskers", static_cast<float>(style.whiskers) / kBeardArea * 3, 0.00010f, style.brow_color, grow});
}

ModelPart tusks(const Sculpted& head, const GnmModel& model) {
  constexpr int kSides = 12, kSteps = 8;
  std::vector<Attached> points;
  std::vector<std::uint32_t> triangles;
  for (const float side : {-1.0f, 1.0f}) {
    const Eigen::RowVector3f target(side * 0.0185f, 0.2300f, 0.116f);
    int nearest = -1;
    for (const int v : model.group("lower_teeth_and_gums")) {
      if (nearest < 0 || (head.positions.row(v) - target).norm() < (head.positions.row(nearest) - target).norm()) nearest = v;
    }
    const Eigen::RowVector3f base = head.positions.row(nearest) + Eigen::RowVector3f(0, -0.004f, 0.003f);
    const auto start = static_cast<std::uint32_t>(points.size());
    for (int s = 0; s <= kSteps; ++s) {
      const float u = static_cast<float>(s) / kSteps;
      const Eigen::RowVector3f center = base + Eigen::RowVector3f(side * 0.005f * u, 0.024f * u, 0.0135f * std::sin(u * 2.2f));
      const float radius = 0.0042f * std::sqrt(1.0f - 0.97f * u * u);
      for (int k = 0; k < kSides; ++k) {
        const float angle = 6.2831853f * static_cast<float>(k) / kSides;
        const Eigen::RowVector3f out(std::cos(angle), 0, std::sin(angle));
        points.push_back({{nearest, nearest, nearest}, {1, 0, 0}, center + radius * out, (out + Eigen::RowVector3f(0, 0.3f * u, 0)).normalized()});
        if (s == kSteps) continue;
        const auto a = start + static_cast<std::uint32_t>(s * kSides + k), b = start + static_cast<std::uint32_t>(s * kSides + (k + 1) % kSides);
        triangles.insert(triangles.end(), {a, a + kSides, b, b, a + kSides, b + kSides});
      }
    }
  }
  ModelPart part = attach(head, points, std::move(triangles));
  part.name = "tusks";
  part.texture = plain({0.66f, 0.82f, 0.88f});
  part.surface = Surface::kWet;
  return part;
}

}  // namespace

FaceBuilder::FaceBuilder(const GnmModel& model, const GnmModel& expressions)
    : data_(std::make_unique<Data>(model, expressions)) {}
FaceBuilder::~FaceBuilder() = default;

std::size_t FaceBuilder::count() { return kStyles.size(); }
const wchar_t* FaceBuilder::name(std::size_t index) { return kStyles.at(index).name; }
std::optional<Signature> FaceBuilder::signature(std::size_t index) { return kStyles.at(index).signature; }

Face FaceBuilder::build(std::size_t index) const {
  const FaceStyle& style = kStyles.at(index);
  const Data& data = *data_;
  const Sculptor sculpt(style, data.joints);
  const Eigen::Index count = data.neutral.rows();

  Points shaped = data.neutral;
  // ตาหยี: ปิดเปลือกตาไว้ส่วนหนึ่ง แล้วลดระยะของช่องหลับตาลงเท่ากัน จึงยังหลับสนิทพอดี
  std::vector<Points> offsets = data.offsets;
  if (style.squint > 0) {
    for (std::size_t c = 0; c < offsets.size(); ++c) {
      if (data.expression_names[c] != "eyes_closed_l" && data.expression_names[c] != "eyes_closed_r") continue;
      shaped += style.squint * offsets[c];
      offsets[c] *= 1 - style.squint;
    }
  }
  if (style.ears != 1) {
    for (Eigen::Index v = 0; v < count; ++v) {
      if (!data.ears[static_cast<std::size_t>(v)]) continue;
      const Eigen::RowVector3f base(shaped(v, 0) > 0 ? 0.075f : -0.075f, 0.285f, 0.018f);
      shaped.row(v) += (style.ears - 1) * smooth(0.074f, 0.084f, std::abs(shaped(v, 0))) * (shaped.row(v) - base);
    }
  }
  if (style.ear_tips > 0) {  // ดึงครึ่งบนของหูให้แหลมไปข้างหลัง
    for (Eigen::Index v = 0; v < count; ++v) {
      if (!data.ears[static_cast<std::size_t>(v)]) continue;
      const float up = smooth(0.268f, 0.303f, shaped(v, 1)) * smooth(0.074f, 0.088f, std::abs(shaped(v, 0)));
      const float side = shaped(v, 0) > 0 ? 1.0f : -1.0f;
      shaped.row(v) += style.ear_tips * up * up * Eigen::RowVector3f(side * 0.030f, 0.036f, -0.026f);
    }
  }
  const auto sculpt_all = [&](const Points& source) {
    Points result(count, 3);
    cv::parallel_for_({0, static_cast<int>(count)}, [&](const cv::Range& range) {
      for (int v = range.start; v < range.end; ++v) {
        const Eigen::Vector3f p = source.row(v).transpose();
        result.row(v) = (data.eyeballs[static_cast<std::size_t>(v)] ? sculpt.eyeball(p) : sculpt(p)).transpose();
      }
    });
    return result;
  };
  Sculpted head;
  head.positions = sculpt_all(shaped);
  head.normals = vertex_normals(head.positions, data.model.triangles());
  const auto rest_normals = head.normals;
  for (Eigen::Index v = 0; v < count; ++v) {
    // แสงบนชายคอคิดจากผิวอกด้วย สองผิวจึงสว่างเท่ากันตรงรอยต่อ
    const float on = Sculptor::joined(shaped.row(v).transpose());
    if (on > 0) head.normals.row(v) = ((1 - on) * head.normals.row(v) + on * Sculptor::bust_normal(head.positions.row(v).transpose()).transpose()).normalized();
  }
  head.weights.resize(count, kJointCount);
  for (Eigen::Index v = 0; v < count; ++v) {
    // ไหล่อยู่กับลำตัว ให้คอหมุนโดยไม่ดันเสื้อ
    head.weights.row(v) = data.model.joint_weights(static_cast<int>(v)).transpose() * smooth(0.125f, 0.165f, data.neutral(v, 1));
  }
  for (const Points& offset : offsets) {
    const Points moved = sculpt_all(shaped + offset);
    head.offsets.push_back(moved - head.positions);
    head.normal_offsets.push_back(vertex_normals(moved, data.model.triangles()) - rest_normals);
  }

  Face face;
  face.expression_names = data.expression_names;
  face.joint_parents = data.model.joint_parents();
  for (int j = 0; j < kJointCount; ++j) face.joints.col(j) = sculpt(data.joints.row(j).transpose());
  const auto part = [&](const std::string& group) { return select_part(data.model, group); };
  const Skin skin = data.painter.paint(style);
  face.parts.push_back(pick(head, part("skin"), "skin", skin.color, Surface::kSkin));
  face.parts.front().relief = skin.relief;
  face.skin_tone = chest_tone(face.parts.front(), style.skin);
  // เทียบกับชายที่ส่วนสูงเท่ากัน ไหล่หญิงแคบกว่าราว 6% สะโพกกว้างกว่าราว 7% (ANSUR II)
  if (style.female) face.build = {-0.06f, -0.10f, 0.05f};
  face.parts.front().tints = pick_rows(skin_traits(head.positions, head.normals, data.model.triangles(), data.ears), part("skin").vertices);
  const std::size_t eyeballs = face.parts.size();
  face.parts.push_back(pick(head, part("eye_exteriors"), "eyes", eye_texture(style), Surface::kEye));
  face.parts.push_back(pick(head, part("teeth"), "teeth", plain({0.80f, 0.89f, 0.93f}), Surface::kWet));
  face.parts.push_back(pick(head, part("gums"), "gums", plain({0.38f, 0.36f, 0.70f}), Surface::kWet));
  face.parts.push_back(pick(head, part("tongue"), "tongue", plain({0.44f, 0.42f, 0.80f}), Surface::kWet));
  // ยิ่งลึกในปากยิ่งมืด
  for (std::size_t i = 2; i < face.parts.size(); ++i) {
    ModelPart& inside = face.parts[i];
    for (Eigen::Index v = 0; v < inside.tints.rows(); ++v) {
      inside.tints.row(v).setConstant(0.22f + 0.78f * smooth(0.075f, 0.118f, inside.positions(v, 2)));
    }
  }
  if (style.lashes > 0) {
    const float made_up = smooth(0.0035f, 0.0070f, style.lashes);  // ขนตางอนตามความยาว
    for (const std::size_t side : {std::size_t{0}, std::size_t{1}}) {
      const auto closed = std::find(data.expression_names.begin(), data.expression_names.end(), side == 0 ? "eyes_closed_l" : "eyes_closed_r");
      if (closed == data.expression_names.end()) throw std::runtime_error("โมเดลไม่มีช่องสีหน้าหลับตา");
      const Eigen::RowVector3f eye = face.joints.col(side == 0 ? kLeftEye : kRightEye).transpose();
      const auto& [upper, lower] = data.eyelids[side];
      face.parts.push_back(eyelashes(head, upper, eye, {200, 0.80f * style.lashes + 0.0026f, 0.000070f, std::lerp(1.25f, 0.80f, made_up), std::lerp(0.26f, 0.60f, made_up)}));
      fold_when_closed(face.parts.back(), eye, static_cast<std::size_t>(closed - data.expression_names.begin()));
      face.parts.push_back(eyelashes(head, lower, eye, {75, 0.36f * style.lashes + 0.0012f, 0.000042f, 1.4f, 0.05f}));
      face.parts.push_back(tear_line(head, face.parts[eyeballs], lower, eye));
      face.parts.push_back(eye_corner(head, face.parts[eyeballs], upper, lower, eye));
    }
  }
  face.parts.push_back(eyebrows(head, part("skin"), data.neutral, style));
  if (style.whiskers > 0) face.parts.push_back(whiskers(head, part("skin"), data.neutral, style));
  if (style.tusks) face.parts.push_back(tusks(head, data.model));
  return face;
}

}  // namespace cloneface
