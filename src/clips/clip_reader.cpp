#include "clips/clip_reader.h"

#include <d3d11_4.h>
#include <mfapi.h>
#include <mferror.h>
#include <wrl/implements.h>

#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstring>
#include <mutex>

#include "core/moments.h"
#include "core/track_names.h"
#include "media/mf_start.h"

using Microsoft::WRL::ComPtr;

namespace javil {
namespace {

// A file as a read-only stream that locks nothing. Media Foundation's own file stream would keep others from renaming or
// deleting the clip.
class FileStream : public Microsoft::WRL::RuntimeClass<Microsoft::WRL::RuntimeClassFlags<Microsoft::WRL::ClassicCom>, IStream> {
 public:
  HRESULT RuntimeClassInitialize(const wchar_t* path) {
    file_ = CreateFileW(path, GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr, OPEN_EXISTING,
                        FILE_ATTRIBUTE_NORMAL, nullptr);
    LARGE_INTEGER size{};
    if (file_ == INVALID_HANDLE_VALUE || !GetFileSizeEx(file_, &size)) return HRESULT_FROM_WIN32(GetLastError());
    size_ = size.QuadPart;
    return S_OK;
  }
  ~FileStream() {
    if (file_ != INVALID_HANDLE_VALUE) CloseHandle(file_);
  }

  STDMETHODIMP Read(void* to, ULONG n, ULONG* got) override {
    std::lock_guard lock(mu_);
    OVERLAPPED at{};
    at.Offset = DWORD(uint64_t(pos_));
    at.OffsetHigh = DWORD(uint64_t(pos_) >> 32);
    DWORD read = 0;
    if (got) *got = 0;
    if (!ReadFile(file_, to, n, &read, &at) && GetLastError() != ERROR_HANDLE_EOF)
      return HRESULT_FROM_WIN32(GetLastError());
    pos_ += read;
    if (got) *got = read;
    return read == n ? S_OK : S_FALSE;
  }
  STDMETHODIMP Seek(LARGE_INTEGER by, DWORD from, ULARGE_INTEGER* now) override {
    std::lock_guard lock(mu_);
    const int64_t to = (from == STREAM_SEEK_SET ? 0 : from == STREAM_SEEK_CUR ? pos_ : size_) + by.QuadPart;
    if (to < 0) return STG_E_INVALIDFUNCTION;
    pos_ = to;
    if (now) now->QuadPart = uint64_t(pos_);
    return S_OK;
  }
  STDMETHODIMP Stat(STATSTG* s, DWORD) override {
    if (!s) return STG_E_INVALIDPOINTER;
    *s = {};
    s->type = STGTY_STREAM;
    s->cbSize.QuadPart = uint64_t(size_);
    return S_OK;
  }
  STDMETHODIMP Write(const void*, ULONG, ULONG*) override { return STG_E_ACCESSDENIED; }
  STDMETHODIMP SetSize(ULARGE_INTEGER) override { return STG_E_ACCESSDENIED; }
  STDMETHODIMP CopyTo(IStream*, ULARGE_INTEGER, ULARGE_INTEGER*, ULARGE_INTEGER*) override { return E_NOTIMPL; }
  STDMETHODIMP Commit(DWORD) override { return S_OK; }
  STDMETHODIMP Revert() override { return S_OK; }
  STDMETHODIMP LockRegion(ULARGE_INTEGER, ULARGE_INTEGER, DWORD) override { return STG_E_INVALIDFUNCTION; }
  STDMETHODIMP UnlockRegion(ULARGE_INTEGER, ULARGE_INTEGER, DWORD) override { return STG_E_INVALIDFUNCTION; }
  STDMETHODIMP Clone(IStream**) override { return E_NOTIMPL; }

