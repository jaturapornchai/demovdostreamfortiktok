#include "live_presenter/page.h"

#include <algorithm>
#include <opencv2/imgproc.hpp>

#include "live_presenter/canvas.h"

namespace cloneface {
namespace {

constexpr double kGlow = 12;  // ระยะฟุ้งของแสง
constexpr float kMargin = 60, kContent = kPageWidth - 2 * kMargin;
constexpr float kDividerHeight = 6, kSeriesTop = 670, kCardTop = 738;
constexpr float kInviteWidth = 640, kInviteBottom = 1838, kBarTop = 1856, kBarHeight = 10;

const D2D1_COLOR_F kBackTop{0.047f, 0.055f, 0.118f, 1}, kBackBottom{0.027f, 0.031f, 0.070f, 1};
const D2D1_COLOR_F kCardFill{0.075f, 0.102f, 0.220f, 1}, kCardEdge{0.235f, 0.290f, 0.545f, 1};
const D2D1_COLOR_F kAccent{0.545f, 0.361f, 0.965f, 1}, kTrack{1, 1, 1, 0.12f};
const D2D1_COLOR_F kSoft{0.835f, 0.859f, 0.945f, 1}, kDim{0.655f, 0.675f, 0.800f, 1};
const D2D1_COLOR_F kShade{0.03f, 0.03f, 0.07f, 0.72f};

}  // namespace

// ชิ้นส่วนของหน้าที่มีแผ่นหัวข้อ
struct Page::Board : Canvas {
  void background() { shade({0, kPresenterArea.height, kPageWidth, kPageHeight - kPresenterArea.height}, kBackTop, kBackBottom); }

  void badge(const std::string& value, const D2D1_COLOR_F& color) {
    const Text block = layout(value, 116, DWRITE_FONT_WEIGHT_BOLD, kPageWidth, false);
    draw(block.Get(), kPageWidth - 44 - size_of(block.Get()).width, 34, color);
  }

  void pill(const std::string& value, float x, float bottom, float size) {
    const Text block = layout(value, size, DWRITE_FONT_WEIGHT_BOLD, kContent, false);
    const cv::Size2f extent = size_of(block.Get());
    const cv::Rect2f area(x, bottom - extent.height - 16, extent.width + 2 * size, extent.height + 16);
    fill(area, kShade, area.height / 2);
    draw(block.Get(), x + size, area.y + 8, kText);
  }

  // แผ่นหัวข้อ คืนขอบล่าง
  float card(const Slide& slide) {
    constexpr float kPad = 44, kDot = 14, kIndent = 44, kTitleGap = 14, kGap = 6;
    const float inner = kContent - 2 * kPad;
    const Text title = layout(slide.title, 52, DWRITE_FONT_WEIGHT_BOLD, inner, false);
    std::vector<Text> points;
    float height = 2 * kPad - 12 + size_of(title.Get()).height + (slide.points.empty() ? 0 : kTitleGap);
    for (const std::string& point : slide.points) {
      points.push_back(layout(point, 38, DWRITE_FONT_WEIGHT_NORMAL, inner - kIndent, false));
      height += size_of(points.back().Get()).height + kGap;
    }
    const cv::Rect2f area(kMargin, kCardTop, kContent, height);
    fill(area, kCardFill, 30);
    outline(area, kCardEdge, 30, 2);
    float y = kCardTop + kPad - 6;
    draw(title.Get(), kMargin + kPad, y, kText);
    y += size_of(title.Get()).height + kTitleGap;
    for (const Text& point : points) {
      fill({kMargin + kPad, y + 38 * 1.42f / 2 - kDot / 2, kDot, kDot}, kAccent, kDot / 2);
      draw(point.Get(), kMargin + kPad + kIndent, y, kSoft);
      y += size_of(point.Get()).height + kGap;
    }
    return kCardTop + height;
  }

  // กล่องชวนติดตาม คืนขอบบน
  float invite(const std::vector<std::string>& lines) {
    if (lines.empty()) return kBarTop;
    constexpr float kFirst = 38, kRest = 30, kPad = 20;
    float height = 2 * kPad;
    for (std::size_t i = 0; i < lines.size(); ++i) height += 1.42f * (i == 0 ? kFirst : kRest);
    const cv::Rect2f area((kPageWidth - kInviteWidth) / 2, kInviteBottom - height, kInviteWidth, height);
    fill(area, kCardFill, 24);
    outline(area, kCardEdge, 24, 2);
    float y = area.y + kPad;
    for (std::size_t i = 0; i < lines.size(); ++i) {
      y += text(lines[i], i == 0 ? kFirst : kRest, i == 0 ? DWRITE_FONT_WEIGHT_BOLD : DWRITE_FONT_WEIGHT_NORMAL, i == 0 ? kText : kDim, area.x, y, area.width, true);
    }
    return area.y;
  }

