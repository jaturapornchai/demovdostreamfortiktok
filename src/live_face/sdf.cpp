#include "live_face/sdf.h"

#include <algorithm>
#include <array>
#include <cstdint>
#include <limits>
#include <numeric>
#include <opencv2/core.hpp>

#include "live_face/noise.h"

namespace cloneface {
namespace {

// ความชันจากสี่จุดยอดของพีระมิดสามเหลี่ยม
Eigen::Vector3f gradient(const Sdf& surface, const Eigen::Vector3f& p, float step) {
  Eigen::Vector3f result = Eigen::Vector3f::Zero();
  for (const Eigen::Vector3f corner : {Eigen::Vector3f(1, -1, -1), Eigen::Vector3f(-1, -1, 1), Eigen::Vector3f(-1, 1, -1), Eigen::Vector3f(1, 1, 1)}) {
    result += surface(p + step * corner) * corner;
  }
  const float length = result.norm();
  return length > 1e-9f ? Eigen::Vector3f(result / length) : Eigen::Vector3f::UnitY();
}

constexpr int kBlock = 8, kCorners = kBlock + 1;

int corner_at(int x, int y, int z) { return x + kCorners * (y + kCorners * z); }
int cell_at(int x, int y, int z) { return x + kBlock * (y + kBlock * z); }

struct Block {
  Eigen::Vector3i at;
  std::array<float, kCorners * kCorners * kCorners> values;
  std::array<std::int16_t, kBlock * kBlock * kBlock> vertex;  // -1 คือผิวไม่ผ่านช่องนี้
  std::vector<Eigen::Vector3f> positions;                     // หน่วยเป็นช่อง
  std::vector<std::uint32_t> triangles;
  std::uint32_t first = 0;
};

// แบ่งบล็อกเป็นแปดส่วน ส่วนที่ไกลผิวใช้ค่ากลางแทนทั้งส่วน เพราะต้องการแค่ว่าอยู่ข้างในหรือข้างนอก
template <typename Field>
void sample(Block& block, const Field& field, float reach) {
  constexpr int kHalf = kBlock / 2;
  const Eigen::Vector3i origin = block.at * kBlock;
  std::array<bool, kCorners * kCorners * kCorners> exact{};
  for (int part = 0; part < 8; ++part) {
    const Eigen::Vector3i from = kHalf * Eigen::Vector3i(part & 1, (part >> 1) & 1, part >> 2);
    const float middle = field((origin + from).cast<float>() + Eigen::Vector3f::Constant(0.5f * kHalf));
    const bool near = std::abs(middle) <= reach;
    for (int z = from.z(); z <= from.z() + kHalf; ++z) {
      for (int y = from.y(); y <= from.y() + kHalf; ++y) {
        for (int x = from.x(); x <= from.x() + kHalf; ++x) {
          const auto at = static_cast<std::size_t>(corner_at(x, y, z));
          if (exact[at]) continue;
          block.values[at] = near ? field((origin + Eigen::Vector3i(x, y, z)).cast<float>()) : middle;
          exact[at] = near;
        }
      }
    }
  }
}

// หนึ่งจุดต่อหนึ่งช่องที่ผิวตัดผ่าน (surface nets)
void place_vertices(Block& block) {
  block.vertex.fill(-1);
  for (int z = 0; z < kBlock; ++z) {
    for (int y = 0; y < kBlock; ++y) {
      for (int x = 0; x < kBlock; ++x) {
        std::array<float, 8> corner;
        int inside = 0;
        for (int i = 0; i < 8; ++i) {
          corner[static_cast<std::size_t>(i)] = block.values[static_cast<std::size_t>(corner_at(x + (i & 1), y + ((i >> 1) & 1), z + (i >> 2)))];
          inside += corner[static_cast<std::size_t>(i)] < 0;
        }
        if (inside == 0 || inside == 8) continue;
        Eigen::Vector3f sum = Eigen::Vector3f::Zero();
        int crossings = 0;
        for (int from = 0; from < 8; ++from) {
          for (int axis = 0; axis < 3; ++axis) {
            const int to = from | (1 << axis);
            if (to == from) continue;
            const float va = corner[static_cast<std::size_t>(from)], vb = corner[static_cast<std::size_t>(to)];
            if ((va < 0) == (vb < 0)) continue;
            Eigen::Vector3f on_edge(static_cast<float>(from & 1), static_cast<float>((from >> 1) & 1), static_cast<float>(from >> 2));
            on_edge[axis] += va / (va - vb);
            sum += on_edge;
            ++crossings;
          }
        }
        block.vertex[static_cast<std::size_t>(cell_at(x, y, z))] = static_cast<std::int16_t>(block.positions.size());
        block.positions.push_back((block.at * kBlock + Eigen::Vector3i(x, y, z)).cast<float>() + sum / static_cast<float>(crossings));
      }
    }
  }
}

// ด้านที่ side ของบล็อก (0-5: -x +x -y +y -z +z) เห็นจุดนี้อยู่ข้างในผิวหรือไม่
bool inside_face(const Block& block, int side, int u, int v) {
  std::array<int, 3> at;
  at[static_cast<std::size_t>(side / 2)] = side % 2 ? kBlock : 0;
  at[static_cast<std::size_t>((side / 2 + 1) % 3)] = u;
  at[static_cast<std::size_t>((side / 2 + 2) % 3)] = v;
  return block.values[static_cast<std::size_t>(corner_at(at[0], at[1], at[2]))] < 0;
}

// ผิวพาดผ่านด้านนี้ออกไปหาบล็อกข้างเคียง
bool crosses(const Block& block, int side) {
  const bool first = inside_face(block, side, 0, 0);
  for (int u = 0; u < kCorners; ++u) {
    for (int v = 0; v < kCorners; ++v) {
      if (inside_face(block, side, u, v) != first) return true;
    }
  }
  return false;
}

// สองบล็อกที่ติดกันต้องเห็นด้านร่วมตรงกัน
bool agree(const Block& a, int side, const Block& b) {
  for (int u = 0; u < kCorners; ++u) {
    for (int v = 0; v < kCorners; ++v) {
      if (inside_face(a, side, u, v) != inside_face(b, side ^ 1, u, v)) return false;
    }
  }
  return true;
}

}  // namespace

ModelPart mesh_sdf(const Sdf& surface, const Sdf& occluder, const Eigen::Vector3f& low, const Eigen::Vector3f& high,
                   float cell) {
  const Eigen::Vector3i size = ((high - low) / (cell * kBlock)).array().ceil().cast<int>();
  const auto place = [&](const Eigen::Vector3f& at) { return Eigen::Vector3f(low + cell * at); };

  // บล็อกที่อยู่ไกลผิวไม่ต้องคำนวณทีละจุด
  const float reach = 1.35f * cell * kBlock * 0.5f * std::sqrt(3.0f);
  std::vector<std::int32_t> lookup(static_cast<std::size_t>(size.prod()), -1);
  const auto slot = [&](const Eigen::Vector3i& at) { return static_cast<std::size_t>(at.x() + size.x() * (at.y() + size.y() * at.z())); };
  cv::parallel_for_({0, size.z()}, [&](const cv::Range& range) {
    for (int z = range.start; z < range.end; ++z) {
      for (int y = 0; y < size.y(); ++y) {
        for (int x = 0; x < size.x(); ++x) {
          const Eigen::Vector3f middle = kBlock * (Eigen::Vector3f(static_cast<float>(x), static_cast<float>(y), static_cast<float>(z)).array() + 0.5f);
          if (std::abs(surface(place(middle))) <= reach) lookup[slot({x, y, z})] = 0;
        }
      }
    }
  });
  std::vector<Block> blocks;
  for (int z = 0; z < size.z(); ++z) {
    for (int y = 0; y < size.y(); ++y) {
      for (int x = 0; x < size.x(); ++x) {
        std::int32_t& at = lookup[slot({x, y, z})];
        if (at < 0) continue;
        at = static_cast<std::int32_t>(blocks.size());
        blocks.emplace_back().at = {x, y, z};
      }
    }
  }
  const auto field = [&](const Eigen::Vector3f& at) { return surface(place(at)); };
  cv::parallel_for_({0, static_cast<int>(blocks.size())}, [&](const cv::Range& range) {
    for (int b = range.start; b < range.end; ++b) sample(blocks[static_cast<std::size_t>(b)], field, 0.5f * reach);
  });

  // รอยพับกับรอยตัดทำให้ระยะเปลี่ยนเร็วกว่าที่ reach เผื่อไว้ บล็อกที่ถูกข้ามหรือประมาณผิดจึงเหลือเป็นรูในผ้า
  // ตามผิวออกไปทีละบล็อก แล้วคำนวณบล็อกพวกนั้นใหม่ครบทุกจุดจนด้านที่ติดกันตรงกันหมด
  std::vector<char> exact(blocks.size(), 0);
  std::vector<std::size_t> look(blocks.size());
  std::iota(look.begin(), look.end(), std::size_t{0});
  while (!look.empty()) {
    std::vector<std::size_t> redo;
    const auto want = [&](std::size_t index) {
      if (!exact[index]) redo.push_back(index);
      exact[index] = 1;
    };
    for (const std::size_t index : look) {
      for (int side = 0; side < 6; ++side) {
        const Eigen::Vector3i next = blocks[index].at + (side % 2 ? 1 : -1) * Eigen::Vector3i::Unit(side / 2);
        if (next.minCoeff() < 0 || (size - next).minCoeff() <= 0) continue;
        std::int32_t& at = lookup[slot(next)];
        if (at < 0) {
          if (!crosses(blocks[index], side)) continue;
          at = static_cast<std::int32_t>(blocks.size());
          blocks.emplace_back().at = next;
          exact.push_back(0);
          want(static_cast<std::size_t>(at));
        } else if (!(exact[index] && exact[static_cast<std::size_t>(at)]) && !agree(blocks[index], side, blocks[static_cast<std::size_t>(at)])) {
          want(index);
          want(static_cast<std::size_t>(at));
        }
      }
    }
    cv::parallel_for_({0, static_cast<int>(redo.size())}, [&](const cv::Range& range) {
      for (int i = range.start; i < range.end; ++i) sample(blocks[redo[static_cast<std::size_t>(i)]], field, std::numeric_limits<float>::infinity());
    });
    look = std::move(redo);
  }
  const cv::Range all(0, static_cast<int>(blocks.size()));
  cv::parallel_for_(all, [&](const cv::Range& range) {
    for (int b = range.start; b < range.end; ++b) place_vertices(blocks[static_cast<std::size_t>(b)]);
  });
  std::uint32_t total = 0;
  for (Block& block : blocks) {
    block.first = total;
    total += static_cast<std::uint32_t>(block.positions.size());
  }

  // ขอบที่ผิวตัดผ่านมีสี่ช่องล้อมรอบ บางช่องอยู่ในบล็อกข้างเคียง
  const auto vertex_in = [&](const Block& block, Eigen::Vector3i at) -> std::int64_t {
    Eigen::Vector3i home = block.at;
    for (int axis = 0; axis < 3; ++axis) {
      if (at[axis] >= 0) continue;
      at[axis] += kBlock;
      if (--home[axis] < 0) return -1;
    }
    const std::int32_t index = lookup[slot(home)];
    if (index < 0) return -1;
    const Block& owner = blocks[static_cast<std::size_t>(index)];
    const std::int16_t local = owner.vertex[static_cast<std::size_t>(cell_at(at.x(), at.y(), at.z()))];
    return local < 0 ? -1 : static_cast<std::int64_t>(owner.first) + local;
  };
  cv::parallel_for_(all, [&](const cv::Range& range) {
    for (int b = range.start; b < range.end; ++b) {
      Block& block = blocks[static_cast<std::size_t>(b)];
      for (int z = 0; z < kBlock; ++z) {
        for (int y = 0; y < kBlock; ++y) {
          for (int x = 0; x < kBlock; ++x) {
            const bool here = block.values[static_cast<std::size_t>(corner_at(x, y, z))] < 0;
            for (int axis = 0; axis < 3; ++axis) {
              if (here == (block.values[static_cast<std::size_t>(corner_at(x + (axis == 0), y + (axis == 1), z + (axis == 2)))] < 0)) continue;
              const Eigen::Vector3i cell_here(x, y, z), one = Eigen::Vector3i::Unit((axis + 1) % 3), two = Eigen::Vector3i::Unit((axis + 2) % 3);
              const std::array<std::int64_t, 4> q = {vertex_in(block, cell_here - one - two), vertex_in(block, cell_here - two),
                                                     vertex_in(block, cell_here), vertex_in(block, cell_here - one)};
              if (std::ranges::min(q) < 0) continue;
              for (const std::size_t i : here ? std::array<std::size_t, 6>{0, 1, 2, 0, 2, 3} : std::array<std::size_t, 6>{0, 3, 2, 0, 2, 1}) {
                block.triangles.push_back(static_cast<std::uint32_t>(q[i]));
              }
            }
          }
        }
      }
    }
  });

  ModelPart part;
  std::vector<Eigen::Vector3f> positions;
  positions.reserve(total);
  for (const Block& block : blocks) {
    for (const Eigen::Vector3f& at : block.positions) positions.push_back(place(at));
    part.triangles.insert(part.triangles.end(), block.triangles.begin(), block.triangles.end());
  }
  const auto count = static_cast<Eigen::Index>(positions.size());
  part.positions.resize(count, 3);
  part.normals.resize(count, 3);
  part.tints.resize(count, 3);
  part.weights = JointWeights::Zero(count, kJointCount);
  part.uvs.assign(positions.size(), Eigen::Vector2f(0.5f, 0.5f));
  cv::parallel_for_({0, static_cast<int>(count)}, [&](const cv::Range& range) {
    for (int i = range.start; i < range.end; ++i) {
      Eigen::Vector3f p = positions[static_cast<std::size_t>(i)];
      const Eigen::Vector3f normal = gradient(surface, p, 0.6f * cell);
      p -= std::clamp(surface(p), -0.5f * cell, 0.5f * cell) * normal;
      float open = 1;
      for (const float distance : {0.012f, 0.03f, 0.07f}) {
        open -= 0.36f * std::clamp(1 - occluder(p + distance * normal) / distance, 0.0f, 1.0f);
      }
      part.positions.row(i) = p.transpose();
      part.normals.row(i) = normal.transpose();
      part.tints.row(i).setConstant(std::max(0.12f, open));
    }
  });
  return part;
}

}  // namespace cloneface
