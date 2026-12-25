#include "live_presenter/speech_motion.h"

#include <algorithm>
#include <cmath>
#include <numbers>
#include <numeric>

#include "live_presenter/speech_face.h"

namespace cloneface {
namespace {

constexpr int kFeature = 1024, kEmotions = 8, kCondition = 1103;
constexpr int kSamples = 640;  // เสียง 16 kHz ต่อหนึ่งท่า
constexpr int kEarful = 6480, kLookBack = 7 * kSamples, kAtOnce = 5;  // ฟังครั้งละ 0.4 วินาที ได้ 5 ท่า
constexpr int kTail = 14, kTailSkip = 4;  // ผลที่ใช้อยู่ก่อน 4 ช่องท้าย เพราะช่องท้ายยังไม่ได้ยินเสียงข้างหน้า
constexpr int kEnding = 10;  // ท่าหลังเสียงจบ ให้ปากปิดลงเอง
constexpr int kAngleBins = 66;
// สีหน้าของคนต้นแบบซึ่งพูดเสียงดังกว่าคนคุยกัน ใช้แค่ไหน ปากห่อและเหยียดเกือบเต็มที่ เสียง อึ โอ ออ จึงเห็นปากห่อ แต่อ้าแคบลง
constexpr float kLipsWide = 0.9f, kLipsOpen = 0.5f, kUpperFace = 0.6f;
constexpr float kRelaxed = 0.5f;
constexpr int kLips[] = {6, 12, 14, 17, 19, 20}, kUpper[] = {1, 2, 11, 13, 15, 16, 18};
constexpr int kHeadReach = 3;  // ท่าข้างละเท่านี้ที่เฉลี่ยให้หัวขยับนุ่ม

Ort::Session open(const Ort::Env& env, const std::filesystem::path& model) { return Ort::Session(env, model.c_str(), direct_ml_options()); }

float degrees(const float* bins) {
  const float top = *std::max_element(bins, bins + kAngleBins);
  float sum = 0, total = 0;
  for (int i = 0; i < kAngleBins; ++i) {
    const float weight = std::exp(bins[i] - top);
    sum += weight * static_cast<float>(i);
    total += weight;
  }
  return sum / total * 3 - 97.5f;
}

Motion to_motion(const float* pose) {
  Motion motion;
  motion.scale = pose[0] + 1;
  motion.angles = {degrees(pose + 1), degrees(pose + 1 + kAngleBins), degrees(pose + 1 + 2 * kAngleBins)};
  motion.shift = {pose[199], pose[200], pose[201]};
  motion.expression = Eigen::Map<const KeyPoints>(pose + 202);
  return motion;
}

// ส่วนของเงื่อนไขที่เหมือนกันทุกท่า: อารมณ์ปกติ แล้วรูปหน้าของคนต้นแบบ
std::vector<float> fixed_condition() {
  constexpr std::size_t kCalm = 4;  // อารมณ์ยิ้มทำให้ปากฉีกค้างจนห่อไม่ได้ รอยยิ้มอยู่ในภาพนิ่งและ Talker แล้ว
  const float high = std::exp(8.0f), total = high + (kEmotions - 1);
  std::vector<float> result(kEmotions, 1 / total);
  result[kCalm] = high / total;
  result.insert(result.end(), kFaceHints.begin(), kFaceHints.end());
  return result;
}

Ort::Value tensor(std::vector<float>& values, std::initializer_list<std::int64_t> shape) {
  static const Ort::MemoryInfo memory = Ort::MemoryInfo::CreateCpu(OrtArenaAllocator, OrtMemTypeDefault);
  return Ort::Value::CreateTensor<float>(memory, values.data(), values.size(), shape.begin(), shape.size());
}

// ท่าหัวสั่นน้อยๆ เพราะโมเดลคิดทีละท่า เฉลี่ยกับท่าข้างเคียง ใกล้มีน้ำหนักมากกว่า
void smooth_head(std::vector<float>& poses, int width, int head) {
  const std::vector<float> source = poses;
  const int count = static_cast<int>(poses.size()) / width;
  for (int i = 0; i < count; ++i) {
    for (int k = 0; k < head; ++k) {
      float sum = 0, total = 0;
      for (int j = std::max(i - kHeadReach, 0); j <= std::min(i + kHeadReach, count - 1); ++j) {
        const float weight = static_cast<float>(kHeadReach + 1 - std::abs(i - j));
        sum += weight * source[static_cast<std::size_t>(j * width + k)];
        total += weight;
      }
      poses[static_cast<std::size_t>(i * width + k)] = sum / total;
    }
  }
}

// ไหล่ในภาพนิ่งไม่ขยับตาม หัวจึงหันและเอียงอยู่กับที่ ก้มเงยน้อยที่สุดเพราะเห็นเป็นคอยืดหด
// nod คือก้มเงยเฉลี่ยของประโยค คนต้นแบบก้มหรือเงยค้างไว้คนละมุมในแต่ละประโยค จึงเอาเฉพาะที่ผงกรอบมุมนั้น
void stay_seated(Motion& motion, const Motion& neutral, float nod) {
  const Eigen::Array3f kTurn(0.6f, 1, 4);  // องศา ก้มเงย หันข้าง เอียง หันข้างมากกว่านี้เห็นเป็นหัวใหญ่ๆ เล็กๆ
  const Eigen::Array3f middle(nod, neutral.angles[1], neutral.angles[2]);
  motion.scale = neutral.scale;
  motion.shift = neutral.shift;
  for (int i = 0; i < 3; ++i) motion.angles[i] = neutral.angles[i] + kTurn[i] * std::tanh((motion.angles[i] - middle[i]) / kTurn[i]);
}

// strength จาก speaking_strength จุดอื่นนอกจากปากกับตาคิ้วอยู่รอบหัวและคอ ขยับแล้วหัวใหญ่ๆ เล็กๆ และคอยืดหด
void speak_softly(Motion& motion, const Motion& neutral, float strength) {
  const KeyPoints whole = motion.expression - neutral.expression;
  KeyPoints change = KeyPoints::Zero();
  for (const int i : kUpper) change.row(i) = kUpperFace * whole.row(i);
  for (const int i : kLips) change.row(i) = whole.row(i).array() * Eigen::Array3f(kLipsWide, kLipsOpen, kLipsWide).transpose();
  motion.expression = neutral.expression + strength * change;
  motion.relaxed = kRelaxed * strength;
}

}  // namespace

std::vector<float> speaking_strength(std::span<const float> ear) {
  constexpr float kHeard = 0.04f;  // ต่อความดังสูงสุด
  constexpr int kReach = 3;
  const int count = static_cast<int>((ear.size() + kSamples - 1) / kSamples);
  std::vector<float> loud(static_cast<std::size_t>(count));
  for (int i = 0; i < count; ++i) {
    const std::span<const float> part = ear.subspan(static_cast<std::size_t>(i) * kSamples, std::min<std::size_t>(kSamples, ear.size() - static_cast<std::size_t>(i) * kSamples));
    loud[static_cast<std::size_t>(i)] = std::sqrt(std::inner_product(part.begin(), part.end(), part.begin(), 0.0f) / kSamples);
  }
  const float limit = loud.empty() ? 0 : kHeard * *std::max_element(loud.begin(), loud.end());
  const auto heard = [&](int i) {
    for (int j = std::max(i - kReach, 0); j <= std::min(i + kReach, count - 1); ++j) {
      if (loud[static_cast<std::size_t>(j)] > limit) return 1.0f;
    }
    return 0.0f;
  };
  std::vector<float> result(static_cast<std::size_t>(count));
  for (int i = 0; i < count; ++i) {
    float sum = 0, total = 0;
    for (int j = -kReach; j <= kReach; ++j) {
      const float weight = 1 + std::cos(std::numbers::pi_v<float> * static_cast<float>(j) / (kReach + 1));
      sum += weight * heard(std::clamp(i + j, 0, count - 1));
      total += weight;
    }
    result[static_cast<std::size_t>(i)] = sum / total;
  }
  return result;
}

SpeechMotion::SpeechMotion(const std::filesystem::path& models)
    : env_(ORT_LOGGING_LEVEL_ERROR, "cloneface"), hearing_(open(env_, models / "hubert_stream.onnx")), dreaming_(open(env_, models / "lmdm.onnx")) {
  // ตารางโคไซน์ (Nichol & Dhariwal 2021) แบบเดียวกับที่ใช้สอนโมเดล
  const auto level = [](int step) { return std::pow(std::cos((step / 1000.0 + 0.008) / 1.008 * std::numbers::pi / 2), 2); };
  double product = 1;
  for (int step = 0; step < 1000; ++step) {
    product *= 1 - std::clamp(1 - level(step + 1) / level(step), 0.0, 0.999);
    kept_[static_cast<std::size_t>(step)] = product;
  }
  for (std::vector<float>& values : step_noise_) values = noise();
  head_.assign(kStartPose.begin(), kStartPose.begin() + kHead);
  const std::vector<float> quiet(kOverlap * kSamples, 0);
  silence_ = listen(quiet);
  const std::vector<Motion> still = act(std::vector<float>(kSpeechRate * kSamples, 0));
  constexpr int kFirst = 3;  // ท่าแรกๆ ยังเป็นหน้านิ่งของคนต้นแบบ
  neutral_ = still[0];
  for (int i = 1; i < kFirst; ++i) {
    const Motion& next = still[static_cast<std::size_t>(i)];
    neutral_.scale += next.scale;
    neutral_.angles += next.angles;
    neutral_.shift += next.shift;
    neutral_.expression += next.expression;
  }
  neutral_.scale /= kFirst;
  neutral_.angles /= kFirst;
  neutral_.shift /= kFirst;
  neutral_.expression /= kFirst;
  head_.assign(kStartPose.begin(), kStartPose.begin() + kHead);
}

std::vector<float> SpeechMotion::noise() {
  std::normal_distribution<float> spread;
  std::vector<float> values(kWindow * kPose);
  std::generate(values.begin(), values.end(), [&] { return spread(random_); });
  return values;
}

SpeechMotion::Features SpeechMotion::listen(std::span<const float> ear) {
  const int count = static_cast<int>((ear.size() + kSamples - 1) / kSamples);
  std::vector<float> padded(kEarful - kLookBack, 0);
  padded.insert(padded.end(), ear.begin(), ear.end());
  padded.resize(padded.size() + kEarful, 0);
  Features features;
  for (int first = 0; first < count; first += kAtOnce) {
    const auto from = padded.begin() + first * kSamples;
    std::vector<float> part(from, from + kEarful);
    const char* const inputs[] = {"input_values"};
    const char* const outputs[] = {"encoding_out"};
    const Ort::Value input = tensor(part, {1, kEarful});
    const std::vector<Ort::Value> result = hearing_.Run(Ort::RunOptions{nullptr}, inputs, &input, 1, outputs, 1);
    const std::int64_t rows = result[0].GetTensorTypeAndShapeInfo().GetShape()[0];
    const float* data = result[0].GetTensorData<float>() + (rows - kTail) * kFeature;
    static_assert(kTail - kTailSkip == 2 * kAtOnce);  // โมเดลให้สองช่องต่อหนึ่งท่า
    for (int i = 0; i < kAtOnce; ++i) {
      std::vector<float> feature(kFeature);
      for (int k = 0; k < kFeature; ++k) feature[static_cast<std::size_t>(k)] = (data[2 * i * kFeature + k] + data[(2 * i + 1) * kFeature + k]) / 2;
      features.push_back(std::move(feature));
    }
  }
  features.resize(static_cast<std::size_t>(count));
  return features;
}

// เริ่มจากสัญญาณรบกวนล้วน แล้วให้โมเดลลบออกทีละขั้น (DDIM, eta = 1)
std::vector<float> SpeechMotion::imagine(const std::vector<float>& start, const std::vector<float>& condition) {
  std::vector<float> x = noise(), from = start, given = condition;
  for (int step = 0; step < kSteps; ++step) {
    std::int64_t time = 999 - 100 * step;
    constexpr std::int64_t kOne[] = {1};
    const Ort::MemoryInfo memory = Ort::MemoryInfo::CreateCpu(OrtArenaAllocator, OrtMemTypeDefault);
    const char* const names[] = {"x", "cond_frame", "cond", "time_cond"};
    const char* const outputs[] = {"pred_noise", "x_start"};
    Ort::Value inputs[] = {tensor(x, {1, kWindow, kPose}), tensor(from, {1, kPose}), tensor(given, {1, kWindow, kCondition}), Ort::Value::CreateTensor<std::int64_t>(memory, &time, 1, kOne, 1)};
    const std::vector<Ort::Value> result = dreaming_.Run(Ort::RunOptions{nullptr}, names, inputs, 4, outputs, 2);
    const float *wrong = result[0].GetTensorData<float>(), *clean = result[1].GetTensorData<float>();
    if (step == kSteps - 1) {
      x.assign(clean, clean + x.size());
      break;
    }
    const double now = kept_[static_cast<std::size_t>(time)], next = kept_[static_cast<std::size_t>(time - 100)];
    const double sigma = std::sqrt((1 - now / next) * (1 - next) / (1 - now));
    const float a = static_cast<float>(std::sqrt(next)), b = static_cast<float>(std::sqrt(1 - next - sigma * sigma)), c = static_cast<float>(sigma);
    const std::vector<float>& extra = step_noise_[static_cast<std::size_t>(step)];
    for (std::size_t i = 0; i < x.size(); ++i) x[i] = a * clean[i] + b * wrong[i] + c * extra[i];
  }
  return x;
}

// คิดทีละ 80 ท่า ซ้อนกัน 10 ท่าให้ต่อกันสนิท
std::vector<float> SpeechMotion::poses_for(const Features& features) {
  static const std::vector<float> fixed = fixed_condition();
  const int count = static_cast<int>(features.size());
  std::vector<float> start(kStartPose.begin(), kStartPose.end()), poses;
  std::copy(head_.begin(), head_.end(), start.begin());
  for (int first = 0; first == 0 || first + kOverlap < count; first += kWindow - kOverlap) {
    std::vector<float> condition;
    condition.reserve(kWindow * kCondition);
    for (int i = 0; i < kWindow; ++i) {
      const std::vector<float>& feature = features[static_cast<std::size_t>(std::min(first + i, count - 1))];
      condition.insert(condition.end(), feature.begin(), feature.end());
      condition.insert(condition.end(), fixed.begin(), fixed.end());
    }
    const std::vector<float> next = imagine(start, condition);
    const std::size_t shared = poses.empty() ? 0 : kOverlap * kPose, joint = poses.size() - shared;
    for (std::size_t i = 0; i < shared; ++i) {
      const float share = static_cast<float>(i / kPose) / kOverlap;
      poses[joint + i] += share * (next[i] - poses[joint + i]);
    }
    poses.insert(poses.end(), next.begin() + static_cast<std::ptrdiff_t>(shared), next.end());
    const auto last = poses.end() - (kOverlap + 1) * kPose;
    std::copy(last, last + kHead, start.begin());
  }
  poses.resize(static_cast<std::size_t>(count) * kPose);
  return poses;
}

std::vector<Motion> SpeechMotion::act(std::span<const float> ear) {
  std::vector<float> heard(ear.begin(), ear.end());
  heard.resize(heard.size() + kEnding * kSamples, 0);
  Features features = silence_;
  for (std::vector<float>& feature : listen(heard)) features.push_back(std::move(feature));
  std::vector<float> poses = poses_for(features);
  for (std::size_t i = 0; i < poses.size(); ++i) poses[i] = std::clamp(poses[i], kLowestPose[i % kPose], kHighestPose[i % kPose]);
  smooth_head(poses, kPose, kHead);
  head_.assign(poses.end() - kPose, poses.end() - kPose + kHead);

  const std::vector<float> strength = speaking_strength(heard);
  std::vector<Motion> result;
  float nod = 0;
  for (std::size_t i = 0; i < strength.size(); ++i) {
    result.push_back(to_motion(&poses[(i + kOverlap) * kPose]));
    nod += result.back().angles[0] / static_cast<float>(strength.size());
  }
  if (!neutral_.expression.any()) return result;  // กำลังหาหน้านิ่ง ซึ่งต้องการค่าดิบ
  for (std::size_t i = 0; i < result.size(); ++i) {
    speak_softly(result[i], neutral_, strength[i]);
    stay_seated(result[i], neutral_, nod);
  }
  return result;
}

}  // namespace cloneface
