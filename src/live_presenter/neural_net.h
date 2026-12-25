#pragma once

#include <onnxruntime_cxx_api.h>

#include <filesystem>
#include <initializer_list>
#include <span>
#include <string>
#include <vector>

namespace cloneface {

// ใช้การ์ดจอผ่าน DirectML
Ort::SessionOptions direct_ml_options();

// ตัวรันโมเดล ONNX: TensorRT บนการ์ด RTX ถ้าใช้ไม่ได้จึงเป็น DirectML ซึ่งรันบนการ์ดจออื่นได้แต่ช้ากว่า
class NeuralRuntime {
 public:
  // cache คือโฟลเดอร์เก็บผลคอมไพล์ของ TensorRT ครั้งแรกใช้เวลา ครั้งต่อไปเปิดได้เร็ว
  explicit NeuralRuntime(std::filesystem::path cache);

  // โมเดลเล็กมากรันบน CPU เร็วกว่าส่งไปการ์ดจอ
  Ort::Session open(const std::filesystem::path& model, bool on_gpu);
  bool uses_tensorrt() const { return !devices_.empty(); }

 private:
  Ort::SessionOptions tensorrt_options();

  Ort::Env env_;
  std::filesystem::path cache_;
  std::vector<Ort::ConstEpDevice> devices_;  // การ์ด RTX ว่างคือใช้ DirectML
};

// โมเดลหนึ่งตัวที่ข้อมูลเข้าออกเป็น float ขนาดตายตัว
class NeuralNet {
 public:
  struct Input {
    const char* name;
    std::span<const float> values;
  };

  NeuralNet(NeuralRuntime& runtime, const std::filesystem::path& model, bool on_gpu = true);

  // ผลเรียงตาม outputs
  std::vector<std::vector<float>> run(std::initializer_list<Input> inputs, std::initializer_list<const char*> outputs);

 private:
  std::vector<std::int64_t> shape_of(const std::string& input);

  Ort::Session session_;
};

}  // namespace cloneface
