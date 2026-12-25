#pragma once

#include <array>
#include <opencv2/core.hpp>
#include <optional>
#include <vector>

#include "live_face/body_tracker.h"
#include "live_face/face_tracker.h"
#include "live_face/hand_tracker.h"
#include "live_face/limbs.h"
#include "live_face/one_euro.h"

namespace cloneface {

// แปลงแขนและมือที่กล้องเห็นเป็นท่าแขน มือ และนิ้วของตัวละคร ข้างที่ไม่เห็นห้อยลงข้างตัว
// เห็นมือ: ข้อมือและนิ้วมาจากมือ ศอกมาจากแขน  เห็นแค่แขน: ทั้งท่ามาจากแขน นิ้วอยู่ท่าพัก
class ArmPerformer {
 public:
  // เรียกหนึ่งครั้งต่อหนึ่งภาพจากกล้อง seconds ต้องเพิ่มขึ้นเรื่อยๆ
  void observe(const std::vector<HandObservation>& hands, const std::optional<BodyObservation>& body,
               const std::optional<FaceObservation>& face, cv::Size image, double seconds);
  // ท่า ณ เวลานี้ เรียกถี่กว่ากล้องได้
  LimbPose pose(double seconds);

 private:
  // สปริงหน่วงพอดี: ออกตัวและหยุดอย่างมีน้ำหนัก ไม่เลยเป้า
  struct Spring {
    float value = 0, speed = 0;
    void pull(float goal, float stiffness, float dt);
  };
  // ค่าที่วัดได้จากมือหรือจากแขน
  struct Source {
    OneEuro filter;
    Eigen::ArrayXf target{}, shown{}, speed{};
    double seen = -1e9;

    void see(const Eigen::ArrayXf& measured, double seconds);
    bool fresh(double seconds) const;
    void follow(float dt, bool jump);
  };
  struct Arm {
    // เร็วตามแขนที่ขยับจริง แต่นิ่งเมื่อแขนนิ่ง
    Source hand{{1.6f, 6.0f}}, body{{1.2f, 5.0f}};
    Spring share{};     // 0 คือห้อยแขน 1 คือตามกล้อง
    float by_hand = 0;  // 0 คือตามแขน 1 คือตามมือ
    float elbow = 0;    // เชื่อศอกที่เห็นแค่ไหน
  };

  std::array<Arm, 2> arms_;
  std::optional<Eigen::Vector3f> neck_;  // จุดหลังคางของผู้ใช้ในแกนกล้อง
  double posed_ = -1e9;
};

// ท่าแขนที่พามือไปตำแหน่งและทิศที่วัดได้ measured เรียงแบบ measure_hand()
// elbow คือทิศจากไหล่ไปศอก ยาวเท่าความมั่นใจ 0-1 ศูนย์คือไม่รู้ ให้ศอกตกลงตามธรรมชาติ
ArmPose reach(Side side, const Eigen::ArrayXf& measured, const Eigen::Vector3f& elbow = Eigen::Vector3f::Zero());

// ข้อมือเทียบกับหัวของตัวละคร 3, แกนมือ 6, ทิศกระดูกนิ้วในแกนมือ 45
Eigen::ArrayXf measure_hand(const HandObservation& hand, Side side, const Eigen::Vector3f& neck, cv::Size image);

// เรียงแบบเดียวกับ measure_hand() ต่อท้ายด้วยทิศจากไหล่ไปศอก 3 นิ้วอยู่ท่าพัก
Eigen::ArrayXf measure_arm(const ArmObservation& arm, Side side);

}  // namespace cloneface
