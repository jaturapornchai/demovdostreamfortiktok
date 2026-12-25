#include "live_face/skin_detail.h"

#include <Eigen/Geometry>
#include <algorithm>
#include <cmath>
#include <mutex>

#include "live_face/noise.h"

namespace cloneface {
namespace {

constexpr int kGrainSize = 1024;

// ช่องสุ่มที่ต่อกันสนิทเมื่อวางแผ่นซ้ำ คืนระยะถึงกลางช่องที่ใกล้สุดและรองลงมา หน่วยเป็นขนาดช่อง
cv::Vec2f tiled_cells(float u, float v, int count, std::uint32_t salt) {
  const float x = u * static_cast<float>(count), y = v * static_cast<float>(count);
  const int cx = cvFloor(x), cy = cvFloor(y);
  float nearest = 9, second = 9;
  for (int j = -1; j <= 1; ++j) {
    for (int i = -1; i <= 1; ++i) {
      const int wx = (cx + i + count) % count, wy = (cy + j + count) % count;
      const std::uint32_t id = static_cast<std::uint32_t>(wx * 73856093) ^ static_cast<std::uint32_t>(wy * 19349663) ^ salt;
      const float d = std::hypot(static_cast<float>(cx + i) + random_at(id) - x, static_cast<float>(cy + j) + random_at(id + 0x9e3779b9u) - y);
      if (d < nearest) {
        second = nearest;
        nearest = d;
      } else {
        second = std::min(second, d);
      }
    }
  }
  return {nearest, second};
}

float tiled_noise(float u, float v, int count, std::uint32_t salt) {
  const float x = u * static_cast<float>(count), y = v * static_cast<float>(count);
  const int cx = cvFloor(x), cy = cvFloor(y);
  const float fx = smooth(0, 1, x - static_cast<float>(cx)), fy = smooth(0, 1, y - static_cast<float>(cy));
  const auto at = [&](int i, int j) {
    return random_at(static_cast<std::uint32_t>(((cx + i) % count) * 73856093) ^ static_cast<std::uint32_t>(((cy + j) % count) * 19349663) ^ salt);
  };
  return 2 * ((at(0, 0) * (1 - fx) + at(1, 0) * fx) * (1 - fy) + (at(0, 1) * (1 - fx) + at(1, 1) * fx) * fy) - 1;
}

// ทิศกระจายเท่ากันรอบทรงกลม
Eigen::Vector3f direction(int i, int count) {
  const float y = 1 - 2 * (static_cast<float>(i) + 0.5f) / static_cast<float>(count), a = static_cast<float>(i) * 2.399963f;
  const float r = std::sqrt(1 - y * y);
  return {r * std::cos(a), y, r * std::sin(a)};
}

// แสงจากทุกทิศที่ไม่ถูกส่วนอื่นของหัวบัง วาดความลึกจากแต่ละทิศแล้วเทียบ
Eigen::VectorXf openness(const Points& positions, const Points& normals, const std::vector<std::int32_t>& triangles) {
  constexpr int kDirections = 128, kSize = 420;
  constexpr float kCell = 0.0011f, kSlack = 0.0016f;
  const Eigen::Index count = positions.rows();
  const Eigen::RowVector3f middle = 0.5f * (positions.colwise().minCoeff() + positions.colwise().maxCoeff());
  Eigen::VectorXf open = Eigen::VectorXf::Zero(count), all = Eigen::VectorXf::Zero(count);
  std::mutex adding;
  cv::parallel_for_({0, kDirections}, [&](const cv::Range& range) {
    Eigen::VectorXf seen = Eigen::VectorXf::Zero(count), whole = Eigen::VectorXf::Zero(count);
    Points placed(count, 3);
    for (int d = range.start; d < range.end; ++d) {
      const Eigen::Vector3f toward = direction(d, kDirections);
      const Eigen::Vector3f across = toward.unitOrthogonal(), along = toward.cross(across);
      placed.col(0) = ((positions.rowwise() - middle) * across).array() / kCell + 0.5f * kSize;
      placed.col(1) = ((positions.rowwise() - middle) * along).array() / kCell + 0.5f * kSize;
      placed.col(2) = (positions.rowwise() - middle) * toward;
      cv::Mat1f nearest(kSize, kSize, -10.0f);
      for (std::size_t t = 0; t < triangles.size(); t += 3) {
        const Eigen::RowVector3f a = placed.row(triangles[t]), b = placed.row(triangles[t + 1]), c = placed.row(triangles[t + 2]);
        const float area = (b.x() - a.x()) * (c.y() - a.y()) - (b.y() - a.y()) * (c.x() - a.x());
        if (std::abs(area) < 1e-6f) continue;
        const int x0 = std::max(0, cvCeil(std::min({a.x(), b.x(), c.x()}))), x1 = std::min(kSize - 1, cvFloor(std::max({a.x(), b.x(), c.x()})));
        const int y0 = std::max(0, cvCeil(std::min({a.y(), b.y(), c.y()}))), y1 = std::min(kSize - 1, cvFloor(std::max({a.y(), b.y(), c.y()})));
        for (int y = y0; y <= y1; ++y) {
          for (int x = x0; x <= x1; ++x) {
            const float px = static_cast<float>(x), py = static_cast<float>(y);
            const float wb = ((px - a.x()) * (c.y() - a.y()) - (py - a.y()) * (c.x() - a.x())) / area;
            const float wc = ((b.x() - a.x()) * (py - a.y()) - (b.y() - a.y()) * (px - a.x())) / area;
            if (wb < 0 || wc < 0 || wb + wc > 1) continue;
            float& depth = nearest(y, x);
            depth = std::max(depth, a.z() + wb * (b.z() - a.z()) + wc * (c.z() - a.z()));
          }
        }
      }
      for (Eigen::Index v = 0; v < count; ++v) {
        const float facing = normals.row(v).dot(toward);
        if (facing <= 0) continue;
        whole[v] += facing;
        // ยกจุดขึ้นจากผิวเล็กน้อย ผิวจะได้ไม่บังตัวเอง
        const float x = placed(v, 0) + kSlack / kCell * normals.row(v).dot(across), y = placed(v, 1) + kSlack / kCell * normals.row(v).dot(along);
        const cv::Point at(cvRound(x), cvRound(y));
        if (!cv::Rect(0, 0, kSize, kSize).contains(at) || nearest(at) < placed(v, 2) + kSlack * (facing + 0.6f)) seen[v] += facing;
      }
    }
    const std::scoped_lock lock(adding);
    open += seen;
    all += whole;
  });
  return open.cwiseQuotient(all.cwiseMax(1e-6f));
}

// เฉลี่ยกับจุดข้างเคียง
Eigen::VectorXf softened(const Eigen::VectorXf& values, const std::vector<std::int32_t>& triangles) {
  Eigen::VectorXf sum = 2 * values, weight = Eigen::VectorXf::Constant(values.size(), 2.0f);
  for (std::size_t t = 0; t < triangles.size(); t += 3) {
    for (std::size_t k = 0; k < 3; ++k) {
      const int a = triangles[t + k], b = triangles[t + (k + 1) % 3];
      sum[a] += 0.5f * values[b];
      sum[b] += 0.5f * values[a];
      weight[a] += 0.5f;
      weight[b] += 0.5f;
    }
  }
  return sum.cwiseQuotient(weight);
}

Eigen::VectorXf curvature(const Points& positions, const Points& normals, const std::vector<std::int32_t>& triangles) {
  Eigen::VectorXf bend = Eigen::VectorXf::Zero(positions.rows()), length = Eigen::VectorXf::Constant(positions.rows(), 1e-6f);
  for (std::size_t t = 0; t < triangles.size(); t += 3) {
    for (std::size_t k = 0; k < 3; ++k) {
      const int a = triangles[t + k], b = triangles[t + (k + 1) % 3];
      const float turned = (normals.row(a) - normals.row(b)).norm(), apart = (positions.row(a) - positions.row(b)).norm();
      for (const int v : {a, b}) {
        bend[v] += turned;
        length[v] += apart;
      }
    }
  }
  return bend.cwiseQuotient(length) * 0.01f;
}

}  // namespace

cv::Mat skin_grain() {
  cv::Mat1f height(kGrainSize, kGrainSize);
  height.forEach([](float& h, const int* at) {
    const float u = (static_cast<float>(at[1]) + 0.5f) / kGrainSize, v = (static_cast<float>(at[0]) + 0.5f) / kGrainSize;
    // ร่องหลักไขว้กันเป็นตารางเบี้ยวราว 0.45 มม. แล้วแตกเป็นร่องย่อย
    const float bent_u = u + 0.004f * tiled_noise(u, v, 21, 5), bent_v = v + 0.004f * tiled_noise(u, v, 21, 6);
    const cv::Vec2f large = tiled_cells(bent_u, bent_v, 56, 17), small = tiled_cells(u, v, 150, 43);
    h = 34.0f - 21.0f * smooth(0.30f, 0.0f, large[1] - large[0]) - 7.0f * smooth(0.34f, 0.0f, small[1] - small[0]);
    h += 9.0f * (0.35f - large[0] * large[0]) + 5.0f * tiled_noise(u, v, 90, 7) + 2.5f * tiled_noise(u, v, 330, 8);
  });
  cv::Mat result(kGrainSize, kGrainSize, CV_16UC2);
  result.forEach<cv::Vec2w>([&](cv::Vec2w& pixel, const int* at) {
    constexpr float kStep = kGrainTile / kGrainSize * 1e6f;  // ไมครอนต่อจุด
    const int next_row = (at[0] + 1) % kGrainSize, next_column = (at[1] + 1) % kGrainSize;
    const float h = height(at[0], at[1]);
    const float du = (height(at[0], next_column) - h) / kStep, dv = (height(next_row, at[1]) - h) / kStep;
    pixel = {cv::saturate_cast<std::uint16_t>(h * 1e-6f / kGrainRange * 65535), cv::saturate_cast<std::uint16_t>((du * du + dv * dv) * 65535)};
  });
  return result;
}

Points skin_traits(const Points& positions, const Points& normals, const std::vector<std::int32_t>& triangles,
                   const std::vector<bool>& may_be_thin) {
  Points traits(positions.rows(), 3);
  traits.col(0) = softened(openness(positions, normals, triangles), triangles);
  traits.col(1) = softened(softened(curvature(positions, normals, triangles), triangles), triangles);
  // ความหนาคือระยะถึงผิวฝั่งตรงข้ามที่หันหนีกัน
  std::vector<int> candidates;
  for (std::size_t v = 0; v < may_be_thin.size(); ++v) {
    if (may_be_thin[v]) candidates.push_back(static_cast<int>(v));
  }
  Eigen::VectorXf thin = Eigen::VectorXf::Zero(positions.rows());
  cv::parallel_for_({0, static_cast<int>(candidates.size())}, [&](const cv::Range& range) {
    for (int i = range.start; i < range.end; ++i) {
      const int v = candidates[static_cast<std::size_t>(i)];
      float thickness = 1;
      for (const int other : candidates) {
        const Eigen::RowVector3f apart = positions.row(other) - positions.row(v);
        const float depth = -apart.dot(normals.row(v)), distance = apart.norm();
        if (depth > 0.75f * distance && normals.row(v).dot(normals.row(other)) < -0.3f) thickness = std::min(thickness, distance);
      }
      thin[v] = smooth(0.014f, 0.0035f, thickness);
    }
  });
  traits.col(2) = softened(softened(thin, triangles), triangles);
  return traits;
}

}  // namespace cloneface
