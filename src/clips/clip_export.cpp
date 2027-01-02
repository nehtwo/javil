#include "clips/clip_export.h"

#include <codecapi.h>
#include <mfapi.h>
#include <mferror.h>
#include <mfidl.h>
#include <mfreadwrite.h>
#include <wrl/client.h>

#include <algorithm>
#include <cmath>
#include <cstring>

#include "clips/clip_reader.h"
#include "clips/clip_tracks.h"
#include "core/audio_mix.h"
#include "core/clip_edit.h"
#include "core/clip_play.h"
#include "core/moments.h"
#include "core/track_names.h"

using Microsoft::WRL::ComPtr;

namespace javil {
namespace {

constexpr int64_t kNear = kHns / 10000;  // times are rounded: a picture that ends this close to the start is over
constexpr int kKeySeconds = 2;
constexpr int64_t kLongPicture = kHns / 4;  // a picture shown longer than this is a pause

#define TRY(x)                        \
  do {                                \
    const HRESULT hr_ = (x);          \
    if (FAILED(hr_)) return hr_;      \
  } while (0)

// The writer's own converter would space the pictures evenly: told to leave their times alone.
void keep_times(IMFSinkWriter* writer, DWORD stream) {
  ComPtr<IMFSinkWriterEx> ex;
  if (FAILED(writer->QueryInterface(IID_PPV_ARGS(&ex)))) return;
  ComPtr<IMFTransform> step;
  for (DWORD i = 0; SUCCEEDED(ex->GetTransformForStream(stream, i, nullptr, &step)); ++i) {
    ComPtr<IMFAttributes> a;
    if (SUCCEEDED(step->GetAttributes(&a))) a->SetUINT32(MF_XVP_DISABLE_FRC, TRUE);
    step.Reset();
  }
}

// Crops and scales pictures.
class Scaler {
 public:
  HRESULT open(IMFDXGIDeviceManager* manager, IMFMediaType* in, RectI part, Size size, ComPtr<IMFMediaType>& out) {
    TRY(CoCreateInstance(CLSID_VideoProcessorMFT, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&mft_)));
    ComPtr<IMFAttributes> how;
    if (SUCCEEDED(mft_->GetAttributes(&how))) how->SetUINT32(MF_XVP_DISABLE_FRC, TRUE);  // pictures keep their times
    if (manager) TRY(mft_->ProcessMessage(MFT_MESSAGE_SET_D3D_MANAGER, ULONG_PTR(manager)));
    TRY(mft_->SetInputType(0, in, 0));
    TRY(MFCreateMediaType(&out));
    TRY(in->CopyAllItems(out.Get()));
    for (const GUID& g : {MF_MT_DEFAULT_STRIDE, MF_MT_SAMPLE_SIZE, MF_MT_MINIMUM_DISPLAY_APERTURE, MF_MT_GEOMETRIC_APERTURE,
                          MF_MT_PAN_SCAN_APERTURE, MF_MT_PAN_SCAN_ENABLED})
      out->DeleteItem(g);
    MFSetAttributeSize(out.Get(), MF_MT_FRAME_SIZE, UINT32(size.w), UINT32(size.h));
    MFSetAttributeRatio(out.Get(), MF_MT_PIXEL_ASPECT_RATIO, 1, 1);
    TRY(mft_->SetOutputType(0, out.Get(), 0));
    ComPtr<IMFVideoProcessorControl> c;
    TRY(mft_.As(&c));
    RECT src{part.l, part.t, part.r, part.b}, dst{0, 0, size.w, size.h};
    TRY(c->SetSourceRectangle(&src));
    TRY(c->SetDestinationRectangle(&dst));
    MFT_OUTPUT_STREAM_INFO info{};
    TRY(mft_->GetOutputStreamInfo(0, &info));
    gives_ = (info.dwFlags & (MFT_OUTPUT_STREAM_PROVIDES_SAMPLES | MFT_OUTPUT_STREAM_CAN_PROVIDE_SAMPLES)) != 0;
    size_ = size;
    return mft_->ProcessMessage(MFT_MESSAGE_NOTIFY_BEGIN_STREAMING, 0);
  }
  HRESULT run(IMFSample* in, ComPtr<IMFSample>& out) {
    TRY(mft_->ProcessInput(0, in, 0));
    MFT_OUTPUT_DATA_BUFFER o{};
    ComPtr<IMFSample> own;
    if (!gives_) {
      ComPtr<IMFMediaBuffer> buf;
      TRY(MFCreate2DMediaBuffer(DWORD(size_.w), DWORD(size_.h), MFVideoFormat_NV12.Data1, FALSE, &buf));
      TRY(MFCreateSample(&own));
      TRY(own->AddBuffer(buf.Get()));
      o.pSample = own.Get();
    }
    DWORD status = 0;
    const HRESULT hr = mft_->ProcessOutput(0, 1, &o, &status);
    if (o.pEvents) o.pEvents->Release();
    if (gives_) own.Attach(o.pSample);
    if (FAILED(hr)) return hr;
    out = std::move(own);
    return out ? S_OK : E_UNEXPECTED;
  }

