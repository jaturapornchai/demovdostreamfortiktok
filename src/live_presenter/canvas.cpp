#include "live_presenter/canvas.h"

#include <algorithm>
#include <opencv2/imgproc.hpp>
#include <stdexcept>

#include "core/text.h"

namespace cloneface {
namespace {

using Microsoft::WRL::ComPtr;

constexpr wchar_t kFont[] = L"Leelawadee UI", kSymbols[] = L"Segoe MDL2 Assets";

D2D1_RECT_F to_rect(const cv::Rect2f& area) { return {area.x, area.y, area.x + area.width, area.y + area.height}; }

}  // namespace

void require_drawing(HRESULT result, const char* what) {
  if (FAILED(result)) throw std::runtime_error(std::string("วาดหน้าจอไม่ได้: ") + what);
}

cv::Rect2f page_area(cv::Size window) {
  const cv::Size2f room = window;
  const float scale = std::min(room.width / kPageWidth, room.height / kPageHeight);
  const cv::Size2f size(scale * kPageWidth, scale * kPageHeight);
  return {(room.width - size.width) / 2, (room.height - size.height) / 2, size.width, size.height};
}

Canvas::Canvas() {
  // ห้องของ COM อาจถูกตั้งแบบอื่นไว้แล้วโดยไลบรารีอื่น ซึ่งใช้ได้เหมือนกัน
  CoInitializeEx(nullptr, COINIT_MULTITHREADED);
  require_drawing(D2D1CreateFactory(D2D1_FACTORY_TYPE_SINGLE_THREADED, direct2d_.GetAddressOf()), "Direct2D");
  require_drawing(DWriteCreateFactory(DWRITE_FACTORY_TYPE_SHARED, __uuidof(IDWriteFactory), reinterpret_cast<IUnknown**>(direct_write_.GetAddressOf())), "DirectWrite");
  require_drawing(CoCreateInstance(CLSID_WICImagingFactory, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&imaging_)), "WIC");
}

cv::Mat Canvas::paint(cv::Size pixels, const std::function<void()>& content) {
  ComPtr<IWICBitmap> bitmap;
  require_drawing(imaging_->CreateBitmap(static_cast<UINT>(pixels.width), static_cast<UINT>(pixels.height), GUID_WICPixelFormat32bppPBGRA, WICBitmapCacheOnLoad, &bitmap), "ภาพว่าง");
  const D2D1_RENDER_TARGET_PROPERTIES properties = D2D1::RenderTargetProperties(
      D2D1_RENDER_TARGET_TYPE_DEFAULT, D2D1::PixelFormat(DXGI_FORMAT_B8G8R8A8_UNORM, D2D1_ALPHA_MODE_PREMULTIPLIED), 96, 96);
  require_drawing(direct2d_->CreateWicBitmapRenderTarget(bitmap.Get(), properties, &target), "พื้นที่วาด");
  require_drawing(target->CreateSolidColorBrush(kText, &brush), "สี");
  target->SetTextAntialiasMode(D2D1_TEXT_ANTIALIAS_MODE_GRAYSCALE);
  target->BeginDraw();
  target->Clear(D2D1_COLOR_F{0, 0, 0, 0});
  const float scale = static_cast<float>(pixels.width) / kPageWidth;
  target->SetTransform(D2D1::Matrix3x2F::Scale(scale, scale));
  content();
  require_drawing(target->EndDraw(), "ภาพ");
  cv::Mat result(pixels, CV_8UC4);
  require_drawing(bitmap->CopyPixels(nullptr, static_cast<UINT>(result.step), static_cast<UINT>(result.total() * 4), result.data), "อ่านภาพ");
  return result;
}

void Canvas::fill(const cv::Rect2f& area, const D2D1_COLOR_F& color, float radius) {
  brush->SetColor(color);
  target->FillRoundedRectangle({to_rect(area), radius, radius}, brush.Get());
}

void Canvas::outline(const cv::Rect2f& area, const D2D1_COLOR_F& color, float radius, float width) {
  brush->SetColor(color);
  target->DrawRoundedRectangle({to_rect(area), radius, radius}, brush.Get(), width);
}

void Canvas::shade(const cv::Rect2f& area, const D2D1_COLOR_F& top, const D2D1_COLOR_F& bottom) {
  const D2D1_GRADIENT_STOP stops[] = {{0, top}, {1, bottom}};
  ComPtr<ID2D1GradientStopCollection> collection;
  ComPtr<ID2D1LinearGradientBrush> gradient;
  require_drawing(target->CreateGradientStopCollection(stops, 2, &collection), "สีพื้น");
  require_drawing(target->CreateLinearGradientBrush({{0, area.y}, {0, area.y + area.height}}, collection.Get(), &gradient), "สีพื้น");
  target->FillRectangle(to_rect(area), gradient.Get());
}

