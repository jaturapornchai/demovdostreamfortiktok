#include "live_presenter/onnx_model.h"

#include <cstdint>
#include <fstream>
#include <map>
#include <optional>
#include <set>
#include <stdexcept>
#include <string_view>
#include <vector>

namespace cloneface {
namespace {

// เลขช่องใน onnx.proto
constexpr std::uint32_t kModelGraph = 7, kGraphNode = 1, kGraphValueInfo = 13;
constexpr std::uint32_t kNodeInput = 1, kNodeOutput = 2, kNodeType = 4, kNodeAttribute = 5, kAttributeInt = 3;
constexpr std::uint32_t kValueName = 1, kValueType = 2, kTypeTensor = 1, kTensorElement = 1;
constexpr std::uint64_t kFloat = 1, kFloat16 = 10;

// หนึ่งช่องของ protobuf
struct Field {
  std::uint32_t number = 0;
  std::string_view whole;    // รวมหัว
  std::string_view content;  // ของช่องที่บอกความยาว
  std::uint64_t value = 0;   // ของช่องตัวเลข
};

std::uint64_t read_varint(std::string_view& data) {
  std::uint64_t value = 0;
  for (int shift = 0; shift < 64 && !data.empty(); shift += 7) {
    const auto byte = static_cast<std::uint8_t>(data.front());
    data.remove_prefix(1);
    value |= static_cast<std::uint64_t>(byte & 0x7f) << shift;
    if (byte < 0x80) return value;
  }
  throw std::runtime_error("ไฟล์ ONNX เสีย");
}

std::vector<Field> parse(std::string_view data) {
  std::vector<Field> fields;
  while (!data.empty()) {
    const std::string_view start = data;
    const std::uint64_t tag = read_varint(data);
    Field field{static_cast<std::uint32_t>(tag >> 3)};
    std::uint64_t length = 0;
    switch (tag & 7) {
      case 0: field.value = read_varint(data); break;
      case 1: length = 8; break;
      case 2: length = read_varint(data); break;
      case 5: length = 4; break;
      default: throw std::runtime_error("ไฟล์ ONNX เสีย");
    }
    if (length > data.size()) throw std::runtime_error("ไฟล์ ONNX เสีย");
    field.content = data.substr(0, length);
    data.remove_prefix(length);
    field.whole = start.substr(0, start.size() - data.size());
    fields.push_back(field);
  }
  return fields;
}

const Field* find(const std::vector<Field>& fields, std::uint32_t number) {
  for (const Field& field : fields) {
    if (field.number == number) return &field;
  }
  return nullptr;
}

void append(std::string& out, std::uint32_t number, std::string_view content) {
  const auto varint = [&out](std::uint64_t value) {
    for (; value >= 0x80; value >>= 7) out.push_back(static_cast<char>(value | 0x80));
    out.push_back(static_cast<char>(value));
  };
  varint(number << 3 | 2);
  varint(content.size());
  out += content;
}

struct Cast {
  std::string_view from, to;
  std::uint64_t type = 0;
};

std::optional<Cast> as_cast(const std::vector<Field>& node) {
  const Field* type = find(node, kNodeType);
  if (type == nullptr || type->content != "Cast") return std::nullopt;
  const Field *input = find(node, kNodeInput), *output = find(node, kNodeOutput), *attribute = find(node, kNodeAttribute);
  if (input == nullptr || output == nullptr || attribute == nullptr) return std::nullopt;
  const std::vector<Field> target = parse(attribute->content);
  const Field* value = find(target, kAttributeInt);
  if (value == nullptr) return std::nullopt;
  return Cast{input->content, output->content, value->value};
}

// ชื่อค่ากลางที่ไฟล์ระบุว่าเป็นทศนิยม 32 บิต
std::set<std::string_view> float_values(const std::vector<Field>& graph) {
  std::set<std::string_view> names;
  for (const Field& field : graph) {
    if (field.number != kGraphValueInfo) continue;
    const std::vector<Field> value = parse(field.content);
    const Field *name = find(value, kValueName), *type = find(value, kValueType);
    if (name == nullptr || type == nullptr) continue;
    const std::vector<Field> kind = parse(type->content);
    const Field* tensor = find(kind, kTypeTensor);
    if (tensor == nullptr) continue;
    const std::vector<Field> shape = parse(tensor->content);
    const Field* element = find(shape, kTensorElement);
    if (element != nullptr && element->value == kFloat) names.insert(name->content);
  }
  return names;
}

std::string without_double_casts(std::string_view graph_data) {
  const std::vector<Field> graph = parse(graph_data);
  const std::set<std::string_view> floats = float_values(graph);
  std::vector<std::vector<Field>> nodes;
  std::map<std::string_view, std::string_view> halved;    // ค่า 16 บิต -> ค่า 32 บิตต้นทาง
  std::map<std::string_view, std::string_view> restored;  // ค่าที่แปลงกลับ -> ค่า 32 บิตต้นทาง
  for (const Field& field : graph) {
    if (field.number != kGraphNode) continue;
    nodes.push_back(parse(field.content));
    // โหนดเรียงตามลำดับงาน ตัวแปลงขาไปจึงมาก่อนขากลับเสมอ
    const std::optional<Cast> cast = as_cast(nodes.back());
    if (!cast) continue;
    if (cast->type == kFloat16 && floats.contains(cast->from)) halved[cast->to] = cast->from;
    if (const auto source = halved.find(cast->from); cast->type == kFloat && source != halved.end()) restored[cast->to] = source->second;
  }
  if (restored.empty()) return std::string(graph_data);

  std::set<std::string_view> used;  // ค่า 16 บิตที่ยังมีคนใช้หลังตัดขากลับ
  for (const std::vector<Field>& node : nodes) {
    if (restored.contains(find(node, kNodeOutput)->content)) continue;
    for (const Field& field : node) {
      if (field.number == kNodeInput) used.insert(field.content);
    }
  }
  std::string result;
  result.reserve(graph_data.size());
  std::size_t next = 0;
  for (const Field& field : graph) {
    if (field.number != kGraphNode) {
      result += field.whole;
      continue;
    }
    const std::vector<Field>& node = nodes[next++];
    const std::string_view output = find(node, kNodeOutput)->content;
    if (restored.contains(output) || (halved.contains(output) && !used.contains(output))) continue;
    std::string rewritten;
    for (const Field& part : node) {
      const auto source = part.number == kNodeInput ? restored.find(part.content) : restored.end();
      if (source == restored.end()) {
        rewritten += part.whole;
      } else {
        append(rewritten, kNodeInput, source->second);
      }
    }
    append(result, kGraphNode, rewritten);
  }
  return result;
}

}  // namespace

std::string load_onnx(const std::filesystem::path& path) {
  std::ifstream file(path, std::ios::binary);
  if (!file) throw std::runtime_error("ไม่พบโมเดล " + path.filename().string() + " ให้รัน .\\build.ps1 ก่อน");
  std::string data(std::filesystem::file_size(path), '\0');
  if (!file.read(data.data(), static_cast<std::streamsize>(data.size()))) throw std::runtime_error("อ่านโมเดลไม่ได้: " + path.filename().string());
  std::string result;
  result.reserve(data.size());
  for (const Field& field : parse(data)) {
    if (field.number == kModelGraph) {
      append(result, kModelGraph, without_double_casts(field.content));
    } else {
      result += field.whole;
    }
  }
  return result;
}

}  // namespace cloneface