 private:
  ComPtr<IMFTransform> mft_;
  bool gives_ = false;
  Size size_{};
};

HRESULT sound_type(const GUID& kind, int bps, ComPtr<IMFMediaType>& t) {
  TRY(MFCreateMediaType(&t));
  t->SetGUID(MF_MT_MAJOR_TYPE, MFMediaType_Audio);
  t->SetGUID(MF_MT_SUBTYPE, kind);
  t->SetUINT32(MF_MT_AUDIO_SAMPLES_PER_SECOND, UINT32(kClipRate));
  t->SetUINT32(MF_MT_AUDIO_NUM_CHANNELS, 2);
  t->SetUINT32(MF_MT_AUDIO_BITS_PER_SAMPLE, 16);
  if (bps) return t->SetUINT32(MF_MT_AUDIO_AVG_BYTES_PER_SECOND, UINT32(bps / 8));
  t->SetUINT32(MF_MT_AUDIO_BLOCK_ALIGNMENT, 4);
  return t->SetUINT32(MF_MT_AUDIO_AVG_BYTES_PER_SECOND, UINT32(kClipRate) * 4);
}

// The part of a decoded picture that is meant to be seen.
RectI seen_part(IMFMediaType* t, int w, int h) {
  MFVideoArea a{};
  UINT32 got = 0;
  if (SUCCEEDED(t->GetBlob(MF_MT_MINIMUM_DISPLAY_APERTURE, reinterpret_cast<UINT8*>(&a), sizeof a, &got)) && got == sizeof a) {
    const RectI r{a.OffsetX.value, a.OffsetY.value, a.OffsetX.value + int(a.Area.cx), a.OffsetY.value + int(a.Area.cy)};
    if (r.l >= 0 && r.t >= 0 && r.r <= w && r.b <= h && r.w() > 1 && r.h() > 1) return r;
  }
  return {0, 0, w, h};
}

// Where part of a whole lies when the whole is `to` instead of `from` long, on even pixels.
int moved(int v, int from, int to) { return from == to ? v : int(std::lround(double(v) * to / from / 2)) * 2; }

class Job {
 public:
  Job(const std::wstring& from, const std::wstring& to, const ClipEdit& e, const std::function<void(int)>& progress,
      const std::function<bool()>& stop)
      : from_(from), to_(to), e_(e), progress_(progress), stop_(stop) {}

  HRESULT run(const ClipDevice& device, bool hardware) {
    TRY(pictures_.open_frames(from_, device.manager.Get()));
    // Only the first picture tells how the decoder lays them out: it may add rows and columns, 1088 for 1080.
    ComPtr<IMFSample> one;
    int64_t at = 0;
    TRY(pictures_.next_frame(one, at));
    one.Reset();
    TRY(pictures_.seek(0));
    start_ = e_.from_ms * (kHns / 1000);
    end_ = e_.to_ms > 0 ? std::min(e_.to_ms * (kHns / 1000), pictures_.length()) : pictures_.length();
    if (end_ <= start_) return E_INVALIDARG;
    TRY(open_sound());
    TRY(open_writer(device, hardware));
    TRY(copy());
    TRY(writer_->Finalize());
    writer_.Reset();
    // Only names tell the tracks apart, but the clip is whole without them.
    if (plan_.count() > 1 && names_.size() == sounds_.sounds()) {
      std::vector<std::wstring> names{names_[0]};
      for (int k : plan_.after) names.push_back(names_[size_t(k)]);
      append_track_names(to_, names);
    }
    // start_ is now where the new clip really starts.
    append_moments(to_, moments_within(read_moments(from_), start_ / (kHns / 1000), end_ / (kHns / 1000)));
    return S_OK;
  }

