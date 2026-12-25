#pragma once

#include <memory>
#include <opencv2/core.hpp>
#include <vector>

#include "live_presenter/face_crop.h"

namespace cloneface {

// รูขุมขนและประกายผิวที่โมเดลวาดไม่ได้ เก็บจากภาพนิ่งแล้วเลื่อนตามผิวที่ขยับ
// ตำแหน่งทุกอย่างเป็น 0-1 ในกรอบหน้า
struct FineSkin {
  cv::Mat detail;                   // BGR ที่ต้องบวกเพิ่ม 128 คือไม่เปลี่ยน
  std::vector<cv::Point2f> points;  // จุดบนหน้าในภาพ detail
  std::vector<cv::Vec3i> triangles;
  std::vector<cv::Vec3i> mouth;     // สามเหลี่ยมในช่องปาก ไม่มีรายละเอียดผิว
};

// จุดบนผิวหน้าจาก FaceTracker (ไม่รวมม่านตา)
std::vector<cv::Point2f> skin_points(const std::vector<cv::Point3f>& points, cv::Size image);

// still คือหน้าในภาพนิ่ง drawn คือหน้าเดียวกันที่โมเดลวาดในท่าเดิม points คือจุดบน drawn
FineSkin find_fine_skin(const cv::Mat& still, const cv::Mat& drawn, std::vector<cv::Point2f> points);

// ความแรงของรายละเอียดที่แต่ละจุดเมื่อหน้าขยับไปอยู่ที่ now น้อยลงเมื่อผิวหันข้างจนแคบ
std::vector<float> skin_strength(const FineSkin& skin, const std::vector<cv::Point2f>& now);

// จุดเดียวกันบนหน้าในสองภาพที่อยู่ติดกัน trust คือเชื่อภาพหลังแค่ไหนเทียบกับภาพก่อน 0-1
struct Between {
  cv::Point2f before, now;
  float trust;
};

// ทุกสามจุดเป็นหนึ่งสามเหลี่ยม ใช้เลื่อนภาพก่อนไปหาภาพหลังแทนการซ้อนจาง ซึ่งเห็นตาและฟันเป็นเงาซ้อน
// ตาที่กำลังเปิดหรือปากที่กำลังอ้าเชื่อภาพที่เปิดกว้างกว่า อีกภาพไม่มีลูกตาหรือฟันให้ใช้ รอบหน้าออกไปค่อยๆ เลื่อนน้อยลงจนนิ่ง
std::vector<Between> between_faces(const FineSkin& skin, const std::vector<cv::Point2f>& before, const std::vector<cv::Point2f>& now);

// หน้าที่ AI วาดหนึ่งภาพ
struct PaintedFace {
  cv::Mat image;  // BGR ว่างคือตรงกับภาพนิ่ง
  FaceCrop crop;  // ตำแหน่งของ image ในภาพนิ่ง
  std::shared_ptr<const FineSkin> skin;
  std::vector<cv::Point2f> points;  // ของ skin ในภาพนี้ ว่างคือไม่ใส่รายละเอียดผิว
  cv::Mat picture = {};  // ภาพเต็มจากวิดีโอที่ image วางทับ BGR ว่างคือวางทับภาพนิ่ง
  cv::Mat flow = {};     // ของ picture ดู Footage::Frame
};

}  // namespace cloneface
