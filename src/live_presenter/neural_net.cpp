#include "live_presenter/neural_net.h"

#include <algorithm>
#include <functional>
#include <numeric>
#include <stdexcept>
#include <unordered_map>
#include <utility>

#include "core/paths.h"
#include "live_presenter/onnx_model.h"

namespace cloneface {
namespace {

constexpr char kTensorRt[] = "NvTensorRTRTXExecutionProvider";
constexpr wchar_t kTensorRtLibrary[] = L"onnxruntime_providers_nv_tensorrt_rtx.dll";

}  // namespace

Ort::SessionOptions direct_ml_options() {
  Ort::SessionOptions options;
  options.DisableMemPattern();  // DirectML กำหนดไว้
  options.AppendExecutionProvider("DML", {{"device_id", "0"}});
  return options;
}

NeuralRuntime::NeuralRuntime(std::filesystem::path cache) : env_(ORT_LOGGING_LEVEL_ERROR, "cloneface"), cache_(std::move(cache)) {
  try {
    env_.RegisterExecutionProviderLibrary(kTensorRt, (program_folder() / kTensorRtLibrary).wstring());
    for (const Ort::ConstEpDevice& device : env_.GetEpDevices()) {
      if (std::string_view(device.EpName()) == kTensorRt && devices_.empty()) devices_.push_back(device);
    }
    if (!devices_.empty()) std::filesystem::create_directories(cache_);
  } catch (const Ort::Exception&) {  // ไม่มีการ์ด RTX หรือไดรเวอร์เก่า
    devices_.clear();
  }
}

Ort::SessionOptions NeuralRuntime::tensorrt_options() {
  Ort::SessionOptions options;
  const std::unordered_map<std::string, std::string> settings = {{"nv_runtime_cache_path", cache_.string()}};
  options.AppendExecutionProvider_V2(env_, devices_, settings);
  return options;
}

Ort::Session NeuralRuntime::open(const std::filesystem::path& model, bool on_gpu) {
  const std::string bytes = load_onnx(model);
  if (!on_gpu) return Ort::Session(env_, bytes.data(), bytes.size(), Ort::SessionOptions());
  if (uses_tensorrt()) {
    try {
      return Ort::Session(env_, bytes.data(), bytes.size(), tensorrt_options());
    } catch (const Ort::Exception&) {  // การ์ดรับโมเดลนี้ไม่ได้ โมเดลที่เหลือใช้ DirectML ด้วยกัน
      devices_.clear();
    }
  }
  return Ort::Session(env_, bytes.data(), bytes.size(), direct_ml_options());
}

NeuralNet::NeuralNet(NeuralRuntime& runtime, const std::filesystem::path& model, bool on_gpu) : session_(runtime.open(model, on_gpu)) {}

std::vector<std::int64_t> NeuralNet::shape_of(const std::string& input) {
  const Ort::AllocatorWithDefaultOptions allocator;
  for (std::size_t i = 0; i < session_.GetInputCount(); ++i) {
    if (input != session_.GetInputNameAllocated(i, allocator).get()) continue;
    std::vector<std::int64_t> shape = session_.GetInputTypeInfo(i).GetTensorTypeAndShapeInfo().GetShape();
    for (std::int64_t& side : shape) side = std::max<std::int64_t>(side, 1);  // จำนวนภาพต่อครั้งเขียนเป็น -1
    return shape;
  }
  throw std::runtime_error("โมเดลไม่มีช่อง " + input);
}

std::vector<std::vector<float>> NeuralNet::run(std::initializer_list<Input> inputs, std::initializer_list<const char*> outputs) {
  const Ort::MemoryInfo memory = Ort::MemoryInfo::CreateCpu(OrtArenaAllocator, OrtMemTypeDefault);
  std::vector<const char*> names;
  std::vector<Ort::Value> values;
  for (const Input& input : inputs) {
    const std::vector<std::int64_t> shape = shape_of(input.name);
    const std::int64_t count = std::accumulate(shape.begin(), shape.end(), std::int64_t{1}, std::multiplies<>());
    if (count != static_cast<std::int64_t>(input.values.size())) throw std::runtime_error(std::string("ขนาดข้อมูลไม่ตรงกับช่อง ") + input.name);
    names.push_back(input.name);
    // ORT รับ pointer แบบแก้ได้ แต่ไม่แก้ข้อมูลเข้า
    values.push_back(Ort::Value::CreateTensor<float>(memory, const_cast<float*>(input.values.data()), input.values.size(), shape.data(), shape.size()));
  }
  std::vector<Ort::Value> results = session_.Run(Ort::RunOptions{nullptr}, names.data(), values.data(), values.size(), outputs.begin(), outputs.size());
  std::vector<std::vector<float>> copies;
  for (Ort::Value& result : results) {
    const float* data = result.GetTensorData<float>();
    copies.emplace_back(data, data + result.GetTensorTypeAndShapeInfo().GetElementCount());
  }
  return copies;
}

}  // namespace cloneface
