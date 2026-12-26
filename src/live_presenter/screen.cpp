#include "live_presenter/screen.h"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <opencv2/core.hpp>
#include <stdexcept>

namespace cloneface {
namespace {

// at คือตำแหน่งในพื้นที่ (0-1) นับจากมุมซ้ายบน
constexpr char kVertex[] = R"(#version 450
uniform vec4 area;  // ซ้าย บน กว้าง สูง เทียบกับหน้าต่าง
out vec2 at;
void main() {
  at = vec2(gl_VertexID & 1, gl_VertexID >> 1);
  vec2 p = area.xy + at * area.zw;
  gl_Position = vec4(2 * p.x - 1, 1 - 2 * p.y, 0, 1);
})";

// หน้าที่ AI วาดกลืนเข้าภาพนิ่งที่ขอบ จึงไม่เห็นรอยต่อ
constexpr char kPersonFragment[] = R"(#version 450
layout(binding = 0) uniform sampler2D picture;
layout(binding = 1) uniform sampler2D face;
layout(binding = 2) uniform sampler2D skin;
layout(binding = 3) uniform sampler2D face_before;
layout(binding = 4) uniform sampler2D skin_before;
layout(binding = 5) uniform sampler2D way;  // จากหน้าก่อนไปหน้าล่าสุด: ระยะที่เลื่อน, เชื่อหน้าล่าสุดแค่ไหน
layout(binding = 6) uniform sampler2D film;  // ภาพเต็มจากวิดีโอ
layout(binding = 7) uniform sampler2D film_before;
layout(binding = 8) uniform sampler2D flow;  // แต่ละจุดเลื่อนจาก film_before มา film เท่าไร (0-1)
const float kCrisp = 0.5;  // โมเดลวาดนุ่มกว่าภาพนิ่ง
const float kFilmCrisp = 0.35;
uniform vec4 view;       // ส่วนของภาพนิ่งที่เห็น เป็นพิกเซล: ซ้าย บน กว้าง สูง
uniform mat2x3 to_face;  // จากพิกเซลในภาพนิ่งไปตำแหน่งในหน้า (0-1)
uniform bool has_face;
uniform bool filmed;
uniform float played;    // เปลี่ยนจาก film_before มาเป็น film แล้วแค่ไหน 0-1
uniform float arrived;   // เปลี่ยนจากหน้าก่อนมาเป็นหน้าล่าสุดแล้วแค่ไหน 0-1
uniform vec3 breath;     // กลางตัว, ฐานคอ, ระยะที่ยกขึ้น เป็นพิกเซลในภาพนิ่ง
uniform vec2 grain;       // ความแรง, เลขที่เปลี่ยนทุกภาพ
uniform bool seated;
in vec2 at;
layout(location = 0) out vec4 color;
vec4 weights(float t) {  // Catmull-Rom
  return vec4(-t + 2 * t * t - t * t * t, 2 - 5 * t * t + 3 * t * t * t, t + 4 * t * t - 3 * t * t * t, -t * t + t * t * t) / 2;
}
// ขยายภาพโดยไม่เห็นเป็นช่องพิกเซล
vec3 enlarged(sampler2D image, vec2 q, float crisp) {
  ivec2 size = textureSize(image, 0);
  vec2 p = q * size - 0.5;
  vec2 step = fwidth(p);
  if (max(step.x, step.y) > 1) return texture(image, q).rgb;
  ivec2 corner = ivec2(floor(p));
  vec4 x = weights(p.x - corner.x), y = weights(p.y - corner.y);
  vec3 sum = vec3(0), around = vec3(0);
  for (int j = 0; j < 4; ++j) {
    for (int i = 0; i < 4; ++i) {
      vec3 c = texelFetch(image, clamp(corner + ivec2(i - 1, j - 1), ivec2(0), size - 1), 0).rgb;
      sum += x[i] * y[j] * c;
      around += c / 16;
    }
  }
  return sum + crisp * (sum - around);
}
// เม็ดภาพแบบเซนเซอร์กล้อง ค่าเฉลี่ย 0
float noise(vec2 p) {
  vec3 q = fract(vec3(p.xyx) * 0.1031 + grain.y);
  q += dot(q, q.yzx + 33.33);
  return fract((q.x + q.y) * q.z) - 0.5;
}
// ภาพเต็มที่หน้าวางทับ ระหว่างสองภาพของวิดีโอเลื่อนแต่ละจุดไปตามทาง มือที่ขยับจึงไม่เป็นเงาซ้อน
vec3 behind(vec2 q) {
  if (!filmed) return enlarged(picture, q, 0);
  if (played >= 1) return enlarged(film, q, kFilmCrisp);
  vec2 go = texture(flow, q).xy;
  return mix(enlarged(film_before, q - played * go, kFilmCrisp), enlarged(film, q + (1 - played) * go, kFilmCrisp), played);
}
void main() {
  vec2 pixel = view.xy + at * view.zw;
  // ไหล่กับอกยกขึ้นตามลมหายใจ ฉากหลังด้านข้างอยู่นิ่ง
  float width = textureSize(picture, 0).x;
  pixel.y += breath.z * smoothstep(0, 0.2 * width, pixel.y - breath.y) * (1 - smoothstep(0.35 * width, 0.5 * width, abs(pixel.x - breath.x)));
  color = vec4(behind(pixel / textureSize(picture, 0)), 1);
  color.rgb += grain.x * noise(gl_FragCoord.xy);
  if (!has_face) return;
  vec2 q = vec3(pixel, 1) * to_face;
  vec2 edge = min(q, 1 - q);
  edge.y = min(2 * q.y, 1 - q.y);  // ขอบบนแคบกว่า ไม่งั้นผมจางเมื่อเงยหน้า
  vec3 go = arrived < 1 ? texture(way, q).xyz : vec3(0);
  vec2 now = q + (1 - arrived) * go.xy, was = q - arrived * go.xy;
  vec3 drawn = enlarged(face, now, kCrisp) + texture(skin, now).rgb;
  if (arrived < 1) {
    float trust = clamp(go.z, 0.01, 0.99), here = arrived * trust;
    drawn = mix(enlarged(face_before, was, kCrisp) + texture(skin_before, was).rgb, drawn, here / (here + (1 - arrived) * (1 - trust)));
  }
  drawn += grain.x * noise(gl_FragCoord.xy);
  float share = smoothstep(0.02, 0.14, min(edge.x, edge.y));
  // หัวขยับน้อย ใช้เฉพาะรอบหัว ของบนชั้นข้างหลังจะได้ไม่ไหวตามหัว
  if (seated) share = min(share, 1 - smoothstep(0.87, 0.99, length(vec2((q.x - 0.5) / 0.42, max(0.5 - q.y, 0) / 0.5))));
  color.rgb = mix(color.rgb, drawn, share);
})";

