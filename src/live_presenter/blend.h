#pragma once

#include <opencv2/core.hpp>
#include <vector>

namespace cloneface {

// จุดเดียวกันของ from ไปอยู่ตรงไหนใน to เป็นจุดภาพ ทั้งคู่เป็นภาพสีเทา ได้ CV_32FC2
cv::Mat movement(const cv::Mat& from, const cv::Mat& to);
// ภาพสีเทาครึ่งขนาด พอสำหรับหาการเคลื่อนไหว
cv::Mat small_gray(const cv::Mat& picture);
// ภาพระหว่างสองท่าที่คล้ายกัน มือกับหัวเลื่อนจากที่หนึ่งไปอีกที่ share 0 คือ from
cv::Mat between(const cv::Mat& from, const cv::Mat& to, double share);

// ผสมแต่ละคู่แล้วเห็นเงาซ้อนแค่ไหน (ระดับสีของบริเวณที่แย่สุด) ราว 29 ลงไปมองไม่ออก ได้ CV_32F แถวและหลักตามลำดับภาพ
// คู่ที่ท่าต่างกันมากไม่ได้ลองผสม ได้ค่าเกิน kNotTried ซึ่งยังเรียงตามความต่าง
constexpr float kNotTried = 200;
cv::Mat clashes(const std::vector<cv::Mat>& pictures);
// ย่อภาพให้เล็กเท่าที่ clashes ใช้ เก็บได้ทั้งวิดีโอ
cv::Mat thumbnail(const cv::Mat& picture);

}  // namespace cloneface
