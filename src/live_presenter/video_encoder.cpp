#include "live_presenter/video_encoder.h"

#include <windows.h>

#include <codecapi.h>
#include <icodecapi.h>
#include <mfapi.h>
#include <mferror.h>
#include <mftransform.h>
#include <wrl/client.h>

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstring>
#include <format>
#include <opencv2/imgproc.hpp>
#include <optional>
#include <stdexcept>
#include <utility>

namespace cloneface {
namespace {

using Microsoft::WRL::ComPtr;

constexpr double kTicks = 1e7;            // หน่วยเวลาของ Media Foundation ต่อวินาที
constexpr int kKeyEvery = 10;             // วินาที นานๆ ครั้งพอ เพราะขอเพิ่มได้ และภาพเต็มใหญ่กว่าภาพอื่นหลายเท่า
constexpr std::size_t kMostWaiting = 3;   // ภาพ ค้างเกินนี้คือบีบไม่ทัน ทิ้งภาพเก่าก่อนเข้าตัวบีบไม่ทำให้ภาพอื่นเสีย
constexpr auto kPeek = std::chrono::milliseconds(1);  // ตัวบีบทำงานอยู่ ดูบ่อยๆ ว่าเสร็จหรือยัง

void require(HRESULT result, const char* what) {
  if (FAILED(result)) throw std::runtime_error(std::format("บีบวิดีโอไม่ได้: {} (0x{:08X})", what, static_cast<unsigned>(result)));
}

struct MediaFoundation {
  MediaFoundation() {
    require(CoInitializeEx(nullptr, COINIT_MULTITHREADED), "COM");
    if (const HRESULT started = MFStartup(MF_VERSION, MFSTARTUP_LITE); FAILED(started)) {
      CoUninitialize();
      require(started, "Media Foundation");
    }
  }
  ~MediaFoundation() {
    MFShutdown();
    CoUninitialize();
  }
  MediaFoundation& operator=(const MediaFoundation&) = delete;
};

ComPtr<IMFTransform> find_encoder() {
  const MFT_REGISTER_TYPE_INFO in{MFMediaType_Video, MFVideoFormat_NV12}, out{MFMediaType_Video, MFVideoFormat_H264};
  IMFActivate** found = nullptr;
  UINT32 count = 0;
  require(MFTEnumEx(MFT_CATEGORY_VIDEO_ENCODER, MFT_ENUM_FLAG_HARDWARE | MFT_ENUM_FLAG_SORTANDFILTER, &in, &out, &found, &count), "หาตัวบีบบนการ์ดจอ");
  ComPtr<IMFTransform> encoder;
  for (UINT32 i = 0; i < count; ++i) {
    if (!encoder) found[i]->ActivateObject(IID_PPV_ARGS(&encoder));
    found[i]->Release();
  }
  CoTaskMemFree(found);
  if (!encoder) throw std::runtime_error("การ์ดจอเครื่องนี้ไม่มีตัวบีบวิดีโอ H.264");
  return encoder;
}

ComPtr<IMFMediaType> media_type(const GUID& coding, const VideoEncoder::Format& format) {
  ComPtr<IMFMediaType> type;
  require(MFCreateMediaType(&type), "ชนิดวิดีโอ");
  type->SetGUID(MF_MT_MAJOR_TYPE, MFMediaType_Video);
  type->SetGUID(MF_MT_SUBTYPE, coding);
  type->SetUINT32(MF_MT_INTERLACE_MODE, MFVideoInterlace_Progressive);
  // สีแบบเดียวกับที่ cv::cvtColor แปลงให้ และที่ web/lib/player.ts บอกตัวถอดรหัส
  type->SetUINT32(MF_MT_YUV_MATRIX, MFVideoTransferMatrix_BT601);
  type->SetUINT32(MF_MT_VIDEO_NOMINAL_RANGE, MFNominalRange_16_235);
  MFSetAttributeSize(type.Get(), MF_MT_FRAME_SIZE, static_cast<UINT32>(format.size.width), static_cast<UINT32>(format.size.height));
  MFSetAttributeRatio(type.Get(), MF_MT_FRAME_RATE, static_cast<UINT32>(format.rate), 1);
  MFSetAttributeRatio(type.Get(), MF_MT_PIXEL_ASPECT_RATIO, 1, 1);
  return type;
}

// ตัวบีบหนึ่งตัว รับภาพเข้าและส่งวิดีโอออกเมื่อมันบอกว่าพร้อม
class Encoder {
 public:
  explicit Encoder(const VideoEncoder::Format& format) : format_(format), encoder_(find_encoder()) {
    ComPtr<IMFAttributes> attributes;
    require(encoder_->GetAttributes(&attributes), "ค่าของตัวบีบ");
    require(attributes->SetUINT32(MF_TRANSFORM_ASYNC_UNLOCK, TRUE), "เปิดตัวบีบ");
    require(encoder_.As(&events_), "สัญญาณของตัวบีบ");
    require(encoder_.As(&settings_), "ค่าของตัวบีบ");
    const auto bits = static_cast<ULONG>(format.megabits) * 1'000'000;
    set(CODECAPI_AVEncCommonRateControlMode, static_cast<ULONG>(eAVEncCommonRateControlMode_CBR), "วิธีคุมขนาด");
    set(CODECAPI_AVEncCommonMeanBitRate, bits, "ขนาดต่อวินาที");
    set(CODECAPI_AVEncMPVGOPSize, static_cast<ULONG>(format.rate * kKeyEvery), "ระยะห่างของภาพเต็ม");
    VARIANT fast{};
    fast.vt = VT_BOOL;
    fast.boolVal = VARIANT_TRUE;
    require(settings_->SetValue(&CODECAPI_AVLowLatencyMode, &fast), "โหมดเร็ว");

    const ComPtr<IMFMediaType> out = media_type(MFVideoFormat_H264, format), in = media_type(MFVideoFormat_NV12, format);
    out->SetUINT32(MF_MT_AVG_BITRATE, bits);
    out->SetUINT32(MF_MT_MPEG2_PROFILE, eAVEncH264VProfile_High);
    in->SetUINT32(MF_MT_DEFAULT_STRIDE, static_cast<UINT32>(format.size.width));
    require(encoder_->SetOutputType(0, out.Get(), 0), "ชนิดวิดีโอขาออก");
    require(encoder_->SetInputType(0, in.Get(), 0), "ชนิดภาพขาเข้า");
    require(encoder_->ProcessMessage(MFT_MESSAGE_NOTIFY_BEGIN_STREAMING, 0), "เริ่มบีบ");
    require(encoder_->ProcessMessage(MFT_MESSAGE_NOTIFY_START_OF_STREAM, 0), "เริ่มบีบ");
  }
  ~Encoder() { encoder_->ProcessMessage(MFT_MESSAGE_NOTIFY_END_STREAMING, 0); }
  Encoder& operator=(const Encoder&) = delete;

