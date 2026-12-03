// The webcam through Media Foundation: a device source read by an asynchronous source reader that converts the chosen
// native type to RGB32. Opening runs on a thread of its own (it can take a while); frames arrive on MF's worker
// threads.
#include "media/camera.h"

#include <mfapi.h>
#include <mferror.h>
#include <mfidl.h>
#include <mfreadwrite.h>
#include <wrl/client.h>

#include <atomic>
#include <cstdint>
#include <cstdlib>
#include <mutex>

using Microsoft::WRL::ComPtr;

namespace javil {

namespace {

constexpr DWORD kVideo = DWORD(MF_SOURCE_READER_FIRST_VIDEO_STREAM);

// The Media Feature Pack's DLLs (N editions lack them): checked before the first delay-loaded call, which would throw.
bool mf_present() {
  static const bool present = [] {
    for (const wchar_t* dll : {L"mf.dll", L"mfplat.dll", L"mfreadwrite.dll"}) {
      const HMODULE m = LoadLibraryExW(dll, nullptr, LOAD_LIBRARY_SEARCH_SYSTEM32);
      if (!m) return false;
      FreeLibrary(m);
    }
    return true;
  }();
  return present;
}

// MFStartup on the first user, MFShutdown when the last one is done (until a Camera holds it: see mf_hold).
std::mutex g_mf_mu;
int g_mf_users = 0;

HRESULT mf_acquire() {
  if (!mf_present()) return HRESULT_FROM_WIN32(ERROR_MOD_NOT_FOUND);
  std::lock_guard lock(g_mf_mu);
  if (g_mf_users == 0) {
    const HRESULT hr = MFStartup(MF_VERSION, MFSTARTUP_LITE);
    if (FAILED(hr)) return hr;
  }
  ++g_mf_users;
  return S_OK;
}

void mf_release() {
  std::lock_guard lock(g_mf_mu);
  if (g_mf_users > 0 && --g_mf_users == 0) MFShutdown();
}

// A Camera's start of Media Foundation, taken on the first start() and kept until the process ends: an open thread or
// a late callback may still be inside MF after stop(), so MFShutdown never runs under them (MFStartup is counted).
HRESULT mf_hold() {
  static const HRESULT hr = mf_acquire();
  return hr;
}

struct MfScope {
  HRESULT hr = mf_acquire();
  MfScope() = default;
  MfScope(const MfScope&) = delete;
  MfScope& operator=(const MfScope&) = delete;
  ~MfScope() {
    if (SUCCEEDED(hr)) mf_release();
  }
};

std::wstring attr_string(IMFActivate* a, REFGUID key) {
  WCHAR* s = nullptr;
  UINT32 n = 0;
  std::wstring out;
  if (SUCCEEDED(a->GetAllocatedString(key, &s, &n)) && s) out.assign(s, n);
  CoTaskMemFree(s);
  return out;
}

std::vector<CameraInfo> enumerate_cameras() {
  std::vector<CameraInfo> list;
  ComPtr<IMFAttributes> attr;
  IMFActivate** devices = nullptr;
  UINT32 count = 0;
  if (FAILED(MFCreateAttributes(&attr, 1)) ||
      FAILED(attr->SetGUID(MF_DEVSOURCE_ATTRIBUTE_SOURCE_TYPE, MF_DEVSOURCE_ATTRIBUTE_SOURCE_TYPE_VIDCAP_GUID)) ||
      FAILED(MFEnumDeviceSources(attr.Get(), &devices, &count)))
    return list;
  for (UINT32 i = 0; i < count; ++i) {
    CameraInfo c{attr_string(devices[i], MF_DEVSOURCE_ATTRIBUTE_SOURCE_TYPE_VIDCAP_SYMBOLIC_LINK),
                 attr_string(devices[i], MF_DEVSOURCE_ATTRIBUTE_FRIENDLY_NAME)};
    if (!c.link.empty()) list.push_back(std::move(c));
    devices[i]->Release();
  }
  CoTaskMemFree(devices);
  return list;
}

// `link` when that camera is present (compared case-insensitively), else the first camera; empty when there is none.
std::wstring resolve_link(const std::wstring& link) {
  const std::vector<CameraInfo> cams = enumerate_cameras();
  if (cams.empty()) return {};
  for (const CameraInfo& c : cams)
    if (CompareStringOrdinal(c.link.c_str(), int(c.link.size()), link.c_str(), int(link.size()), TRUE) == CSTR_EQUAL)
      return c.link;
  return cams.front().link;
}

HRESULT open_source(const std::wstring& link, ComPtr<IMFMediaSource>& source) {
  ComPtr<IMFAttributes> attr;
  HRESULT hr;
  if (FAILED(hr = MFCreateAttributes(&attr, 2))) return hr;
  if (FAILED(hr = attr->SetGUID(MF_DEVSOURCE_ATTRIBUTE_SOURCE_TYPE, MF_DEVSOURCE_ATTRIBUTE_SOURCE_TYPE_VIDCAP_GUID)))
    return hr;
  if (FAILED(hr = attr->SetString(MF_DEVSOURCE_ATTRIBUTE_SOURCE_TYPE_VIDCAP_SYMBOLIC_LINK, link.c_str()))) return hr;
  return MFCreateDeviceSource(attr.Get(), &source);
}

// Uncompressed first (only a colour conversion away from RGB32), then MJPG, then anything else that needs a decoder.
int subtype_rank(IMFMediaType* t) {
  GUID sub{};
  if (FAILED(t->GetGUID(MF_MT_SUBTYPE, &sub))) return 3;
  if (sub == MFVideoFormat_MJPG) return 1;
  if (sub == MFVideoFormat_H264 || sub == MFVideoFormat_HEVC) return 2;
  return 0;
}

// The camera's distinct modes in the order offered, each with its native types, the best to convert first.
struct NativeModes {
  std::vector<CameraMode> modes;
  std::vector<std::vector<ComPtr<IMFMediaType>>> types;  // parallel to modes
};

NativeModes native_modes(IMFSourceReader* reader) {
  NativeModes n;
  for (DWORD i = 0;; ++i) {
    ComPtr<IMFMediaType> t;
    if (FAILED(reader->GetNativeMediaType(kVideo, i, &t))) break;  // MF_E_NO_MORE_TYPES
    UINT32 w = 0, h = 0, num = 0, den = 0;
    if (FAILED(MFGetAttributeSize(t.Get(), MF_MT_FRAME_SIZE, &w, &h)) || w == 0 || h == 0) continue;
    MFGetAttributeRatio(t.Get(), MF_MT_FRAME_RATE, &num, &den);
    const CameraMode m{int(w), int(h), den ? double(num) / den : 0.0};
    size_t k = 0;
    while (k < n.modes.size() && !(n.modes[k].w == m.w && n.modes[k].h == m.h && n.modes[k].fps == m.fps)) ++k;
    if (k == n.modes.size()) {
      n.modes.push_back(m);
      n.types.emplace_back();
    }
    auto& list = n.types[k];
    const int rank = subtype_rank(t.Get());
    auto at = list.begin();
    while (at != list.end() && subtype_rank(at->Get()) <= rank) ++at;
    list.insert(at, t);
  }
  return n;
}

// A thread-pool work item: drops a reference that may be the last one, off the thread that let go of it.
DWORD WINAPI release_on_pool(void* p) {
  static_cast<IUnknown*>(p)->Release();
  return 0;
}

// Hands `obj`'s reference to the thread pool (released here only if the pool refuses it). A source reader's final
// release takes tens of milliseconds, and must never run inside its own callback.
template <class T>
void release_later(ComPtr<T>& obj) {
  if (obj && QueueUserWorkItem(release_on_pool, static_cast<IUnknown*>(obj.Get()), WT_EXECUTEDEFAULT)) obj.Detach();
  obj.Reset();
}

}  // namespace

std::vector<CameraInfo> list_cameras() {
  MfScope mf;
  if (FAILED(mf.hr)) return {};
  return enumerate_cameras();
}

std::vector<CameraMode> camera_modes(const std::wstring& link) {
  MfScope mf;
  if (FAILED(mf.hr)) return {};
  const std::wstring found = resolve_link(link);
  ComPtr<IMFMediaSource> source;
  ComPtr<IMFSourceReader> reader;
  if (found.empty() || FAILED(open_source(found, source))) return {};
  std::vector<CameraMode> modes;
  if (SUCCEEDED(MFCreateSourceReaderFromMediaSource(source.Get(), nullptr, &reader)))
    modes = native_modes(reader.Get()).modes;
  reader.Reset();
  source->Shutdown();  // never streamed: the light stays off, and the device is free again at once
  return modes;
}

// Everything the open thread, the reader's callback and the Camera share; lives until the last of them lets go.
struct Camera::Shared {
  // Set by start() before the open thread runs, read-only afterwards.
  std::wstring link;
  int want_w = 0, want_h = 0;
  HWND hwnd = nullptr;
  UINT msg = 0;
  LPARAM tag = 0;

