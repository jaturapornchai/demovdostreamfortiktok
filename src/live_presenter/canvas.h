#pragma once

#include <d2d1.h>
#include <dwrite.h>
#include <wincodec.h>
#include <wrl/client.h>

#include <functional>
#include <opencv2/core.hpp>
#include <string>

namespace cloneface {

// หน้าจอแนวตั้ง 9:16 หน่วยของการจัดวางคือ 1080 x 1920
inline constexpr float kPageWidth = 1080, kPageHeight = 1920;

const D2D1_COLOR_F kText{1, 1, 1, 1};

// พื้นที่ 9:16 กลางหน้าต่าง เป็นพิกเซล
cv::Rect2f page_area(cv::Size window);

void require_drawing(HRESULT result, const char* what);

// กระดานวาดหนึ่งชั้นด้วย Direct2D พิกัดเป็นหน่วยของหน้า
class Canvas {
 public:
  using Text = Microsoft::WRL::ComPtr<IDWriteTextLayout>;

  Canvas();

  // ผลเป็น BGRA ที่คูณ alpha แล้ว วาดได้เฉพาะภายใน content
  cv::Mat paint(cv::Size pixels, const std::function<void()>& content);

  void fill(const cv::Rect2f& area, const D2D1_COLOR_F& color, float radius = 0);
  void outline(const cv::Rect2f& area, const D2D1_COLOR_F& color, float radius, float width);
  // ไล่สีจากบนลงล่าง
  void shade(const cv::Rect2f& area, const D2D1_COLOR_F& top, const D2D1_COLOR_F& bottom);
  // bgr ขนาดเท่าไรก็ได้ เต็มพื้นที่มุมมน
  void picture(const cv::Mat& bgr, const cv::Rect2f& area, float radius);

  // content วาดได้เฉพาะใน area
  void clip(const cv::Rect2f& area, const std::function<void()>& content);

  // DirectWrite ตัดบรรทัดภาษาไทยตามคำให้
  Text layout(const std::string& text, float size, DWRITE_FONT_WEIGHT weight, float width, bool centered) const;
  static cv::Size2f size_of(IDWriteTextLayout* text);
  void draw(IDWriteTextLayout* text, float x, float y, const D2D1_COLOR_F& color);
  // วาดหนึ่งบล็อก คืนความสูง
  float text(const std::string& value, float size, DWRITE_FONT_WEIGHT weight, const D2D1_COLOR_F& color, float x, float y, float width, bool centered);
  // สัญลักษณ์จากฟอนต์ Segoe MDL2 Assets กึ่งกลางที่ middle
  void icon(wchar_t symbol, cv::Point2f middle, float size, const D2D1_COLOR_F& color);

 protected:
  Microsoft::WRL::ComPtr<ID2D1RenderTarget> target;
  Microsoft::WRL::ComPtr<ID2D1SolidColorBrush> brush;

 private:
  Microsoft::WRL::ComPtr<ID2D1Factory> direct2d_;
  Microsoft::WRL::ComPtr<IDWriteFactory> direct_write_;
  Microsoft::WRL::ComPtr<IWICImagingFactory> imaging_;
};

}  // namespace cloneface