  bool wants_picture() const { return wanted_ > 0; }
  bool busy() const { return inside_ > 0; }

  // ภาพที่บีบเสร็จแล้ว ว่างคือยังไม่มี
  std::optional<VideoEncoder::Picture> finished() {
    for (;;) {
      ComPtr<IMFMediaEvent> event;
      const HRESULT result = events_->GetEvent(MF_EVENT_FLAG_NO_WAIT, &event);
      if (result == MF_E_NO_EVENTS_AVAILABLE) return std::nullopt;
      require(result, "สัญญาณของตัวบีบ");
      MediaEventType type = MEUnknown;
      HRESULT status = S_OK;
      event->GetType(&type);
      event->GetStatus(&status);
      require(status, "ตัวบีบหยุดทำงาน");
      if (type == METransformNeedInput) ++wanted_;
      if (type == METransformHaveOutput) {
        if (std::optional<VideoEncoder::Picture> picture = take()) return picture;
      }
    }
  }

  void add(const cv::Mat& picture, double when, bool key) {
    const cv::Size size = format_.size;
    const DWORD bytes = static_cast<DWORD>(size.area() * 3 / 2);
    ComPtr<IMFMediaBuffer> buffer;
    require(MFCreateMemoryBuffer(bytes, &buffer), "ที่พักภาพ");
    BYTE* data = nullptr;
    require(buffer->Lock(&data, nullptr, nullptr), "ที่พักภาพ");
    cv::cvtColor(picture, planes_, cv::COLOR_BGR2YUV_I420);
    const cv::Size half = size / 2;
    std::memcpy(data, planes_.data, static_cast<std::size_t>(size.area()));
    const cv::Mat blue(half, CV_8U, planes_.data + size.area()), red(half, CV_8U, blue.data + half.area());
    cv::Mat mixed(half, CV_8UC2, data + size.area());
    cv::merge(std::vector<cv::Mat>{blue, red}, mixed);
    buffer->Unlock();
    buffer->SetCurrentLength(bytes);

    ComPtr<IMFSample> sample;
    require(MFCreateSample(&sample), "ภาพขาเข้า");
    sample->AddBuffer(buffer.Get());
    sample->SetSampleTime(std::llround(when * kTicks));
    sample->SetSampleDuration(std::llround(kTicks / format_.rate));
    if (key) set(CODECAPI_AVEncVideoForceKeyFrame, 1, "ขอภาพเต็ม");
    require(encoder_->ProcessInput(0, sample.Get(), 0), "ส่งภาพเข้า");
    --wanted_;
    ++inside_;
  }

 private:
  void set(const GUID& name, ULONG value, const char* what) {
    VARIANT variant{};
    variant.vt = VT_UI4;
    variant.ulVal = value;
    require(settings_->SetValue(&name, &variant), what);
  }