  // คำบรรยายกลางพื้นที่ว่าง ย่อตัวอักษรถ้ายาวเกินที่
  void caption(const std::string& value, float top, float bottom) {
    if (value.empty()) return;
    for (float size = 68;; size -= 4) {
      const Text block = layout(value, size, DWRITE_FONT_WEIGHT_BOLD, kContent, true);
      const float height = size_of(block.Get()).height;
      if (height > bottom - top && size > 28) continue;
      draw(block.Get(), kMargin, (top + bottom - height) / 2, kText);
      return;
    }
  }
};

namespace {

// แสงฟุ้งรอบสิ่งที่วาดไว้ ทำบนภาพย่อเพราะฟุ้งแล้วไม่เห็นความต่าง
cv::Mat glow(const cv::Mat& light, double radius) {
  constexpr int kShrink = 4;
  cv::Mat shrunk, result;
  cv::resize(light, shrunk, {}, 1.0 / kShrink, 1.0 / kShrink, cv::INTER_AREA);
  cv::GaussianBlur(shrunk, shrunk, {}, radius / kShrink);
  cv::resize(shrunk, result, light.size(), 0, 0, cv::INTER_LINEAR);
  return result;
}

// ทั้งสองชั้นคูณ alpha ไว้แล้ว
cv::Mat over(const cv::Mat& layer, const cv::Mat& below) {
  cv::Mat result(layer.size(), CV_8UC4);
  cv::parallel_for_({0, layer.rows}, [&](const cv::Range& rows) {
    for (int y = rows.start; y < rows.end; ++y) {
      const cv::Vec4b *top = layer.ptr<cv::Vec4b>(y), *under = below.ptr<cv::Vec4b>(y);
      cv::Vec4b* out = result.ptr<cv::Vec4b>(y);
      for (int x = 0; x < layer.cols; ++x) {
        for (int c = 0; c < 4; ++c) out[x][c] = cv::saturate_cast<uchar>(top[x][c] + under[x][c] * (255 - top[x][3]) / 255);
      }
    }
  });
  return result;
}

}  // namespace

Page::Page() : canvas_(std::make_unique<Board>()) {}
Page::~Page() = default;

cv::Mat Page::draw(const Script& script, const Step& step, float progress, const std::string& notice, cv::Size pixels) {
  Board& canvas = *canvas_;
  const Slide& slide = script.slides.at(step.slide);
  const cv::Rect2f divider(0, kPresenterArea.height, kPageWidth, kDividerHeight);
  const cv::Rect2f bar((kPageWidth - kInviteWidth) / 2, kBarTop, kInviteWidth * std::clamp(progress, 0.0f, 1.0f), kBarHeight);
  const cv::Mat light = canvas.paint(pixels, [&] {
    canvas.fill(divider, kAccent);
    canvas.fill(bar, kAccent, kBarHeight / 2);
    canvas.badge(script.badge, kAccent);
    canvas.badge(script.badge, kAccent);
  });
  const cv::Mat layer = canvas.paint(pixels, [&] {
    canvas.badge(script.badge, kText);
    if (!notice.empty()) canvas.pill(notice, 32, kPresenterArea.height - 24, 28);
    canvas.fill(divider, kAccent);
    canvas.text(script.series, 30, DWRITE_FONT_WEIGHT_NORMAL, kDim, kMargin, kSeriesTop, kContent, true);
    const float card_bottom = canvas.card(slide);
    const float invite_top = canvas.invite(script.invite);
    if (!slide.captions.empty()) canvas.caption(slide.captions.at(step.caption), card_bottom + 24, invite_top - 24);
    canvas.fill({(kPageWidth - kInviteWidth) / 2, kBarTop, kInviteWidth, kBarHeight}, kTrack, kBarHeight / 2);
    canvas.fill(bar, kAccent, kBarHeight / 2);
  });
  const cv::Mat back = canvas.paint(pixels, [&] { canvas.background(); });
  return over(over(layer, glow(light, kGlow * pixels.width / kPageWidth)), back);
}

cv::Mat Page::draw_notice(const std::string& notice, cv::Size pixels) {
  const float bottom = kPageWidth * static_cast<float>(pixels.height) / static_cast<float>(pixels.width);
  return canvas_->paint(pixels, [&] {
    if (!notice.empty()) canvas_->pill(notice, 32, bottom - 28, 28);
  });
}

}  // namespace cloneface
