#pragma once

#include <Eigen/Core>
#include <filesystem>
#include <opencv2/core.hpp>
#include <utility>
#include <vector>

#include "live_presenter/face_crop.h"
#include "live_presenter/neural_net.h"

namespace cloneface {

inline constexpr int kFacePixels = 256;      // ภาพหน้าที่โมเดลอ่าน
inline constexpr int kPortraitPixels = 512;  // ภาพหน้าที่โมเดลวาด

// จุดหลัก 21 จุดของ LivePortrait
using KeyPoints = Eigen::Matrix<float, 21, 3, Eigen::RowMajor>;

// ท่าหัวและสีหน้าที่โมเดลอ่านได้จากภาพหนึ่งภาพ
struct Motion {
  Eigen::Vector3f angles = Eigen::Vector3f::Zero();  // ก้มเงย หันข้าง เอียง (องศา)
  Eigen::Vector3f shift = Eigen::Vector3f::Zero();
  float scale = 1;
  KeyPoints canonical = KeyPoints::Zero();   // รูปหน้าของคนนั้น
  KeyPoints expression = KeyPoints::Zero();  // ระยะที่สีหน้าขยับจุด
  Eigen::Array2f eyes = Eigen::Array2f::Ones();  // ความสูงช่องตาต่อความกว้าง จาก eye_openness
  float relaxed = 0;  // ปากคลายจากยิ้มในภาพนิ่งไปหาหน้านิ่งของคนที่ทำตาม 0 คือไม่คลาย 1 คือเหมือนเขา
};

// ตาทางซ้ายแล้วขวาของภาพ points มาจาก FaceTracker
Eigen::Array2f eye_openness(const std::vector<cv::Point3f>& points);

// อ่านท่าหัวและสีหน้าจากภาพหน้าของใครก็ได้
class MotionReader {
 public:
  MotionReader(NeuralRuntime& runtime, const std::filesystem::path& models);
  // face เป็น BGR ขนาด kFacePixels
  Motion read(const cv::Mat& face);

 private:
  NeuralNet net_;
};

// สิ่งที่โมเดลต้องรู้จากภาพหนึ่งภาพก่อนวาดต่อจากภาพนั้น
struct Look {
  Motion motion;
  KeyPoints rest = KeyPoints::Zero();  // จุดของภาพ
  KeyPoints shut = KeyPoints::Zero();  // expression ที่เพิ่มแล้วตาหลับสนิท
  std::vector<float> features;
};

// วาดคนในภาพนิ่งหนึ่งภาพให้ขยับหัวและสีหน้าตามคนอื่น ด้วยวิธีของ LivePortrait (Guo et al. 2024)
class Portrait {
 public:
  Portrait(NeuralRuntime& runtime, const std::filesystem::path& models);

  // points คือจุดบนหน้าในภาพจาก FaceTracker
  void set_person(const cv::Mat& picture, const std::vector<cv::Point3f>& points, MotionReader& reader);
  // อ่านภาพของคนเดียวกันในท่าอื่น มุมกล้องเดิม ขนาดภาพต่างได้ เรียกพร้อมกับ draw จากอีก thread ได้ ภาพถัดไปจึงไม่ต้องรอ
  Look look_at(const cv::Mat& picture, const std::vector<cv::Point3f>& points, MotionReader& reader);
  // วาดต่อจากภาพนั้นแทน ปากยังตั้งต้นจากภาพใน set_person
  void set_pose(Look look) { look_ = std::move(look); }
  // ตำแหน่งของภาพที่ draw วาดในภาพนิ่ง
  const FaceCrop& crop() const { return crop_; }

  // ขยับเท่าที่ now ต่างจาก neutral ซึ่งเป็นหน้านิ่งของคนเดียวกัน ได้ภาพ BGR ขนาด kPortraitPixels
  // ตาปิดอย่างน้อยเท่าที่ eyes ลดลง เพราะบางหน้าโมเดลอ่านสีหน้าได้อ่อนจนพิธีกรหลับตาไม่สนิท
  cv::Mat draw(const Motion& now, const Motion& neutral);

 private:
  float attention() const;
  Look study(const cv::Mat& face, const Eigen::Array2f& open, MotionReader& reader);
  KeyPoints stitch(const KeyPoints& moved);
  void close_eyes(KeyPoints& change, const Eigen::Array2f& openness) const;

  NeuralNet appearance_, warp_, stitching_, eyelids_;
  FaceCrop crop_;
  int width_ = 0;  // ของภาพใน set_person
  Look look_;      // ของภาพที่วาดต่อ
  Motion still_;   // ของภาพใน set_person
};

}  // namespace cloneface