void Canvas::picture(const cv::Mat& bgr, const cv::Rect2f& area, float radius) {
  D2D1_MATRIX_3X2_F page;
  target->GetTransform(&page);
  // ย่อให้พอดีก่อน Direct2D ย่อภาพใหญ่แล้วเป็นรอยหยัก
  const cv::Size size(cvRound(area.width * page._11), cvRound(area.height * page._11));
  cv::Mat small;
  cv::resize(bgr, small, size, 0, 0, cv::INTER_AREA);
  cv::cvtColor(small, small, cv::COLOR_BGR2BGRA);
  ComPtr<ID2D1Bitmap> bitmap;
  const D2D1_BITMAP_PROPERTIES properties = D2D1::BitmapProperties(D2D1::PixelFormat(DXGI_FORMAT_B8G8R8A8_UNORM, D2D1_ALPHA_MODE_PREMULTIPLIED));
  require_drawing(target->CreateBitmap({static_cast<UINT32>(size.width), static_cast<UINT32>(size.height)}, small.data, static_cast<UINT32>(small.step), properties, &bitmap), "ภาพสินค้า");
  ComPtr<ID2D1BitmapBrush> paper;
  const float scale = area.width / static_cast<float>(size.width);
  require_drawing(target->CreateBitmapBrush(bitmap.Get(), D2D1::BitmapBrushProperties(), D2D1::BrushProperties(1, D2D1::Matrix3x2F::Scale(scale, scale) * D2D1::Matrix3x2F::Translation(area.x, area.y)), &paper), "ภาพสินค้า");
  target->FillRoundedRectangle({to_rect(area), radius, radius}, paper.Get());
}

void Canvas::clip(const cv::Rect2f& area, const std::function<void()>& content) {
  target->PushAxisAlignedClip(to_rect(area), D2D1_ANTIALIAS_MODE_PER_PRIMITIVE);
  content();
  target->PopAxisAlignedClip();
}

Canvas::Text Canvas::layout(const std::string& text, float size, DWRITE_FONT_WEIGHT weight, float width, bool centered) const {
  ComPtr<IDWriteTextFormat> format;
  require_drawing(direct_write_->CreateTextFormat(kFont, nullptr, weight, DWRITE_FONT_STYLE_NORMAL, DWRITE_FONT_STRETCH_NORMAL, size, L"th-TH", &format), "ฟอนต์");
  format->SetTextAlignment(centered ? DWRITE_TEXT_ALIGNMENT_CENTER : DWRITE_TEXT_ALIGNMENT_LEADING);
  format->SetLineSpacing(DWRITE_LINE_SPACING_METHOD_UNIFORM, 1.42f * size, 1.08f * size);  // เผื่อสระบนล่างและวรรณยุกต์
  const std::wstring value = wide(text);
  Text result;
  require_drawing(direct_write_->CreateTextLayout(value.c_str(), static_cast<UINT32>(value.size()), format.Get(), width, 10000, &result), "ข้อความ");
  return result;
}

cv::Size2f Canvas::size_of(IDWriteTextLayout* text) {
  DWRITE_TEXT_METRICS metrics;
  require_drawing(text->GetMetrics(&metrics), "ขนาดข้อความ");
  return {metrics.width, metrics.height};
}

void Canvas::draw(IDWriteTextLayout* text, float x, float y, const D2D1_COLOR_F& color) {
  brush->SetColor(color);
  target->DrawTextLayout({x, y}, text, brush.Get(), D2D1_DRAW_TEXT_OPTIONS_ENABLE_COLOR_FONT);
}

float Canvas::text(const std::string& value, float size, DWRITE_FONT_WEIGHT weight, const D2D1_COLOR_F& color, float x, float y, float width, bool centered) {
  const Text block = layout(value, size, weight, width, centered);
  draw(block.Get(), x, y, color);
  return size_of(block.Get()).height;
}

void Canvas::icon(wchar_t symbol, cv::Point2f middle, float size, const D2D1_COLOR_F& color) {
  ComPtr<IDWriteTextFormat> format;
  require_drawing(direct_write_->CreateTextFormat(kSymbols, nullptr, DWRITE_FONT_WEIGHT_NORMAL, DWRITE_FONT_STYLE_NORMAL, DWRITE_FONT_STRETCH_NORMAL, size, L"", &format), "ฟอนต์");
  format->SetTextAlignment(DWRITE_TEXT_ALIGNMENT_CENTER);
  format->SetParagraphAlignment(DWRITE_PARAGRAPH_ALIGNMENT_CENTER);
  brush->SetColor(color);
  target->DrawText(&symbol, 1, format.Get(), {middle.x - size, middle.y - size, middle.x + size, middle.y + size}, brush.Get());
}

}  // namespace cloneface
