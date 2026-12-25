#pragma once

#include <array>
#include <filesystem>
#include <random>
#include <span>
#include <vector>

#include "live_presenter/portrait.h"

namespace cloneface {

inline constexpr int kSpeechRate = 25;  // ท่าต่อวินาที

// ความดังของแต่ละท่า 0 คือเงียบ 1 คือมีเสียง ขอบนุ่ม ปากจึงปิดสนิทเมื่อไม่ได้พูด ear เป็น 16 kHz
std::vector<float> speaking_strength(std::span<const float> ear);

// ฟังเสียงพูดแล้วคิดท่าหัวและปาก ด้วยวิธีของ Ditto (Li et al. 2024)
class SpeechMotion {
 public:
  // models มี hubert_stream.onnx และ lmdm.onnx
  explicit SpeechMotion(const std::filesystem::path& models);

  // ท่าละ 1/kSpeechRate วินาที หัวต่อเนื่องจากประโยคก่อน ear เป็น 16 kHz
  std::vector<Motion> act(std::span<const float> ear);
  // หน้านิ่งของคนต้นแบบ
  const Motion& neutral() const { return neutral_; }

 private:
  static constexpr int kWindow = 80, kOverlap = 10, kPose = 265, kHead = 202, kSteps = 10;
  using Features = std::vector<std::vector<float>>;

  Features listen(std::span<const float> ear);
  std::vector<float> imagine(const std::vector<float>& start, const std::vector<float>& condition);
  std::vector<float> poses_for(const Features& features);
  std::vector<float> noise();

  Ort::Env env_;
  Ort::Session hearing_, dreaming_;
  std::mt19937 random_{7};
  std::array<std::vector<float>, kSteps> step_noise_;
  std::array<double, 1000> kept_;  // ส่วนของสัญญาณจริงที่เหลือในแต่ละขั้นของการเติมสัญญาณรบกวน
  std::vector<float> head_;        // ท่าหัวท้ายประโยคก่อน
  Features silence_;
  Motion neutral_;
};

}  // namespace cloneface