  std::atomic<bool> stopped{false};        // set once, under mu: no read requested, frame copied or post after it
  std::atomic<HRESULT> status{S_FALSE};    // S_FALSE, then S_OK on the first frame, then the first failure for good
  std::atomic<uint64_t> last_frame_ms{0};  // GetTickCount64 at the newest frame, for the staleness watchdog

  mutable std::mutex mu;  // everything below up to frame_mu; never held while ReadSample or Shutdown runs
  CameraMode mode;
  int buf_w = 0, buf_h = 0;  // the RGB32 output's buffer size (a decoder may pad it, e.g. 1080 to 1088 rows)
  RectI shown{};              // the part of it that is the picture (its display aperture), what frames hold
  LONG stride = 0;            // of the RGB32 output, for buffers read through Lock() (no usable IMF2DBuffer2)
  ComPtr<IMFMediaSource> source;
  ComPtr<IMFSourceReader> reader;

  mutable std::mutex frame_mu;  // taken after mu, never before it
  CameraFrame frame;

  void post(HRESULT hr) {
    if (hwnd && !stopped) PostMessageW(hwnd, msg, WPARAM(hr), tag);
  }
  // Any thread, no lock needed. The first failure only, never after stop(): it ends the stream (no further reads).
  void fail(HRESULT hr) {
    if (stopped) return;
    HRESULT cur = status;
    while (!FAILED(cur))
      if (status.compare_exchange_weak(cur, hr)) return post(hr);
  }
  void read_type(IMFSourceReader* r);
  bool copy(IMFSample* sample);
  HRESULT open(Callback* cb, ComPtr<IMFMediaSource>& src);
  static void run(std::shared_ptr<Shared> self);
  void on_sample(HRESULT hr, DWORD flags, IMFSample* sample);
  void on_event(IMFMediaEvent* e);
};

// The reader's callback, on MF's worker threads. Holds the shared state, so a callback still in flight after stop()
// (or after the Camera is gone) only finds it stopped.
class Camera::Callback final : public IMFSourceReaderCallback {
 public:
  explicit Callback(std::shared_ptr<Shared> s) : s_(std::move(s)) {}