 private:
  HRESULT open_sound() {
    const HRESULT hr = sounds_.open_sound(from_);
    if (hr == MF_E_INVALIDSTREAMNUMBER) return S_OK;  // none in the clip
    TRY(hr);
    plan_ = sound_plan(sounds_.sounds(), e_.on, e_.separate);
    names_ = read_track_names(from_);
    return S_OK;
  }

  HRESULT open_writer(const ClipDevice& device, bool hardware) {
    ComPtr<IMFAttributes> how;
    TRY(MFCreateAttributes(&how, 3));
    if (device.manager) how->SetUnknown(MF_SINK_WRITER_D3D_MANAGER, device.manager.Get());
    how->SetUINT32(MF_READWRITE_ENABLE_HARDWARE_TRANSFORMS, hardware);
    how->SetGUID(MF_TRANSCODE_CONTAINERTYPE, MFTranscodeContainerType_MPEG4);
    TRY(MFCreateSinkWriterFromURL(to_.c_str(), nullptr, how.Get(), &writer_));

    ComPtr<IMFMediaType> decoded, in, out;
    TRY(pictures_.frame_type(&decoded));
    UINT32 w = 0, h = 0, num = 0, den = 0;
    TRY(MFGetAttributeSize(decoded.Get(), MF_MT_FRAME_SIZE, &w, &h));
    const Size shown = pictures_.shown();
    RectI part = e_.crop.w() > 0 ? e_.crop : RectI{0, 0, shown.w, shown.h};
    const RectI seen = seen_part(decoded.Get(), int(w), int(h));
    part = {seen.l + moved(part.l, shown.w, seen.w()), seen.t + moved(part.t, shown.h, seen.h()),
            seen.l + moved(part.r, shown.w, seen.w()), seen.t + moved(part.b, shown.h, seen.h())};
    if (part.l < seen.l || part.t < seen.t || part.r > seen.r || part.b > seen.b || part.w() < 2 || part.h() < 2) return E_INVALIDARG;
    if (FAILED(MFGetAttributeRatio(decoded.Get(), MF_MT_FRAME_RATE, &num, &den)) || !num || !den) num = 30, den = 1;
    if (e_.fps > 0 && double(num) / den > e_.fps * 1.01) {
      num = UINT32(e_.fps), den = 1;
      every_ = kHns / e_.fps;
    }
    TRY(scaler_.open(device.manager.Get(), decoded.Get(), part, e_.size, in));
    MFSetAttributeRatio(in.Get(), MF_MT_FRAME_RATE, num, den);

    TRY(MFCreateMediaType(&out));
    out->SetGUID(MF_MT_MAJOR_TYPE, MFMediaType_Video);
    out->SetGUID(MF_MT_SUBTYPE, MFVideoFormat_H264);
    out->SetUINT32(MF_MT_INTERLACE_MODE, MFVideoInterlace_Progressive);
    MFSetAttributeSize(out.Get(), MF_MT_FRAME_SIZE, UINT32(e_.size.w), UINT32(e_.size.h));
    MFSetAttributeRatio(out.Get(), MF_MT_FRAME_RATE, num, den);
    MFSetAttributeRatio(out.Get(), MF_MT_PIXEL_ASPECT_RATIO, 1, 1);
    for (const GUID& g : {MF_MT_VIDEO_PRIMARIES, MF_MT_TRANSFER_FUNCTION, MF_MT_YUV_MATRIX, MF_MT_VIDEO_NOMINAL_RANGE})
      if (UINT32 v = 0; SUCCEEDED(in->GetUINT32(g, &v))) out->SetUINT32(g, v);
    out->SetUINT32(MF_MT_AVG_BITRATE, UINT32(std::clamp<int64_t>(e_.video_bps, 50'000, 200'000'000)));
    out->SetUINT32(MF_MT_MPEG2_PROFILE, eAVEncH264VProfile_High);
    TRY(writer_->AddStream(out.Get(), &video_));
    ComPtr<IMFAttributes> encoder;
    TRY(MFCreateAttributes(&encoder, 4));
    // With B pictures the processor's encoder is a picture late against the sound.
    encoder->SetUINT32(CODECAPI_AVEncMPVDefaultBPictureCount, 0);
    encoder->SetUINT32(CODECAPI_AVEncMPVGOPSize, std::max<UINT32>(1, (num * kKeySeconds + den / 2) / den));
    if (e_.strict) encoder->SetUINT32(CODECAPI_AVEncCommonRateControlMode, eAVEncCommonRateControlMode_CBR);
    TRY(writer_->SetInputMediaType(video_, in.Get(), encoder.Get()));
    keep_times(writer_.Get(), video_);
    for (int i = 0; i < plan_.count(); ++i) {
      ComPtr<IMFMediaType> aac, pcm;
      DWORD s = 0;
      TRY(sound_type(MFAudioFormat_AAC, e_.sound_bps, aac));
      TRY(sound_type(MFAudioFormat_PCM, 0, pcm));
      TRY(writer_->AddStream(aac.Get(), &s));
      TRY(writer_->SetInputMediaType(s, pcm.Get(), nullptr));
      heard_.push_back(s);
    }
    return writer_->BeginWriting();
  }

  HRESULT copy() {
    ClipTracks tracks(sounds_);
    bool begun = false;  // the sound
    if (start_ > 0) TRY(pictures_.seek(start_));
    // A picture is written once the next one says how long it was shown.
    ComPtr<IMFSample> held, next;
    int64_t held_at = 0, at = 0, first = -1, slot = -1;
    for (bool over = false; !over;) {
      if (stop_()) return E_ABORT;
      const HRESULT hr = pictures_.next_frame(next, at);
      TRY(hr);
      over = hr == S_FALSE || at >= end_ - kNear;
      if (!over && at <= start_ + kNear) {  // the one before it was over when the kept part starts
        held = std::move(next);
        held_at = first = at;
        continue;
      }
      if (!begun) {
        // The clip starts where its first picture does, up to a picture before the time asked for: a shorter first one
        // would put all others out of step.
        if (held) start_ = held_at = std::max(held_at, start_ - pictures_.frame_length());
        if (plan_.any) TRY(tracks.start(start_));
        begun = true;
      }
      if (!over && every_ && first >= 0) {  // fewer pictures: the first of each step
        const int64_t step = (at - first + kNear) / every_;
        if (step == std::max<int64_t>(slot, 0)) continue;
        slot = step;
      }
      if (!over && !held) {  // nothing was shown at the start
        held = std::move(next);
        held_at = at;
        first = at;
        continue;
      }
      if (!held) break;
      int64_t until = over ? end_ : at;
      // The sound can go on after the last picture, which then keeps its own length: a longer one is shown twice.
      if (LONGLONG own = 0; hr == S_FALSE && SUCCEEDED(held->GetSampleDuration(&own)) && own > 0)
        until = std::min(until, held_at + std::max<int64_t>(own, every_));
      ComPtr<IMFSample> made;
      TRY(scaler_.run(held.Get(), made));
      made->SetSampleTime(held_at - start_);
      made->SetSampleDuration(until - held_at);
      TRY(writer_->WriteSample(video_, made.Get()));
      pictured_ = held_at - start_;
      TRY(write(tracks, until - start_));
      held = std::move(next);
      held_at = at;
      tell(until - start_);
    }
    return write(tracks, end_ - start_);
  }

  // The sound up to `until`, a tenth of a second at most at a time. The writer holds a stream back until the others have
  // come as far, so where the pictures have a long pause, or are over, it is told that none comes: it would wait forever.
  HRESULT write(ClipTracks& tracks, int64_t until) {
    if (!plan_.any) return S_OK;
    const int64_t origin = frames_of(start_);
    while (tracks.at() - origin < frames_of(until)) {
      if (stop_()) return E_ABORT;
      const int64_t at = tracks.at() - origin;
      if (const int64_t t = at * kHns / kClipRate; t >= pictured_ + kLongPicture) TRY(writer_->SendStreamTick(video_, t));
      const size_t n = size_t(std::min<int64_t>(frames_of(until) - at, kClipRate / 10));
      TRY(tracks.take(n, run_));
      mixed_.resize(n * 2);
      mixer_.mix(run_, e_.on, n, mixed_.data());
      for (size_t i = 0; i < heard_.size(); ++i)
        TRY(put(heard_[i], i == 0 ? mixed_.data() : run_[size_t(plan_.after[i - 1])], n, at));
      tell((at + int64_t(n)) * kHns / kClipRate);
    }
    return S_OK;
  }

  void tell(int64_t until) { progress_(int(std::min<int64_t>(until * 1000 / (end_ - start_), 1000))); }

  HRESULT put(DWORD stream, const float* sound, size_t frames, int64_t at) {
    ComPtr<IMFMediaBuffer> buf;
    ComPtr<IMFSample> s;
    TRY(MFCreateMemoryBuffer(DWORD(frames * 4), &buf));
    BYTE* p = nullptr;
    TRY(buf->Lock(&p, nullptr, nullptr));
    for (size_t i = 0; i < frames * 2; ++i) {
      const int16_t v = pcm16(sound[i]);
      std::memcpy(p + i * 2, &v, 2);
    }
    buf->Unlock();
    buf->SetCurrentLength(DWORD(frames * 4));
    TRY(MFCreateSample(&s));
    TRY(s->AddBuffer(buf.Get()));
    auto hns = [](int64_t f) { return (f * kHns + kClipRate / 2) / kClipRate; };
    s->SetSampleTime(hns(at));
    s->SetSampleDuration(hns(at + int64_t(frames)) - hns(at));
    return writer_->WriteSample(stream, s.Get());
  }

  const std::wstring &from_, &to_;
  const ClipEdit& e_;
  const std::function<void(int)>& progress_;
  const std::function<bool()>& stop_;
  ClipSource pictures_, sounds_;
  Scaler scaler_;
  SoundPlan plan_;
  std::vector<std::wstring> names_;
  ComPtr<IMFSinkWriter> writer_;
  DWORD video_ = 0;
  std::vector<DWORD> heard_;
  int64_t start_ = 0, end_ = 0, every_ = 0;
  int64_t pictured_ = 0;  // where the last picture written begins in the new clip
  TrackMixer mixer_;
  std::vector<const float*> run_;
  std::vector<float> mixed_;
};

}  // namespace

ExportResult export_clip(const std::wstring& from, const std::wstring& to, const ClipEdit& e, bool allow_hardware,
                         const std::function<void(int)>& progress, const std::function<bool()>& stop) {
  ExportResult r;
  ClipDevice card;
  const bool have_card = allow_hardware && SUCCEEDED(make_clip_device(card));
  int told = -1;  // a second try does not go back
  const std::function<void(int)> forward = [&](int p) {
    if (p > told && progress) progress(told = p);
  };
  for (const bool hardware : {true, false}) {
    if (hardware && !have_card) continue;
    {
      Job job(from, to, e, forward, stop);
      r.hr = job.run(hardware ? card : ClipDevice{}, hardware);
    }
    r.hardware = hardware;
    if (SUCCEEDED(r.hr)) break;
    DeleteFileW(to.c_str());
    if (r.hr == E_ABORT || export_failure(r.hr) != ExportFailure::Other)
      break;  // the processor would not do better
    if (hardware) r.card = r.hr;
  }
  if (WIN32_FILE_ATTRIBUTE_DATA f{}; SUCCEEDED(r.hr) && GetFileAttributesExW(to.c_str(), GetFileExInfoStandard, &f))
    r.bytes = uint64_t(f.nFileSizeHigh) << 32 | f.nFileSizeLow;
  return r;
}

}  // namespace javil
