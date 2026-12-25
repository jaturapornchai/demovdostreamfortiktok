#include "live_face/gpu_model.h"

#include <algorithm>
#include <array>
#include <bit>
#include <cmath>

namespace cloneface {
namespace {

// position, normal, uv, tint, weights, limb, flex ตรงกับ location ใน stage.cpp
constexpr std::array<int, 7> kSizes = {3, 3, 2, 3, 4, 4, 2};
constexpr int kStride = 21;

template <typename T>
GLuint make_buffer(const std::vector<T>& data) {
  GLuint buffer = 0;
  glCreateBuffers(1, &buffer);
  glNamedBufferStorage(buffer, static_cast<GLsizeiptr>(data.size() * sizeof(T)), nullptr, GL_DYNAMIC_STORAGE_BIT);
  // ชุดหนึ่งหลายร้อย MB ส่งเป็นชิ้นย่อยให้การ์ดจอแทรกวาดภาพระหว่างชิ้นได้
  constexpr std::size_t kPiece = (std::size_t{4} << 20) / sizeof(T);
  for (std::size_t at = 0; at < data.size(); at += kPiece) {
    const std::size_t count = std::min(kPiece, data.size() - at);
    glNamedBufferSubData(buffer, static_cast<GLintptr>(at * sizeof(T)), static_cast<GLsizeiptr>(count * sizeof(T)), data.data() + at);
    glFinish();
  }
  return buffer;
}

// ยุบจุดที่อยู่ในช่องเดียวกันและหันทางเดียวกันให้เหลือจุดเดียว ว่างเมื่อชิ้นนี้ไม่ละเอียดพอจะคุ้ม
// (vertex clustering ของ Rossignac & Borrel 1993)
std::vector<std::uint32_t> coarse_triangles(const ModelPart& part) {
  constexpr std::size_t kWorthwhile = 3 * 150000;
  constexpr float kCell = 0.0016f;
  if (part.bundle > 0 || part.triangles.size() < kWorthwhile || !part.offsets.empty() || part.texture.total() > 1) return {};
  const auto count = static_cast<std::size_t>(part.positions.rows());
  struct Slot {
    std::uint64_t key = ~std::uint64_t{0};
    std::uint32_t vertex = 0;
    float distance = 0;
  };
  std::vector<Slot> slots(std::bit_ceil(count + count / 2));
  std::vector<std::uint32_t> at(count);
  for (std::size_t v = 0; v < count; ++v) {
    const auto row = static_cast<Eigen::Index>(v);
    std::uint64_t key = 0;
    float distance = 0;
    for (int k = 0; k < 3; ++k) {
      const float cell = part.positions(row, k) / kCell + 0x80000, whole = std::floor(cell);
      key = key << 21 | static_cast<std::uint64_t>(whole) << 1 | (part.normals(row, k) < 0 ? 1u : 0u);
      distance += (cell - whole - 0.5f) * (cell - whole - 0.5f);
    }
    std::size_t slot = (key * 0x9E3779B97F4A7C15ull) >> 20 & (slots.size() - 1);
    while (slots[slot].key != ~std::uint64_t{0} && slots[slot].key != key) slot = (slot + 1) & (slots.size() - 1);
    if (slots[slot].key != key || distance < slots[slot].distance) slots[slot] = {key, static_cast<std::uint32_t>(v), distance};
    at[v] = static_cast<std::uint32_t>(slot);
  }
  std::vector<std::uint32_t> result;
  for (std::size_t t = 0; t < part.triangles.size(); t += 3) {
    std::array<std::uint32_t, 3> corner;
    for (std::size_t k = 0; k < 3; ++k) corner[k] = slots[at[part.triangles[t + k]]].vertex;
    if (corner[0] == corner[1] || corner[1] == corner[2] || corner[2] == corner[0]) continue;
    const auto p = [&](std::size_t k) { return Eigen::Vector3f(part.positions.row(corner[k]).transpose()); };
    const auto n = [&](std::size_t k) { return Eigen::Vector3f(part.normals.row(corner[k]).transpose()); };
    if ((p(1) - p(0)).cross(p(2) - p(0)).dot(n(0) + n(1) + n(2)) < 0) std::swap(corner[1], corner[2]);
    result.insert(result.end(), corner.begin(), corner.end());
  }
  return result;
}

std::vector<float> vertex_data(const ModelPart& part) {
  std::vector<float> data;
  data.reserve(static_cast<std::size_t>(part.positions.rows()) * kStride);
  for (Eigen::Index v = 0; v < part.positions.rows(); ++v) {
    const auto at = static_cast<std::size_t>(v);
    for (int k = 0; k < 3; ++k) data.push_back(part.positions(v, k));
    for (int k = 0; k < 3; ++k) data.push_back(part.normals(v, k));
    for (int k = 0; k < 2; ++k) data.push_back(part.uvs[at][k]);
    for (int k = 0; k < 3; ++k) data.push_back(part.tints(v, k));
    for (int k = 0; k < kJointCount; ++k) data.push_back(part.weights(v, k));
    for (int k = 0; k < 4; ++k) data.push_back(part.limbs.rows() == 0 ? 0.0f : part.limbs(v, k));
    for (int k = 0; k < 2; ++k) data.push_back(part.flex.empty() ? 0.0f : part.flex[at][k]);
  }
  return data;
}

std::vector<float> offset_data(const ModelPart& part) {
  std::vector<float> data;
  data.reserve(part.offsets.size() * static_cast<std::size_t>(part.positions.rows()) * 6);
  for (std::size_t c = 0; c < part.offsets.size(); ++c) {
    for (Eigen::Index v = 0; v < part.positions.rows(); ++v) {
      for (int k = 0; k < 3; ++k) data.push_back(part.offsets[c](v, k));
      for (int k = 0; k < 3; ++k) data.push_back(part.normal_offsets[c](v, k));
    }
  }
  return data;
}

// ความสูงของผิวบนสุดในแท่งตั้งรอบ (x, z) นับเฉพาะผิวที่หงายขึ้นอย่างน้อย upward ไม่นับเส้นผมไม่กี่เส้นที่ชี้โด่
float top_at(const std::vector<ModelPart>& parts, float x, float z, float radius, float upward) {
  std::vector<float> heights;
  for (const ModelPart& part : parts) {
    for (Eigen::Index v = 0; v < part.positions.rows(); ++v) {
      if (part.normals(v, 1) >= upward && std::hypot(part.positions(v, 0) - x, part.positions(v, 2) - z) < radius) heights.push_back(part.positions(v, 1));
    }
  }
  if (heights.empty()) return -10;
  const auto high = heights.begin() + static_cast<std::ptrdiff_t>(heights.size() * 97 / 100);
  std::nth_element(heights.begin(), high, heights.end());
  return *high;
}

}  // namespace

GpuModel::Piece::Piece(const ModelPart& part)
    : vertices(make_buffer(vertex_data(part))),
      triangles(make_buffer(part.triangles)),
      index_count(static_cast<GLsizei>(part.triangles.size())),
      bundle(part.bundle),
      texture(part.texture.empty() ? cv::Mat(1, 1, CV_8UC3, cv::Scalar::all(255)) : part.texture),
      surface(part.surface),
      tone(part.tone) {
  glTextureParameteri(texture.id(), GL_TEXTURE_WRAP_S, GL_REPEAT);
  glTextureParameterf(texture.id(), GL_TEXTURE_MAX_ANISOTROPY, 8);
  if (!part.relief.empty()) {
    relief = std::make_unique<GpuTexture>(GL_RG16, part.relief.size(), 1 + cvFloor(std::log2(std::max(part.relief.cols, part.relief.rows))));
    glTextureSubImage2D(relief->id(), 0, 0, 0, part.relief.cols, part.relief.rows, GL_RG, GL_UNSIGNED_SHORT, part.relief.data);
    glGenerateTextureMipmap(relief->id());
    glTextureParameteri(relief->id(), GL_TEXTURE_MIN_FILTER, GL_LINEAR_MIPMAP_LINEAR);
    glTextureParameterf(relief->id(), GL_TEXTURE_MAX_ANISOTROPY, 8);
  }
  if (const std::vector<std::uint32_t> simple = coarse_triangles(part); !simple.empty()) {
    coarse = make_buffer(simple);
    coarse_count = static_cast<GLsizei>(simple.size());
  }
  if (part.offsets.empty()) return;
  offsets = make_buffer(offset_data(part));
  moving_vertices = static_cast<int>(part.positions.rows());
}

GpuModel::Piece::~Piece() {
  const GLuint buffers[] = {vertices, triangles, offsets, coarse};
  glDeleteBuffers(4, buffers);
}

GpuModel::GpuModel(const std::vector<ModelPart>& parts) : crown_(top_at(parts, 0, 0, 0.03f, -1)), shoulder_(top_at(parts, kShoulderPerch, 0.012f, 0.012f, 0.6f)) {
  for (const ModelPart& part : parts) pieces_.push_back(std::make_unique<Piece>(part));
}

GLuint GpuModel::make_array() {
  GLuint array = 0, offset = 0;
  glCreateVertexArrays(1, &array);
  for (GLuint i = 0; i < kSizes.size(); ++i) {
    glEnableVertexArrayAttrib(array, i);
    glVertexArrayAttribFormat(array, i, kSizes[i], GL_FLOAT, GL_FALSE, offset * static_cast<GLuint>(sizeof(float)));
    glVertexArrayAttribBinding(array, i, 0);
    offset += static_cast<GLuint>(kSizes[i]);
  }
  return array;
}

void GpuModel::use(const Piece& piece, GLuint array, bool coarse) {
  glVertexArrayVertexBuffer(array, 0, piece.vertices, 0, kStride * static_cast<GLsizei>(sizeof(float)));
  glVertexArrayElementBuffer(array, coarse ? piece.coarse : piece.triangles);
  glBindVertexArray(array);
}

}  // namespace cloneface
