#pragma once

#include <optional>
#include <vector>

#include "live_face/face_tracker.h"
#include "live_face/one_euro.h"
#include "live_presenter/face_crop.h"
#include "live_presenter/portrait.h"

namespace cloneface {

// หน้านิ่งที่ใช้เป็นจุดเริ่มได้: มองตรง ตาเปิด ปากปิด ไม่ยิ้ม ไม่เลิกคิ้ว
bool is_calm(const FaceObservation& face);

// กรอบรอบหน้าคนหน้ากล้อง ไม่ติดหน้าเป๊ะ พิธีกรจึงโยกตัวตามได้ แต่ค่อยๆ ตามไปจนหน้ากลับมาอยู่กลางกรอบ
class FaceFollower {
 public:
  FaceCrop follow(const std::vector<cv::Point3f>& points, double seconds);
  void reset() { crop_.reset(); }

 private:
  std::optional<FaceCrop> crop_;
  double seconds_ = 0;
};

// จำหน้านิ่งของคนแสดง แล้วให้ท่าที่เรียบต่อเนื่องสำหรับส่งต่อให้พิธีกร
class Acting {
 public:
  Acting();

  // หาหน้านิ่งใหม่จากภาพที่จะเห็นต่อจากนี้ ใช้เวลาราว 1 วินาที
  void calibrate();
  // ใช้เมื่อรู้หน้านิ่งอยู่แล้ว
  void set_neutral(const Motion& neutral);
  bool calibrating() const { return !neutral_; }

  // เรียกหนึ่งครั้งต่อหนึ่งภาพที่เห็นหน้า calm มาจาก is_calm
  void observe(const Motion& seen, bool calm, double seconds);

  struct Pose {
    Motion now, neutral;
    bool resting;  // เท่ากับหน้านิ่งพอดี
  };
  // เมื่อไม่เห็นหน้าสักพักจะค่อยๆ กลับไปหน้านิ่ง
  Pose pose(double seconds);

 private:
  std::optional<Motion> neutral_;
  Motion goal_;           // neutral_ ค่อยๆ เปลี่ยนไปหา
  bool settled_ = false;  // false คือใช้หน้าชั่วคราวอยู่ ยังหาหน้านิ่งจริงต่อ
  Motion latest_;
  std::vector<Motion> samples_;  // ระหว่างหาหน้านิ่ง
  bool all_calm_ = true;         // ของ samples_
  double calm_from_ = 0, watched_from_ = 0;
  OneEuro turn_, place_, expression_;
  double seen_at_ = 0, posed_at_ = 0;
  float strength_ = 0;  // 0 คือหน้านิ่ง 1 คือทำตามเต็มที่
};

}  // namespace cloneface