// เลื่อนรายละเอียดผิวจากภาพนิ่งไปตามจุดบนหน้า
constexpr char kStretchVertex[] = R"(#version 450
layout(location = 0) in vec2 now;
layout(location = 1) in vec2 still;
layout(location = 2) in float strength;
out vec2 from;
out float share;
void main() {
  from = still;
  share = strength;
  gl_Position = vec4(2 * now - 1, 0, 1);
})";

constexpr char kStretchFragment[] = R"(#version 450
layout(binding = 0) uniform sampler2D detail;
in vec2 from;
in float share;
layout(location = 0) out vec4 color;
void main() { color = vec4(share * (texture(detail, from).rgb - 128.0 / 255), 1); })";

// หน้าระหว่างสองภาพ แต่ละจุดอยู่ระหว่างทาง
constexpr char kWayVertex[] = R"(#version 450
layout(location = 0) in vec2 now;
layout(location = 1) in vec2 before;
layout(location = 2) in float trust;
uniform float arrived;
out vec3 go;
void main() {
  go = vec3(now - before, trust);
  gl_Position = vec4(2 * mix(before, now, arrived) - 1, 0, 1);
})";

constexpr char kWayFragment[] = R"(#version 450
in vec3 go;
layout(location = 0) out vec4 color;
void main() { color = vec4(go, 1); })";

constexpr int kSkinPixels = 1024, kWayPixels = 512;
constexpr float kNeckBase = 0.55f;  // จากกลางหน้าลงมา เทียบกับขนาด FaceCrop คางอยู่ราว 0.37 ถ้ายกตั้งแต่คางจะเห็นคอยืดหด

