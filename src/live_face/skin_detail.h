#pragma once

#include <cstdint>
#include <opencv2/core.hpp>
#include <vector>

#include "core/gnm_model.h"

namespace cloneface {

// ลายผิวหนังละเอียดที่วางซ้ำได้โดยไม่เห็นรอยต่อ ละเอียดกว่าภาพผิวหน้าหลายเท่า ค่าต้องตรงกับใน stage.cpp
inline constexpr float kGrainTile = 0.025f;     // หนึ่งแผ่นกว้างกี่เมตร
inline constexpr float kGrainRange = 0.00006f;  // ค่าเต็มของความสูง (เมตร)

// CV_16UC2: ความสูง และความชันกำลังสอง ค่าเฉลี่ยของช่องหลังบอกว่าผิวหยาบแค่ไหนเมื่อมองไกลจนไม่เห็นลาย
cv::Mat skin_grain();

// ลักษณะของผิวต่อจุด: แสงรอบตัวที่ส่องถึง 0-1, ความโค้ง (1 = รัศมี 1 ซม.), ความบาง 0-1 ที่แสงส่องทะลุได้
// triangles คือทุกอย่างที่บังแสง may_be_thin คือจุดที่ให้หาความบาง
Points skin_traits(const Points& positions, const Points& normals, const std::vector<std::int32_t>& triangles,
                   const std::vector<bool>& may_be_thin);

}  // namespace cloneface