  STDMETHODIMP QueryInterface(REFIID riid, void** ppv) override {
    if (riid == __uuidof(IUnknown) || riid == __uuidof(IMFSourceReaderCallback)) {
      *ppv = static_cast<IMFSourceReaderCallback*>(this);
      AddRef();
      return S_OK;
    }
    *ppv = nullptr;
    return E_NOINTERFACE;
  }
  STDMETHODIMP_(ULONG) AddRef() override { return ++refs_; }
  STDMETHODIMP_(ULONG) Release() override {
    const ULONG n = --refs_;
    if (n == 0) delete this;
    return n;
  }
  STDMETHODIMP OnReadSample(HRESULT hr, DWORD, DWORD flags, LONGLONG, IMFSample* sample) override {
    s_->on_sample(hr, flags, sample);
    return S_OK;
  }
  STDMETHODIMP OnFlush(DWORD) override { return S_OK; }
  STDMETHODIMP OnEvent(DWORD, IMFMediaEvent* e) override {
    if (e) s_->on_event(e);
    return S_OK;
  }

 private:
  ~Callback() = default;
  std::atomic<ULONG> refs_{1};
  std::shared_ptr<Shared> s_;
};

void Camera::Shared::read_type(IMFSourceReader* r) {
  ComPtr<IMFMediaType> t;
  UINT32 w = 0, h = 0;
  if (FAILED(r->GetCurrentMediaType(kVideo, &t)) || FAILED(MFGetAttributeSize(t.Get(), MF_MT_FRAME_SIZE, &w, &h)))
    return;
  buf_w = int(w);
  buf_h = int(h);
  stride = LONG(INT32(MFGetAttributeUINT32(t.Get(), MF_MT_DEFAULT_STRIDE, w * 4)));  // absent: top-down, unpadded
  shown = {0, 0, buf_w, buf_h};
  MFVideoArea a{};
  UINT32 got = 0;
  if (SUCCEEDED(t->GetBlob(MF_MT_MINIMUM_DISPLAY_APERTURE, reinterpret_cast<UINT8*>(&a), sizeof a, &got)) &&
      got == sizeof a) {
    const int x = a.OffsetX.value, y = a.OffsetY.value;
    const RectI ap{x, y, x + int(a.Area.cx), y + int(a.Area.cy)};
    if (ap.l >= 0 && ap.t >= 0 && ap.r <= buf_w && ap.b <= buf_h && ap.w() > 0 && ap.h() > 0) shown = ap;
  }
}

// Under mu: the sample's pixels into `frame`, top row first, alpha 255. False when the buffer is unusable.
bool Camera::Shared::copy(IMFSample* sample) {
  const int h = buf_h;
  ComPtr<IMFMediaBuffer> buf;
  if (buf_w <= 0 || h <= 0 || shown.w() <= 0 || FAILED(sample->GetBufferByIndex(0, &buf))) return false;
  ComPtr<IMF2DBuffer2> buf2d;
  BYTE* top = nullptr;  // the top row; rows follow `pitch` apart (negative: bottom-up in memory)
  LONG pitch = 0;
  bool locked2d = false;
  if (SUCCEEDED(buf.As(&buf2d))) {
    BYTE* start = nullptr;
    DWORD len = 0;
    if (SUCCEEDED(buf2d->Lock2DSize(MF2DBuffer_LockFlags_Read, &top, &pitch, &start, &len))) {
      // Only when every byte read below lies in the locked length; else the contiguous copy below.
      locked2d = camera_rows_fit(reinterpret_cast<intptr_t>(top) - reinterpret_cast<intptr_t>(start), pitch, shown.t,
                                 shown.b, int64_t(shown.l) * 4, int64_t(shown.r) * 4, len);
      if (!locked2d) buf2d->Unlock2D();
    }
  }
  if (!locked2d) {
    BYTE* data = nullptr;
    DWORD len = 0;
    if (FAILED(buf->Lock(&data, nullptr, &len))) return false;
    pitch = stride;
    if (size_t(std::labs(pitch)) * size_t(h) > len) {
      buf->Unlock();
      return false;
    }
    top = pitch < 0 ? data + size_t(-pitch) * size_t(h - 1) : data;
  }
  const bool ok = std::labs(pitch) >= LONG(buf_w) * 4;
  if (ok) {
    const int w = shown.w();
    std::lock_guard lock(frame_mu);
    frame.w = w;
    frame.h = shown.h();
    frame.px.resize(size_t(w) * size_t(frame.h));
    for (int y = 0; y < frame.h; ++y) {
      const auto* src = reinterpret_cast<const uint32_t*>(top + ptrdiff_t(pitch) * (shown.t + y)) + shown.l;
      uint32_t* dst = frame.px.data() + size_t(y) * size_t(w);
      for (int x = 0; x < w; ++x) dst[x] = src[x] | 0xFF000000u;  // RGB32's fourth byte is undefined
    }
    ++frame.seq;
  }
  if (locked2d)
    buf2d->Unlock2D();
  else
    buf->Unlock();
  return ok;
}

// On the open thread: the source into `src` (kept for the thread to shut down if stopped meanwhile or failed), then
// the reader, stored, then the first read requested. S_OK also when stopped meanwhile (checked between the slow steps).
HRESULT Camera::Shared::open(Callback* cb, ComPtr<IMFMediaSource>& src) {
  const std::wstring found = resolve_link(link);
  if (found.empty()) return HRESULT_FROM_WIN32(ERROR_NOT_FOUND);
  if (stopped) return S_OK;
  HRESULT hr;
  if (FAILED(hr = open_source(found, src))) return hr;
  if (stopped) return S_OK;
  ComPtr<IMFAttributes> attr;
  ComPtr<IMFSourceReader> r;
  if (FAILED(hr = MFCreateAttributes(&attr, 2))) return hr;
  if (FAILED(hr = attr->SetUINT32(MF_SOURCE_READER_ENABLE_VIDEO_PROCESSING, TRUE))) return hr;
  if (FAILED(hr = attr->SetUnknown(MF_SOURCE_READER_ASYNC_CALLBACK, cb))) return hr;
  if (FAILED(hr = MFCreateSourceReaderFromMediaSource(src.Get(), attr.Get(), &r))) return hr;
  if (stopped) return S_OK;
  r->SetStreamSelection(DWORD(MF_SOURCE_READER_ALL_STREAMS), FALSE);
  if (FAILED(hr = r->SetStreamSelection(kVideo, TRUE))) return hr;

  const NativeModes n = native_modes(r.Get());
  const int i = choose_camera_mode(n.modes, want_w, want_h);
  if (i < 0) return MF_E_INVALIDMEDIATYPE;
  ComPtr<IMFMediaType> rgb;
  if (FAILED(hr = MFCreateMediaType(&rgb))) return hr;
  if (FAILED(hr = rgb->SetGUID(MF_MT_MAJOR_TYPE, MFMediaType_Video))) return hr;
  if (FAILED(hr = rgb->SetGUID(MF_MT_SUBTYPE, MFVideoFormat_RGB32))) return hr;
  hr = MF_E_INVALIDMEDIATYPE;
  for (const ComPtr<IMFMediaType>& t : n.types[size_t(i)]) {  // the next native type of this mode if one won't convert
    if (SUCCEEDED(hr = r->SetCurrentMediaType(kVideo, nullptr, t.Get())) &&
        SUCCEEDED(hr = r->SetCurrentMediaType(kVideo, nullptr, rgb.Get())))
      break;
  }
  if (FAILED(hr)) return hr;

  {
    std::lock_guard lock(mu);
    if (stopped) return S_OK;
    read_type(r.Get());
    mode = n.modes[size_t(i)];
    source = src;
    reader = r;
  }
  // Outside mu, as every read request: the reader may call on_event meanwhile. After stop() it only fails harmlessly.
  return r->ReadSample(kVideo, 0, nullptr, nullptr, nullptr, nullptr);
}

void Camera::Shared::run(std::shared_ptr<Shared> self) {
  const HRESULT co = CoInitializeEx(nullptr, COINIT_MULTITHREADED);
  {
    ComPtr<Callback> cb;
    cb.Attach(new Callback(self));
    ComPtr<IMFMediaSource> src;
    const HRESULT hr = self->open(cb.Get(), src);
    if (FAILED(hr)) self->fail(hr);
    if ((self->stopped || FAILED(hr)) && src) src->Shutdown();  // the device is free (light off) even before stop()
  }  // this thread's MF objects are released here, never on the thread that called stop()
  if (SUCCEEDED(co)) CoUninitialize();
}

void Camera::Shared::on_sample(HRESULT hr, DWORD flags, IMFSample* sample) {
  ComPtr<IMFSourceReader> r;
  {
    std::lock_guard lock(mu);
    if (stopped || !reader || FAILED(status)) return;
    if (FAILED(hr)) return fail(hr);
    if (flags & MF_SOURCE_READERF_ERROR) return fail(E_FAIL);
    if (flags & MF_SOURCE_READERF_ENDOFSTREAM) return fail(MF_E_END_OF_STREAM);
    if (flags & MF_SOURCE_READERF_CURRENTMEDIATYPECHANGED) read_type(reader.Get());
    if (sample) {
      if (!copy(sample)) return fail(MF_E_INVALIDMEDIATYPE);  // a buffer we cannot read: never stuck at S_FALSE
      last_frame_ms = GetTickCount64();  // before Running is published, so the watchdog never sees Running without it
      HRESULT opening = S_FALSE;
      if (status.compare_exchange_strong(opening, S_OK)) post(S_OK);
    }
    r = reader;
  }
  if (FAILED(hr = r->ReadSample(kVideo, 0, nullptr, nullptr, nullptr, nullptr))) fail(hr);
  // Not stopped: `reader` still holds it, so this is not the last reference (dropped under mu, so stop() cannot
  // drop `reader` in between). Stopped meanwhile: it may be the last.
  std::lock_guard lock(mu);
  if (stopped) release_later(r);
  r.Reset();
}

void Camera::Shared::on_event(IMFMediaEvent* e) {
  MediaEventType type = MEUnknown;
  HRESULT st = S_OK;
  if (FAILED(e->GetType(&type)) || FAILED(e->GetStatus(&st))) return;
  HRESULT hr = S_OK;
  if (type == MEVideoCaptureDeviceRemoved)
    hr = HRESULT_FROM_WIN32(ERROR_DEVICE_NOT_CONNECTED);
  else if (type == MEVideoCaptureDevicePreempted)
    hr = MF_E_VIDEO_RECORDING_DEVICE_PREEMPTED;
  else if (type == MEError)
    hr = FAILED(st) ? st : E_FAIL;
  if (FAILED(hr)) fail(hr);  // no lock: the reader may hold its own while calling this
}

Camera::~Camera() { stop(); }

void Camera::start(const std::wstring& link, int want_w, int want_h, HWND hwnd, UINT msg, LPARAM tag) {
  stop();
  s_ = std::make_shared<Shared>();
  Shared& s = *s_;
  s.link = link;
  s.want_w = want_w;
  s.want_h = want_h;
  s.hwnd = hwnd;
  s.msg = msg;
  s.tag = tag;
  HRESULT hr = mf_hold();
  if (SUCCEEDED(hr)) {
    auto* keep = new std::shared_ptr<Shared>(s_);  // the thread's own reference
    const HANDLE thread = CreateThread(
        nullptr, 0,
        [](void* p) -> DWORD {
          std::shared_ptr<Shared> self = std::move(*static_cast<std::shared_ptr<Shared>*>(p));
          delete static_cast<std::shared_ptr<Shared>*>(p);
          Shared::run(std::move(self));
          return 0;
        },
        keep, 0, nullptr);
    if (thread) {
      CloseHandle(thread);
      return;
    }
    delete keep;
    hr = HRESULT_FROM_WIN32(GetLastError());
  }
  s.fail(hr);
}

void Camera::stop() {
  if (!s_) return;
  Shared& s = *s_;
  ComPtr<IMFMediaSource> source;
  ComPtr<IMFSourceReader> reader;
  {
    std::lock_guard lock(s.mu);
    if (s.stopped) return;
    s.stopped = true;  // from here on no read is requested, no frame copied and nothing posted
    source.Swap(s.source);
    reader.Swap(s.reader);
    s.mode = {};
  }
  if (source) source->Shutdown();  // closes the device now: light off. A pending read then fails into a stopped state.
  {
    std::lock_guard lock(s.frame_mu);
    s.frame = {};
  }
  release_later(reader);  // the final releases, off the caller's thread
  release_later(source);
}  // nothing waited for: an open thread or a late callback finishes on its own and finds the state stopped

HRESULT Camera::status() const {
  if (!s_) return S_FALSE;
  Shared& s = *s_;
  // The watchdog: running, but no new frame for kCameraStaleMs. Failed for good, which also ends the reads.
  if (s.status == S_OK && !s.stopped && camera_stale(s.last_frame_ms, GetTickCount64()))
    s.fail(HRESULT_FROM_WIN32(ERROR_TIMEOUT));
  return s.status;
}

CameraMode Camera::mode() const {
  if (!s_) return {};
  std::lock_guard lock(s_->mu);
  return s_->mode;
}

bool Camera::latest(CameraFrame& f) const {
  if (!s_) return false;
  std::lock_guard lock(s_->frame_mu);
  const CameraFrame& cur = s_->frame;
  if (cur.seq == 0 || cur.seq == f.seq) return false;
  f.w = cur.w;
  f.h = cur.h;
  f.px = cur.px;
  f.seq = cur.seq;
  return true;
}

}  // namespace javil