// other คือที่เดิมของจุดนี้ ในภาพนิ่งหรือในภาพก่อน share คือความแรงของผิวหรือความเชื่อภาพล่าสุด
struct Corner {
  cv::Point2f now, other;
  float share;
};

constexpr char kLayerFragment[] = R"(#version 450
layout(binding = 0) uniform sampler2D layer;
in vec2 at;
layout(location = 0) out vec4 color;
void main() { color = texture(layer, at); })";

}  // namespace

// ภาพที่เปลี่ยนบ่อย จองที่ใหม่เฉพาะเมื่อขนาดเปลี่ยน
class Screen::LiveTexture {
 public:
  void update(const cv::Mat& image) {
    if (image.type() != CV_8UC3 && image.type() != CV_8UC4) throw std::invalid_argument("ชนิดภาพไม่ถูกต้อง");
    const cv::Mat whole = image.isContinuous() ? image : image.clone();
    if (!texture_ || texture_->size() != whole.size()) {
      texture_ = std::make_unique<GpuTexture>(GL_RGBA8, whole.size(), kLevels);
      glTextureParameteri(texture_->id(), GL_TEXTURE_MIN_FILTER, GL_LINEAR_MIPMAP_LINEAR);
    }
    glPixelStorei(GL_UNPACK_ALIGNMENT, 1);
    glTextureSubImage2D(texture_->id(), 0, 0, 0, whole.cols, whole.rows, whole.channels() == 4 ? GL_BGRA : GL_BGR, GL_UNSIGNED_BYTE, whole.data);
    glGenerateTextureMipmap(texture_->id());
  }
  bool empty() const { return !texture_; }
  cv::Size size() const { return texture_->size(); }
  void bind(GLuint unit) const { texture_->bind(unit); }

 private:
  static constexpr int kLevels = 3;
  std::unique_ptr<GpuTexture> texture_;
};

struct Screen::FaceLayer {
  LiveTexture face;
  GpuTexture skin{GL_RGBA16F, {kSkinPixels, kSkinPixels}, 1};  // detail_ ที่เลื่อนไปตามหน้าแล้ว
  GpuTarget target{{&skin}};
  std::vector<cv::Point2f> points;
};

struct Screen::Film {
  LiveTexture now, before;
  std::unique_ptr<GpuTexture> flow;
  bool on = false, moving = false;  // มีภาพล่าสุด และมีทางจากภาพก่อนมาหา
};

struct Screen::WayLayer {
  GpuTexture way{GL_RGBA16F, {kWayPixels, kWayPixels}, 1};
  GpuTarget target{{&way}};
  GLsizei corners = 0;
};

Screen::Screen()
    : person_(kVertex, kPersonFragment),
      layer_(kVertex, kLayerFragment),
      stretch_(kStretchVertex, kStretchFragment),
      way_(kWayVertex, kWayFragment),
      picture_(std::make_unique<LiveTexture>()),
      face_(std::make_unique<FaceLayer>()),
      before_(std::make_unique<FaceLayer>()),
      page_(std::make_unique<LiveTexture>()),
      detail_(std::make_unique<LiveTexture>()),
      between_(std::make_unique<WayLayer>()),
      film_(std::make_unique<Film>()) {
  glCreateVertexArrays(1, &empty_array_);
  glCreateVertexArrays(1, &skin_array_);
  glCreateBuffers(1, &skin_buffer_);
  glCreateBuffers(1, &way_buffer_);
  const auto attribute = [this](GLuint index, GLint count, std::size_t offset) {
    glEnableVertexArrayAttrib(skin_array_, index);
    glVertexArrayAttribFormat(skin_array_, index, count, GL_FLOAT, GL_FALSE, static_cast<GLuint>(offset));
    glVertexArrayAttribBinding(skin_array_, index, 0);
  };
  attribute(0, 2, offsetof(Corner, now));
  attribute(1, 2, offsetof(Corner, other));
  attribute(2, 1, offsetof(Corner, share));
}

Screen::~Screen() {
  glDeleteVertexArrays(1, &empty_array_);
  glDeleteVertexArrays(1, &skin_array_);
  glDeleteBuffers(1, &skin_buffer_);
  glDeleteBuffers(1, &way_buffer_);
}