  std::optional<VideoEncoder::Picture> take() {
    MFT_OUTPUT_DATA_BUFFER output{};  // ตัวบีบบนการ์ดจอเตรียมที่พักให้เอง
    DWORD status = 0;
    const HRESULT result = encoder_->ProcessOutput(0, 1, &output, &status);
    ComPtr<IMFSample> sample;
    sample.Attach(output.pSample);
    if (output.pEvents != nullptr) output.pEvents->Release();
    if (result == MF_E_TRANSFORM_STREAM_CHANGE) {
      ComPtr<IMFMediaType> type;
      require(encoder_->GetOutputAvailableType(0, 0, &type), "ชนิดวิดีโอขาออก");
      require(encoder_->SetOutputType(0, type.Get(), 0), "ชนิดวิดีโอขาออก");
      return std::nullopt;
    }
    require(result, "รับวิดีโอออก");
    --inside_;
    LONGLONG when = 0;
    sample->GetSampleTime(&when);
    VideoEncoder::Picture picture{static_cast<double>(when) / kTicks, MFGetAttributeUINT32(sample.Get(), MFSampleExtension_CleanPoint, FALSE) != FALSE, {}};
    ComPtr<IMFMediaBuffer> buffer;
    require(sample->ConvertToContiguousBuffer(&buffer), "รับวิดีโอออก");
    BYTE* data = nullptr;
    DWORD length = 0;
    require(buffer->Lock(&data, nullptr, &length), "รับวิดีโอออก");
    if (picture.key) picture.bytes = opening(data, length);
    picture.bytes.insert(picture.bytes.end(), data, data + length);
    buffer->Unlock();
    return picture;
  }

  // ค่าตั้งต้นของวิดีโอที่ต้องนำหน้าภาพเต็ม ว่างคือตัวบีบใส่มาให้แล้ว
  std::vector<std::uint8_t> opening(const BYTE* data, DWORD length) const {
    constexpr BYTE kStart[] = {0, 0, 1}, kSettings = 7;  // ชนิด SPS
    const BYTE* end = data + std::min<DWORD>(length, 64);
    for (const BYTE* at = data; (at = std::search(at, end, kStart, kStart + 3)) + 3 < end; at += 3) {
      if ((at[3] & 0x1F) == kSettings) return {};
    }
    ComPtr<IMFMediaType> type;
    require(encoder_->GetOutputCurrentType(0, &type), "ค่าตั้งต้นของวิดีโอ");
    UINT32 size = 0;
    require(type->GetBlobSize(MF_MT_MPEG_SEQUENCE_HEADER, &size), "ค่าตั้งต้นของวิดีโอ");
    std::vector<std::uint8_t> bytes(size);
    require(type->GetBlob(MF_MT_MPEG_SEQUENCE_HEADER, bytes.data(), size, nullptr), "ค่าตั้งต้นของวิดีโอ");
    return bytes;
  }

  const VideoEncoder::Format format_;
  const ComPtr<IMFTransform> encoder_;
  ComPtr<IMFMediaEventGenerator> events_;
  ComPtr<ICodecAPI> settings_;
  cv::Mat planes_;
  int wanted_ = 0, inside_ = 0;  // ภาพที่ตัวบีบขอ และภาพที่ยังไม่ออกมา
};

}  // namespace

VideoEncoder::VideoEncoder(Format format, Receive receive)
    : format_(format), receive_(std::move(receive)), thread_([this](std::stop_token stop) {
        try {
          run(stop);
        } catch (...) {
          const std::scoped_lock lock(mutex_);
          failure_ = std::current_exception();
        }
      }) {}

void VideoEncoder::encode(cv::Mat picture, double when, bool key) {
  {
    const std::scoped_lock lock(mutex_);
    if (waiting_.size() >= kMostWaiting) {
      key |= waiting_.front().key;
      waiting_.pop_front();
    }
    waiting_.push_back({std::move(picture), when, key});
  }
  changed_.notify_all();
}

void VideoEncoder::check() const {
  const std::scoped_lock lock(mutex_);
  if (failure_) std::rethrow_exception(failure_);
}

void VideoEncoder::run(std::stop_token stop) {
  const MediaFoundation media;
  Encoder encoder(format_);
  while (!stop.stop_requested()) {
    while (std::optional<Picture> picture = encoder.finished()) receive_(std::move(*picture));
    std::optional<Waiting> next;
    {
      std::unique_lock lock(mutex_);
      const auto ready = [&] { return encoder.wants_picture() && !waiting_.empty(); };
      if (encoder.wants_picture() && !encoder.busy()) changed_.wait(lock, stop, ready);
      else changed_.wait_for(lock, stop, kPeek, ready);
      if (stop.stop_requested()) return;
      if (ready()) {
        next = std::move(waiting_.front());
        waiting_.pop_front();
      }
    }
    if (next) encoder.add(next->picture, next->when, next->key);
  }
}

}  // namespace cloneface