 private:
  std::mutex mu_;
  HANDLE file_ = INVALID_HANDLE_VALUE;
  int64_t pos_ = 0, size_ = 0;
};

// Frame size with the pixels' own shape applied.
Size shown_size(IMFMediaType* t) {
  UINT32 w = 0, h = 0, px = 1, py = 1;
  if (FAILED(MFGetAttributeSize(t, MF_MT_FRAME_SIZE, &w, &h)) || !w || !h || w > 16384 || h > 16384) return {};
  if (FAILED(MFGetAttributeRatio(t, MF_MT_PIXEL_ASPECT_RATIO, &px, &py)) || !px || !py) px = py = 1;
  return {int(std::lround(double(w) * px / py)), int(h)};
}

HRESULT copy_picture(IMFSample* s, Size size, ClipFrame& out) {
  static std::atomic<uint64_t> pictures{0};
  ComPtr<IMFMediaBuffer> buf;
  HRESULT hr = s->GetBufferByIndex(0, &buf);
  if (FAILED(hr)) return hr;
  ComPtr<IMF2DBuffer> flat;
  if (FAILED(hr = buf.As(&flat))) return hr;
  BYTE* top = nullptr;
  LONG pitch = 0;
  if (FAILED(hr = flat->Lock2D(&top, &pitch))) return hr;
  out.w = size.w;
  out.h = size.h;
  out.px.resize(size_t(size.w) * size_t(size.h));
  for (int y = 0; y < size.h; ++y)
    std::memcpy(out.px.data() + size_t(y) * size_t(size.w), top + ptrdiff_t(pitch) * y, size_t(size.w) * 4);
  flat->Unlock2D();
  out.id = ++pictures;
  return S_OK;
}

HRESULT open_bytes(const std::wstring& path, ComPtr<IMFByteStream>& out) {
  HRESULT hr = mf_hold();
  if (FAILED(hr)) return hr;
  ComPtr<FileStream> file;
  if (FAILED(hr = Microsoft::WRL::MakeAndInitialize<FileStream>(&file, path.c_str()))) return hr;
  if (FAILED(hr = MFCreateMFByteStreamOnStream(file.Get(), &out))) return hr;
  ComPtr<IMFAttributes> kind;  // without a name to go by, the reader is told that it is an MP4
  if (SUCCEEDED(out.As(&kind))) kind->SetString(MF_BYTESTREAM_CONTENT_TYPE, L"video/mp4");
  return S_OK;
}

int64_t length_of(IMFSourceReader* reader) {
  PROPVARIANT v;
  PropVariantInit(&v);
  const HRESULT hr = reader->GetPresentationAttribute(DWORD(MF_SOURCE_READER_MEDIASOURCE), MF_PD_DURATION, &v);
  const int64_t hns = SUCCEEDED(hr) && v.vt == VT_UI8 ? int64_t(v.uhVal.QuadPart) : 0;
  PropVariantClear(&v);
  return hns;
}

// The scaler spreads the pictures evenly over the clip, at the average rate, unless told not to: where a clip lacks some,
// others would be left out or moved.
void keep_times(IMFSourceReader* reader, DWORD stream) {
  ComPtr<IMFSourceReaderEx> ex;
  if (FAILED(reader->QueryInterface(IID_PPV_ARGS(&ex)))) return;
  ComPtr<IMFTransform> step;
  for (DWORD i = 0; SUCCEEDED(ex->GetTransformForStream(stream, i, nullptr, &step)); ++i) {
    ComPtr<IMFAttributes> a;
    if (SUCCEEDED(step->GetAttributes(&a))) a->SetUINT32(MF_XVP_DISABLE_FRC, TRUE);
    step.Reset();
  }
}

}  // namespace

HRESULT make_clip_device(ClipDevice& out) {
  out = {};
  HRESULT hr = mf_hold();
  if (FAILED(hr)) return hr;
  ComPtr<ID3D11Device> d3d;
  ComPtr<ID3D11DeviceContext> context;
  if (FAILED(hr = D3D11CreateDevice(nullptr, D3D_DRIVER_TYPE_HARDWARE, nullptr,
                                    D3D11_CREATE_DEVICE_BGRA_SUPPORT | D3D11_CREATE_DEVICE_VIDEO_SUPPORT, nullptr, 0,
                                    D3D11_SDK_VERSION, &d3d, nullptr, &context)))
    return hr;
  ComPtr<ID3D11Multithread> shared;  // the decoder's threads use the device too
  if (FAILED(hr = context.As(&shared))) return hr;
  shared->SetMultithreadProtected(TRUE);
  UINT token = 0;
  ComPtr<IMFDXGIDeviceManager> manager;
  if (FAILED(hr = MFCreateDXGIDeviceManager(&token, &manager))) return hr;
  if (FAILED(hr = manager->ResetDevice(d3d.Get(), token))) return hr;
  out = {d3d, manager};
  return S_OK;
}

Size fit_inside(Size of, Size fit) {
  if (of.w <= 0 || of.h <= 0 || fit.w <= 0 || fit.h <= 0) return {2, 2};
  const double s = std::min(double(fit.w) / of.w, double(fit.h) / of.h);
  auto side = [s](int v, int most) { return std::max(2, std::min(int(std::lround(v * s)), most) / 2 * 2); };
  return {side(of.w, fit.w), side(of.h, fit.h)};
}

HRESULT ClipSource::open(const std::wstring& path, IMFDXGIDeviceManager* manager) {
  *this = {};
  ComPtr<IMFByteStream> bytes;
  HRESULT hr = open_bytes(path, bytes);
  if (FAILED(hr)) return hr;
  ComPtr<IMFAttributes> how;
  if (FAILED(hr = MFCreateAttributes(&how, 3))) return hr;
  if (manager) {
    how->SetUnknown(MF_SOURCE_READER_D3D_MANAGER, manager);
    how->SetUINT32(MF_READWRITE_ENABLE_HARDWARE_TRANSFORMS, TRUE);
  }
  how->SetUINT32(MF_SOURCE_READER_ENABLE_ADVANCED_VIDEO_PROCESSING, TRUE);  // scaling
  if (FAILED(hr = MFCreateSourceReaderFromByteStream(bytes.Get(), how.Get(), &reader_))) return hr;
  bool known = false;
  tracks_ = tracks_in_file_order(reader_.Get(), known);  // an unknown order is another program's: as the reader has it
  for (const MfTrack& t : tracks_)
    if (!t.video) sounds_.push_back(t.index);
  on_card_ = manager != nullptr;
  length_ = length_of(reader_.Get());
  return reader_->SetStreamSelection(DWORD(MF_SOURCE_READER_ALL_STREAMS), FALSE);
}

HRESULT ClipSource::select_video(const GUID& format, const Size* fit) {
  const auto v = std::find_if(tracks_.begin(), tracks_.end(), [](const MfTrack& t) { return t.video; });
  if (v == tracks_.end()) return MF_E_INVALIDSTREAMNUMBER;
  const Size shape = shown_size(v->type.Get());
  if (shape.w <= 0) return MF_E_INVALIDMEDIATYPE;
  video_ = v->index;
  out_ = fit ? fit_inside(shape, *fit) : shape;
  UINT32 num = 0, den = 0;
  if (SUCCEEDED(MFGetAttributeRatio(v->type.Get(), MF_MT_FRAME_RATE, &num, &den)) && num && den)
    frame_length_ = std::clamp<int64_t>(kHns * den / num, kHns / 1000, kHns);
  ComPtr<IMFMediaType> t;
  HRESULT hr = MFCreateMediaType(&t);
  if (FAILED(hr)) return hr;
  t->SetGUID(MF_MT_MAJOR_TYPE, MFMediaType_Video);
  t->SetGUID(MF_MT_SUBTYPE, format);
  if (fit) {
    MFSetAttributeSize(t.Get(), MF_MT_FRAME_SIZE, UINT32(out_.w), UINT32(out_.h));
    MFSetAttributeRatio(t.Get(), MF_MT_PIXEL_ASPECT_RATIO, 1, 1);
  }
  if (FAILED(hr = reader_->SetCurrentMediaType(video_, nullptr, t.Get()))) return hr;
  keep_times(reader_.Get(), video_);
  return reader_->SetStreamSelection(video_, TRUE);
}

HRESULT ClipSource::open_video(const std::wstring& path, const ClipDevice& device, Size fit) {
  HRESULT hr = E_FAIL;
  if (device.manager) {
    hr = open(path, device.manager.Get());
    if (SUCCEEDED(hr)) hr = select_video(MFVideoFormat_RGB32, &fit);
    if (SUCCEEDED(hr)) return hr;
  }
  if (SUCCEEDED(hr = open(path, nullptr))) hr = select_video(MFVideoFormat_RGB32, &fit);
  return hr;
}

HRESULT ClipSource::open_frames(const std::wstring& path, IMFDXGIDeviceManager* manager) {
  const HRESULT hr = open(path, manager);
  return FAILED(hr) ? hr : select_video(MFVideoFormat_NV12, nullptr);
}

HRESULT ClipSource::next_frame(ComPtr<IMFSample>& out, int64_t& at) {
  for (;;) {
    out.Reset();
    DWORD stream = 0, flags = 0;
    LONGLONG t = 0;
    const HRESULT hr = reader_->ReadSample(video_, 0, &stream, &flags, &t, &out);
    if (FAILED(hr)) return hr;
    if (flags & MF_SOURCE_READERF_ERROR) return E_FAIL;
    if (flags & MF_SOURCE_READERF_ENDOFSTREAM) return S_FALSE;
    at = t;
    if (out) return S_OK;
  }
}

HRESULT ClipSource::open_sound(const std::wstring& path) {
  HRESULT hr = open(path, nullptr);
  if (FAILED(hr)) return hr;
  if (sounds_.empty()) return MF_E_INVALIDSTREAMNUMBER;
  for (const DWORD s : sounds_) {
    ComPtr<IMFMediaType> t;
    if (FAILED(hr = MFCreateMediaType(&t))) return hr;
    t->SetGUID(MF_MT_MAJOR_TYPE, MFMediaType_Audio);
    t->SetGUID(MF_MT_SUBTYPE, MFAudioFormat_Float);
    t->SetUINT32(MF_MT_AUDIO_SAMPLES_PER_SECOND, UINT32(kClipRate));
    t->SetUINT32(MF_MT_AUDIO_NUM_CHANNELS, 2);
    t->SetUINT32(MF_MT_AUDIO_BITS_PER_SAMPLE, 32);
    if (FAILED(hr = reader_->SetCurrentMediaType(s, nullptr, t.Get()))) return hr;
    if (FAILED(hr = reader_->SetStreamSelection(s, TRUE))) return hr;
  }
  return S_OK;
}

HRESULT ClipSource::seek(int64_t hns) {
  PROPVARIANT at;
  PropVariantInit(&at);
  at.vt = VT_I8;
  at.hVal.QuadPart = std::max<int64_t>(hns, 0);
  return reader_->SetCurrentPosition(GUID_NULL, at);
}

HRESULT ClipSource::next_picture(int64_t from, ClipFrame& out, int64_t& at, bool& got) {
  got = false;
  DWORD stream = 0, flags = 0;
  LONGLONG t = 0;
  ComPtr<IMFSample> s;
  const HRESULT hr = reader_->ReadSample(video_, 0, &stream, &flags, &t, &s);
  if (FAILED(hr)) return hr;
  if (flags & MF_SOURCE_READERF_ERROR) return E_FAIL;
  if (flags & MF_SOURCE_READERF_ENDOFSTREAM) return S_FALSE;
  if (!s) return S_OK;
  at = t;
  // Times are rounded to 100 ns, so a picture that ends at `from` counts as over.
  if (t + frame_length_ <= from + kHns / 10000) return S_OK;
  out.at = t;
  got = true;
  return copy_picture(s.Get(), out_, out);
}

HRESULT ClipSource::next_sound(size_t k, std::vector<float>& out, int64_t& at) {
  for (;;) {
    DWORD stream = 0, flags = 0;
    LONGLONG t = 0;
    ComPtr<IMFSample> s;
    HRESULT hr = reader_->ReadSample(sounds_[k], 0, &stream, &flags, &t, &s);
    if (FAILED(hr)) return hr;
    if (flags & MF_SOURCE_READERF_ERROR) return E_FAIL;
    if (flags & MF_SOURCE_READERF_ENDOFSTREAM) return S_FALSE;
    if (!s) continue;
    ComPtr<IMFMediaBuffer> buf;
    if (FAILED(hr = s->ConvertToContiguousBuffer(&buf))) return hr;
    BYTE* p = nullptr;
    DWORD n = 0;
    if (FAILED(hr = buf->Lock(&p, nullptr, &n))) return hr;
    const float* f = reinterpret_cast<const float*>(p);
    out.insert(out.end(), f, f + n / sizeof(float) / 2 * 2);
    buf->Unlock();
    at = t;
    return S_OK;
  }
}

HRESULT read_facts(const std::wstring& path, ClipFacts& out) {
  out = {};
  ComPtr<IMFByteStream> bytes;
  HRESULT hr = open_bytes(path, bytes);
  if (FAILED(hr)) return hr;
  ComPtr<IMFSourceReader> reader;
  if (FAILED(hr = MFCreateSourceReaderFromByteStream(bytes.Get(), nullptr, &reader))) return hr;
  out.ms = length_of(reader.Get()) / (kHns / 1000);
  bool known = false;
  size_t sounds = 0;
  for (const MfTrack& t : tracks_in_file_order(reader.Get(), known)) {
    if (!t.video) {
      ++sounds;
      continue;
    }
    if (out.w) continue;
    const Size size = shown_size(t.type.Get());
    UINT32 num = 0, den = 0;
    MFGetAttributeRatio(t.type.Get(), MF_MT_FRAME_RATE, &num, &den);
    out.w = size.w;
    out.h = size.h;
    out.fps = num && den ? int(std::lround(double(num) / den)) : 0;
  }
  if (!out.w && !sounds) return MF_E_INVALIDSTREAMNUMBER;
  out.moments = read_moments(path);
  if (known) out.tracks = read_track_names(path);
  if (out.tracks.size() > sounds) out.tracks.clear();
  for (size_t i = out.tracks.size(); i < sounds; ++i) out.tracks.push_back(L"Track " + std::to_wstring(i + 1));
  return S_OK;
}

HRESULT read_picture(const std::wstring& path, int64_t at_ms, const ClipDevice& device, Size fit, ClipFrame& out) {
  auto read = [&](const ClipDevice& with) {
    ClipSource s;
    HRESULT hr = s.open_video(path, with, fit);
    if (FAILED(hr)) return hr;
    int64_t want = std::clamp<int64_t>(at_ms * (kHns / 1000), 0, std::max<int64_t>(s.length() - s.frame_length(), 0));
    for (int again = 0; again < 2; ++again) {
      if ((want > 0 || again) && FAILED(hr = s.seek(want))) return hr;
      int64_t last = -1;
      for (bool got = false;;) {
        hr = s.next_picture(want, out, last, got);
        if (FAILED(hr) || got) return hr;
        if (hr == S_FALSE) break;
      }
      if (last < 0) break;
      want = last;  // the sound is longer than the picture: the last one there is
    }
    return HRESULT(MF_E_END_OF_STREAM);
  };
  HRESULT hr = read(device);
  if (FAILED(hr) && device.manager) hr = read({});  // the card took the file but not its pictures
  return hr;
}

}  // namespace javil