void Screen::set_picture(const cv::Mat& bgr) {
  picture_->update(bgr);
  has_face_ = has_before_ = film_->on = false;
}

void Screen::set_film(const PaintedFace& face) {
  const bool before = film_->on;
  film_->on = !face.picture.empty();
  film_->moving = film_->on && before && !face.flow.empty();
  if (!film_->on) return;
  std::swap(film_->now, film_->before);
  film_->now.update(face.picture);
  if (!film_->moving) return;
  if (!film_->flow || film_->flow->size() != face.flow.size()) film_->flow = std::make_unique<GpuTexture>(GL_RG16F, face.flow.size(), 1);
  glTextureSubImage2D(film_->flow->id(), 0, 0, 0, face.flow.cols, face.flow.rows, GL_RG, GL_FLOAT, face.flow.data);
}

void Screen::set_face(const PaintedFace& face) {
  set_film(face);
  has_before_ = has_face_;
  has_face_ = !face.image.empty();
  crop_ = face.crop;
  if (!has_face_) return;
  std::swap(face_, before_);
  face_->face.update(face.image);
  face_->points = face.points;
  stretch_skin(face);
  std::vector<Corner> corners;
  if (has_before_ && !before_->points.empty() && !face.points.empty()) {
    for (const Between& p : between_faces(*face.skin, before_->points, face.points)) corners.push_back({p.now, p.before, p.trust});
  }
  between_->corners = static_cast<GLsizei>(corners.size());
  if (!corners.empty()) glNamedBufferData(way_buffer_, static_cast<GLsizeiptr>(corners.size() * sizeof(Corner)), corners.data(), GL_STREAM_DRAW);
}

// พื้นที่ที่ไม่มีจุดให้ตามไม่เลื่อน เชื่อทั้งสองภาพเท่ากัน
void Screen::find_way(float arrived) const {
  between_->target.bind();
  glViewport(0, 0, kWayPixels, kWayPixels);
  glClearColor(0, 0, 0.5f, 0);
  glClear(GL_COLOR_BUFFER_BIT);
  way_.use();
  glUniform1f(way_.at("arrived"), arrived);
  draw_corners(way_buffer_, between_->corners);
  glBindFramebuffer(GL_FRAMEBUFFER, canvas_);
  glViewport(0, 0, window_.width, window_.height);
  glBindVertexArray(empty_array_);
}

void Screen::draw_corners(GLuint buffer, GLsizei count) const {
  glBindVertexArray(skin_array_);
  glVertexArrayVertexBuffer(skin_array_, 0, buffer, 0, sizeof(Corner));
  glDrawArrays(GL_TRIANGLES, 0, count);
}

void Screen::stretch_skin(const PaintedFace& face) {
  face_->target.bind();
  glViewport(0, 0, kSkinPixels, kSkinPixels);
  glDisable(GL_DEPTH_TEST);
  glDisable(GL_CULL_FACE);
  glDisable(GL_BLEND);
  glClearColor(0, 0, 0, 0);
  glClear(GL_COLOR_BUFFER_BIT);
  if (face.points.empty()) return;
  if (loaded_skin_ != face.skin) detail_->update(face.skin->detail);
  loaded_skin_ = face.skin;
  const std::vector<float> strength = skin_strength(*face.skin, face.points);
  std::vector<Corner> corners;
  for (const cv::Vec3i& triangle : face.skin->triangles) {
    for (int k = 0; k < 3; ++k) {
      const std::size_t i = static_cast<std::size_t>(triangle[k]);
      corners.push_back({face.points[i], face.skin->points[i], strength[i]});
    }
  }
  glNamedBufferData(skin_buffer_, static_cast<GLsizeiptr>(corners.size() * sizeof(Corner)), corners.data(), GL_STREAM_DRAW);
  stretch_.use();
  detail_->bind(0);
  draw_corners(skin_buffer_, static_cast<GLsizei>(corners.size()));
}

void Screen::set_page(const cv::Mat& bgra) { page_->update(bgra); }

