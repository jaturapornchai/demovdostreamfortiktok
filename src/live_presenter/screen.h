#pragma once

#include <memory>
#include <opencv2/core.hpp>

#include "build_head/gpu.h"
#include "live_presenter/fine_skin.h"

namespace cloneface {

// สิ่งที่ภาพจากกล้องจริงมีแต่ภาพนิ่งไม่มี
struct Liveliness {
  cv::Point2f sway;    // กล้องขยับ เป็นพิกเซลของภาพนิ่ง
  float low = 0;       // กล้องก้ม 0 คือหน้าอยู่กลาง 1 คือเห็นถึงขอบล่างของภาพ
  float breath = 0;    // ไหล่กับอกยกขึ้น เป็นพิกเซลของภาพนิ่ง
  float grain = 0;     // ความแรงของเม็ดภาพ 0-1
  float seed = 0;      // เปลี่ยนทุกภาพ เม็ดภาพจึงไม่ค้างที่เดิม
  bool seated = false; // หัวขยับน้อย ฉากหลังข้างหัวจึงใช้ของภาพนิ่งได้
};

// ประกอบภาพทุกชั้นขึ้นหน้าต่างหรือภาพในหน่วยความจำ พื้นที่ทุกอันเป็นพิกเซล นับจากมุมซ้ายบน
class Screen {
 public:
  Screen();
  ~Screen();

  // ภาพนิ่งของพิธีกร
  void set_picture(const cv::Mat& bgr);
  // วางทับภาพนิ่ง หรือทับ picture ของหน้านั้นเอง
  void set_face(const PaintedFace& face);
  // แผ่นที่ Page วาด
  void set_page(const cv::Mat& bgra);

  // canvas คือ framebuffer ที่จะวาดลง 0 คือหน้าต่าง
  void begin(cv::Size size, GLuint canvas = 0);
  // ภาพเต็มพื้นที่ closeup คือซูมเข้าหาหน้ากี่เท่า arrived คือเปลี่ยนจากหน้าก่อนมาเป็นหน้าล่าสุดแล้วแค่ไหน 0-1
  void draw_person(const cv::Rect2f& area, float closeup, const Liveliness& liveliness = {}, float arrived = 1) const;
  void draw_page(const cv::Rect2f& area) const;
  // ภาพที่วาดไปแล้วตั้งแต่ begin เป็น BGR
  cv::Mat snapshot() const;

 private:
  class LiveTexture;
  struct FaceLayer;
  struct WayLayer;
  struct Film;
  void place(const GpuProgram& program, const cv::Rect2f& area) const;
  void set_film(const PaintedFace& face);
  void stretch_skin(const PaintedFace& face);
  void draw_corners(GLuint buffer, GLsizei count) const;
  void find_way(float arrived) const;

  GpuProgram person_, layer_, stretch_, way_;
  std::unique_ptr<FaceLayer> face_, before_;  // หน้าล่าสุด และหน้าก่อนนั้น
  std::unique_ptr<LiveTexture> picture_, page_, detail_;
  std::shared_ptr<const FineSkin> loaded_skin_;  // ที่อยู่ใน detail_
  std::unique_ptr<WayLayer> between_;
  std::unique_ptr<Film> film_;
  bool has_face_ = false, has_before_ = false;
  FaceCrop crop_;
  cv::Size window_;
  GLuint canvas_ = 0;
  GLuint empty_array_ = 0, skin_array_ = 0, skin_buffer_ = 0, way_buffer_ = 0;
};

}  // namespace cloneface