void Screen::begin(cv::Size size, GLuint canvas) {
  window_ = size;
  canvas_ = canvas;
  glBindFramebuffer(GL_FRAMEBUFFER, canvas);
  glViewport(0, 0, size.width, size.height);
  glDisable(GL_DEPTH_TEST);
  glDisable(GL_CULL_FACE);
  glDisable(GL_BLEND);
  glClearColor(0, 0, 0, 1);
  glClear(GL_COLOR_BUFFER_BIT);
  glBindVertexArray(empty_array_);
}

void Screen::place(const GpuProgram& program, const cv::Rect2f& area) const {
  const float width = static_cast<float>(window_.width), height = static_cast<float>(window_.height);
  program.use();
  glUniform4f(program.at("area"), area.x / width, area.y / height, area.width / width, area.height / height);
}

void Screen::draw_person(const cv::Rect2f& area, float closeup, const Liveliness& liveliness, float arrived) const {
  if (picture_->empty()) return;
  // ส่วนที่เกินพื้นที่ตัดออก โดยให้หน้าอยู่กลาง
  const cv::Size2f picture = picture_->size();
  const float scale = std::min(picture.width / area.width, picture.height / area.height) / closeup;
  const cv::Size2f shown(area.width * scale, area.height * scale);
  const cv::Point2f middle = crop_.size > 0 ? crop_.center : cv::Point2f(picture.width / 2, picture.height / 2);
  const float left = std::clamp(middle.x + liveliness.sway.x - shown.width / 2, 0.0f, picture.width - shown.width);
  const float level = std::clamp(middle.y + liveliness.sway.y - shown.height / 2, 0.0f, picture.height - shown.height);
  const float top = std::lerp(level, picture.height - shown.height, liveliness.low);
  const float played = film_->moving ? arrived : 1;
  if (!has_before_) arrived = 1;
  if (arrived < 1) find_way(arrived);
  place(person_, area);
  glUniform4f(person_.at("view"), left, top, shown.width, shown.height);
  glUniform1i(person_.at("has_face"), has_face_ ? 1 : 0);
  glUniform1f(person_.at("arrived"), arrived);
  glUniform1i(person_.at("seated"), liveliness.seated);
  glUniform3f(person_.at("breath"), middle.x, middle.y + kNeckBase * crop_.size, liveliness.breath);
  glUniform2f(person_.at("grain"), liveliness.grain, liveliness.seed);
  glUniform1i(person_.at("filmed"), film_->on ? 1 : 0);
  glUniform1f(person_.at("played"), played);
  picture_->bind(0);
  if (film_->on) film_->now.bind(6);
  if (film_->moving) {
    film_->before.bind(7);
    film_->flow->bind(8);
  }
  if (has_face_) {
    const cv::Matx23f map = crop_.to_image();
    const cv::Matx22f inverse = map.get_minor<2, 2>(0, 0).inv();
    const cv::Vec2f origin = inverse * cv::Vec2f(map(0, 2), map(1, 2));
    const float rows[] = {inverse(0, 0), inverse(0, 1), -origin[0], inverse(1, 0), inverse(1, 1), -origin[1]};
    glUniformMatrix2x3fv(person_.at("to_face"), 1, GL_FALSE, rows);
    face_->face.bind(1);
    face_->skin.bind(2);
    if (has_before_) {
      before_->face.bind(3);
      before_->skin.bind(4);
      between_->way.bind(5);
    }
  }
  glDrawArrays(GL_TRIANGLE_STRIP, 0, 4);
}

void Screen::draw_page(const cv::Rect2f& area) const {
  if (page_->empty()) return;
  glEnable(GL_BLEND);
  glBlendFunc(GL_ONE, GL_ONE_MINUS_SRC_ALPHA);
  place(layer_, area);
  page_->bind(0);
  glDrawArrays(GL_TRIANGLE_STRIP, 0, 4);
  glDisable(GL_BLEND);
}

cv::Mat Screen::snapshot() const {
  cv::Mat image(window_, CV_8UC3);
  glPixelStorei(GL_PACK_ALIGNMENT, 1);
  glReadPixels(0, 0, window_.width, window_.height, GL_BGR, GL_UNSIGNED_BYTE, image.data);
  cv::flip(image, image, 0);
  return image;
}

}  // namespace cloneface
