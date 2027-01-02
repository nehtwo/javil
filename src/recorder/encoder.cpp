// The Media Foundation side: an MP4 sink writer with an H.264 stream fed NV12 D3D11 textures, and optionally an AAC
// stream fed 16-bit PCM.
#include <windows.h>

#include <codecapi.h>
#include <mfapi.h>
#include <mferror.h>
#include <strmif.h>

#include <atomic>

#include "core/audio_mix.h"
#include "core/video_logic.h"
#include "recorder/video_parts.h"
#include "recorder/video_session.h"

namespace javil {

namespace video {

namespace {

HRESULT set_video_common(IMFMediaType* t, EncodeChoice c) {
  HRESULT hr;
  if (FAILED(hr = t->SetGUID(MF_MT_MAJOR_TYPE, MFMediaType_Video))) return hr;
  if (FAILED(hr = t->SetUINT32(MF_MT_INTERLACE_MODE, MFVideoInterlace_Progressive))) return hr;
  if (FAILED(hr = MFSetAttributeSize(t, MF_MT_FRAME_SIZE, UINT32(c.out.w), UINT32(c.out.h)))) return hr;
  if (FAILED(hr = MFSetAttributeRatio(t, MF_MT_FRAME_RATE, UINT32(c.fps), 1))) return hr;
  if (FAILED(hr = MFSetAttributeRatio(t, MF_MT_PIXEL_ASPECT_RATIO, 1, 1))) return hr;
  // What the video processor produces: BT.709, studio range.
  t->SetUINT32(MF_MT_VIDEO_PRIMARIES, MFVideoPrimaries_BT709);
  t->SetUINT32(MF_MT_TRANSFER_FUNCTION, MFVideoTransFunc_709);
  t->SetUINT32(MF_MT_YUV_MATRIX, MFVideoTransferMatrix_BT709);
  t->SetUINT32(MF_MT_VIDEO_NOMINAL_RANGE, MFNominalRange_16_235);
  return S_OK;
}

HRESULT set_audio_common(IMFMediaType* t, const GUID& subtype) {
  HRESULT hr;
  if (FAILED(hr = t->SetGUID(MF_MT_MAJOR_TYPE, MFMediaType_Audio))) return hr;
  if (FAILED(hr = t->SetGUID(MF_MT_SUBTYPE, subtype))) return hr;
  if (FAILED(hr = t->SetUINT32(MF_MT_AUDIO_SAMPLES_PER_SECOND, kMixRate))) return hr;
  if (FAILED(hr = t->SetUINT32(MF_MT_AUDIO_NUM_CHANNELS, 2))) return hr;
  return t->SetUINT32(MF_MT_AUDIO_BITS_PER_SAMPLE, 16);
}

// AAC 192 kbps out, 16-bit PCM in.
HRESULT add_audio_stream(IMFSinkWriter* w, DWORD& stream) {
  ComPtr<IMFMediaType> out, in;
  HRESULT hr;
  if (FAILED(hr = MFCreateMediaType(&out)) || FAILED(hr = set_audio_common(out.Get(), MFAudioFormat_AAC))) return hr;
  if (FAILED(hr = out->SetUINT32(MF_MT_AUDIO_AVG_BYTES_PER_SECOND, 24000))) return hr;
  if (FAILED(hr = w->AddStream(out.Get(), &stream))) return hr;
  if (FAILED(hr = MFCreateMediaType(&in)) || FAILED(hr = set_audio_common(in.Get(), MFAudioFormat_PCM))) return hr;
  if (FAILED(hr = in->SetUINT32(MF_MT_AUDIO_BLOCK_ALIGNMENT, 4))) return hr;
  if (FAILED(hr = in->SetUINT32(MF_MT_AUDIO_AVG_BYTES_PER_SECOND, kMixRate * 4))) return hr;
  return w->SetInputMediaType(stream, in.Get(), nullptr);
}

}  // namespace

// One NV12 frame, its sample, and the callback that hands the sample back once the writer lets go of it
// (IMFTrackedSample), so a frame the encoder still reads is never rendered over. Reference-counted: a sample in
// flight keeps its slot alive even past the Encoder.
struct Encoder::Slot : IMFAsyncCallback {
  ComPtr<ID3D11Texture2D> texture;
  ComPtr<ID3D11VideoProcessorOutputView> view;

  // The sample while the slot is free; null while the writer holds it.
  ComPtr<IMFSample> take() {
    std::lock_guard lock(mu_);
    return std::move(sample_);
  }
  void give(ComPtr<IMFSample> s) {
    std::lock_guard lock(mu_);
    sample_ = std::move(s);
  }
  bool free() {
    std::lock_guard lock(mu_);
    return sample_ != nullptr;
  }

  STDMETHODIMP QueryInterface(REFIID riid, void** ppv) override {
    if (riid == __uuidof(IUnknown) || riid == __uuidof(IMFAsyncCallback)) {
      *ppv = static_cast<IMFAsyncCallback*>(this);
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
  STDMETHODIMP GetParameters(DWORD*, DWORD*) override { return E_NOTIMPL; }
  STDMETHODIMP Invoke(IMFAsyncResult* result) override {
    ComPtr<IUnknown> obj;
    ComPtr<IMFSample> back;
    if (SUCCEEDED(result->GetObject(&obj)) && SUCCEEDED(obj.As(&back))) give(std::move(back));
    return S_OK;
  }

 private:
  virtual ~Slot() = default;
  std::atomic<ULONG> refs_{1};
  std::mutex mu_;
  ComPtr<IMFSample> sample_;
};

Encoder::Encoder() = default;

Encoder::~Encoder() { abandon(); }

void Encoder::abandon() {
  writer_.Reset();
  if (sink_) {  // the writer does not shut down a sink it was made from
    sink_->Shutdown();
    sink_.Reset();
  }
  // The writer is gone, so every sample comes back to its slot; wait briefly so the frames are freed now.
  std::lock_guard lock(mu_);
  for (int waited = 0; waited < 500; ++waited) {
    bool all = true;
    for (auto& s : slots_) all = all && s->free();
    if (all) break;
    Sleep(1);
  }
  slots_.clear();
}

HRESULT Encoder::try_open(const EncoderTarget& target, int gop_seconds, EncodeChoice c, bool hardware, int audio,
                          Refused& refused) {
  refused = Refused::Video;
  writer_.Reset();
  // A fragmented stream that already holds bytes cannot be rewound for another writer.
  if (target.fragmented) {
    QWORD used = 0;
    if (SUCCEEDED(target.fragmented->GetCurrentPosition(&used)) && used != 0) return MF_E_INVALIDREQUEST;
  }
  // Shuts the sink down unless the attempt succeeded; declared before the writer, so the writer goes first.
  struct SinkGuard {
    ComPtr<IMFMediaSink> sink;
    bool keep = false;
    ~SinkGuard() {
      if (sink && !keep) sink->Shutdown();
    }
  } guard;
  ComPtr<IMFAttributes> attrs;
  HRESULT hr = MFCreateAttributes(&attrs, 4);
  if (FAILED(hr)) return hr;
  attrs->SetUnknown(MF_SINK_WRITER_D3D_MANAGER, manager_.Get());
  attrs->SetUINT32(MF_READWRITE_ENABLE_HARDWARE_TRANSFORMS, hardware ? TRUE : FALSE);
  // WriteSample never blocks the pacing thread; the NV12 pool bounds how many frames the encoder can hold.
  attrs->SetUINT32(MF_SINK_WRITER_DISABLE_THROTTLING, TRUE);
  ComPtr<IMFSinkWriter> w;
  ComPtr<IMFMediaType> out, in;
  DWORD stream = 0;
  if (FAILED(hr = MFCreateMediaType(&out)) || FAILED(hr = set_video_common(out.Get(), c))) return hr;
  out->SetGUID(MF_MT_SUBTYPE, MFVideoFormat_H264);
  out->SetUINT32(MF_MT_AVG_BITRATE, uint32_t(c.bitrate_mbps) * 1000000u);
  out->SetUINT32(MF_MT_MPEG2_PROFILE, eAVEncH264VProfile_High);
  if (target.fragmented) {
    // The fragmented sink takes its stream types up front: video is stream 0, the audio tracks follow.
    ComPtr<IMFMediaType> audio_out;
    if (audio > 0) {
      if (FAILED(hr = MFCreateMediaType(&audio_out)) || FAILED(hr = set_audio_common(audio_out.Get(), MFAudioFormat_AAC)))
        return hr;
      if (FAILED(hr = audio_out->SetUINT32(MF_MT_AUDIO_AVG_BYTES_PER_SECOND, 24000))) return hr;
    }
    ComPtr<IMFMediaSink>& sink = guard.sink;
    if (FAILED(hr = MFCreateFMPEG4MediaSink(target.fragmented, out.Get(), audio_out.Get(), &sink))) {
      // Video or audio refused the sink: told apart like a BeginWriting failure, by one try without audio.
      if (audio > 0) refused = Refused::BeginWriting;
      return hr;
    }
    // The sink made stream sinks 1 (video) and 2 (audio); ids 3 and up carry the tracks after the first.
    for (int k = 1; k < audio; ++k) {
      ComPtr<IMFStreamSink> extra;
      if (FAILED(hr = sink->AddStreamSink(DWORD(2 + k), audio_out.Get(), &extra))) {
        refused = Refused::AudioStream;
        return hr;
      }
    }
    if (FAILED(hr = MFCreateSinkWriterFromMediaSink(sink.Get(), attrs.Get(), &w))) return hr;
  } else {
    attrs->SetGUID(MF_TRANSCODE_CONTAINERTYPE, MFTranscodeContainerType_MPEG4);
    if (FAILED(hr = MFCreateSinkWriterFromURL(target.path.c_str(), nullptr, attrs.Get(), &w))) return hr;
    if (FAILED(hr = w->AddStream(out.Get(), &stream))) return hr;
  }

  if (FAILED(hr = MFCreateMediaType(&in)) || FAILED(hr = set_video_common(in.Get(), c))) return hr;
  in->SetGUID(MF_MT_SUBTYPE, MFVideoFormat_NV12);
  if (FAILED(hr = w->SetInputMediaType(stream, in.Get(), nullptr))) return hr;
  std::vector<DWORD> audio_streams;
  for (int t = 0; t < audio; ++t) {
    DWORD as = DWORD(-1);
    if (target.fragmented) {
      as = DWORD(1 + t);  // the writer numbers the sink's streams in order: video, then each audio stream
      ComPtr<IMFMediaType> pcm;
      if (FAILED(hr = MFCreateMediaType(&pcm)) || FAILED(hr = set_audio_common(pcm.Get(), MFAudioFormat_PCM)) ||
          FAILED(hr = pcm->SetUINT32(MF_MT_AUDIO_BLOCK_ALIGNMENT, 4)) ||
          FAILED(hr = pcm->SetUINT32(MF_MT_AUDIO_AVG_BYTES_PER_SECOND, kMixRate * 4)) ||
          FAILED(hr = w->SetInputMediaType(as, pcm.Get(), nullptr))) {
        refused = Refused::AudioStream;
        return hr;
      }
    } else if (FAILED(hr = add_audio_stream(w.Get(), as))) {
      refused = Refused::AudioStream;
      return hr;
    }
    audio_streams.push_back(as);
  }
  if (gop_seconds > 0 && c.fps > 0) {  // a keyframe every gop_seconds at this choice's rate; a refusal keeps its own
    ComPtr<ICodecAPI> api;
    if (SUCCEEDED(w->GetServiceForStream(stream, GUID_NULL, __uuidof(ICodecAPI), reinterpret_cast<void**>(api.GetAddressOf())))) {
      VARIANT v;
      VariantInit(&v);
      v.vt = VT_UI4;
      v.ulVal = UINT32(gop_seconds * c.fps);
      api->SetValue(&CODECAPI_AVEncMPVGOPSize, &v);
      // No B-frames: the replay buffer cuts and joins on keyframes in decode order and expects presentation order to
      // match. Some encoders use B-frames unless told.
      v.ulVal = 0;
      api->SetValue(&CODECAPI_AVEncMPVDefaultBPictureCount, &v);
    }
  }
  if (FAILED(hr = w->BeginWriting())) {
    refused = Refused::BeginWriting;
    return hr;
  }
  refused = Refused::Nothing;
  guard.keep = true;
  sink_ = std::move(guard.sink);
  writer_ = std::move(w);
  stream_ = stream;
  audio_streams_ = std::move(audio_streams);
  choice_ = c;
  return S_OK;
}

HRESULT Encoder::open(const Gpu& gpu, const EncoderTarget& target, Size src, EncodeChoice want, int audio,
                      const EncoderOptions& opt, bool& stepped) {
  device_ = gpu.device;
  HRESULT hr = MFCreateDXGIDeviceManager(&reset_token_, &manager_);
  if (FAILED(hr) || FAILED(hr = manager_->ResetDevice(gpu.device.Get(), reset_token_))) return hr;
  stepped = false;
  audio_refused_ = false;
  bool begin_retried = false;
  const auto clean = [&] {  // a refused writer can leave an empty file behind
    if (!target.fragmented) DeleteFileW(target.path.c_str());
  };
  // One writer for `c`, telling an audio refusal from a video one. Leaves no file behind on failure.
  const auto attempt = [&](EncodeChoice c, bool hardware) {
    Refused refused = Refused::Nothing;
    HRESULT r = try_open(target, opt.gop_seconds, c, hardware, audio, refused);
    if (refused == Refused::AudioStream) {  // the audio streams, not the video
      clean();
      // With separate tracks the extra streams may be what was refused: the mix alone first, which keeps the sound.
      if (audio > 1) {
        audio = 1;
        r = try_open(target, opt.gop_seconds, c, hardware, 1, refused);
      }
      if (refused == Refused::AudioStream) {  // even one stream: the same writer without sound
        clean();
        audio = 0;
        audio_refused_ = true;
        r = try_open(target, opt.gop_seconds, c, hardware, 0, refused);
      }
    } else if (refused == Refused::BeginWriting && audio > 0 && !begin_retried) {
      // Audio or video? Once, the same choice without audio tells.
      begin_retried = true;
      clean();
      if (audio > 1) {  // with separate tracks the extra streams may be what the writer refused: the mix alone first
        const HRESULT one = try_open(target, opt.gop_seconds, c, hardware, 1, refused);
        if (SUCCEEDED(one)) {
          audio = 1;
          return one;
        }
        clean();
      }
      const HRESULT without = try_open(target, opt.gop_seconds, c, hardware, 0, refused);
      if (SUCCEEDED(without)) {
        audio_refused_ = true;
        r = without;
      }
    }
    if (FAILED(r)) clean();
    return r;
  };
  // Hardware: a choice the encoder refuses for what it is (is_encoder_capability_error) is first retried at a size
  // aligned to 16 (an AMD/Intel quirk), then stepped down. Any other failure is not about the choice: straight to the
  // software encoder at `want`. Software has nothing after it, so it steps down on any failure.
  hr = MF_E_TOPO_CODEC_NOT_FOUND;
  for (bool hardware : {true, false}) {
    if (hardware ? !opt.allow_hardware : !opt.allow_software) continue;
    for (std::optional<EncodeChoice> c = want; c; c = next_step_down(src, *c)) {
      hr = attempt(*c, hardware);
      if (hardware && FAILED(hr) && is_encoder_capability_error(hr)) {
        const EncodeChoice aligned{align16_down(c->out), c->fps, c->bitrate_mbps};
        if (!(aligned.out == c->out)) hr = attempt(aligned, hardware);
      }
      if (SUCCEEDED(hr)) {
        // An aligned size alone is not a step down: it is the requested choice, a few pixels smaller.
        stepped = !(c->out == want.out && c->fps == want.fps);
        hardware_ = hardware;
        times_ = opt.times;
        if (times_) times_->start(choice_.fps);
        return S_OK;
      }
      if (hardware && !is_encoder_capability_error(hr)) break;
    }
  }
  return opt.allow_software ? hr : MF_E_TOPO_CODEC_NOT_FOUND;
}

HRESULT Encoder::add_slot(Compositor& compositor) {
  ComPtr<Slot> slot;
  slot.Attach(new Slot);
  D3D11_TEXTURE2D_DESC td{};
  td.Width = UINT(choice_.out.w);
  td.Height = UINT(choice_.out.h);
  td.MipLevels = 1;
  td.ArraySize = 1;
  td.Format = DXGI_FORMAT_NV12;
  td.SampleDesc.Count = 1;
  td.Usage = D3D11_USAGE_DEFAULT;
  td.BindFlags = D3D11_BIND_RENDER_TARGET;
  HRESULT hr = device_->CreateTexture2D(&td, nullptr, &slot->texture);
  if (FAILED(hr) || FAILED(hr = compositor.make_output_view(slot->texture.Get(), &slot->view))) return hr;
  ComPtr<IMFMediaBuffer> buffer;
  if (FAILED(hr = MFCreateDXGISurfaceBuffer(__uuidof(ID3D11Texture2D), slot->texture.Get(), 0, FALSE, &buffer)))
    return hr;
  // A new DXGI buffer reports length 0; some encoders then drop the sample.
  ComPtr<IMF2DBuffer> buffer2d;
  DWORD length = 0;
  if (FAILED(hr = buffer.As(&buffer2d)) || FAILED(hr = buffer2d->GetContiguousLength(&length)) ||
      FAILED(hr = buffer->SetCurrentLength(length)))
    return hr;
  ComPtr<IMFTrackedSample> tracked;
  ComPtr<IMFSample> sample;
  if (FAILED(hr = MFCreateTrackedSample(&tracked)) || FAILED(hr = tracked.As(&sample)) ||
      FAILED(hr = sample->AddBuffer(buffer.Get())))
    return hr;
  slot->give(std::move(sample));
  slots_.push_back(std::move(slot));
  return S_OK;
}

HRESULT Encoder::write(Compositor& compositor, int64_t tick, DWORD wait_ms) {
  ComPtr<Slot> slot;
  ComPtr<IMFSample> sample;
  const ULONGLONG give_up = GetTickCount64() + wait_ms;
  for (;;) {
    {
      std::lock_guard lock(mu_);
      for (auto& s : slots_)
        if ((sample = s->take())) {
          slot = s;
          break;
        }
      if (!slot && slots_.size() < kMaxFrames) {
        const size_t want = slots_.empty() ? kMinFrames : slots_.size() + 1;
        while (slots_.size() < want) {
          const HRESULT hr = add_slot(compositor);
          if (FAILED(hr)) return hr;
        }
        slot = slots_.back();
        sample = slot->take();
      }
    }
    if (slot) break;
    if (GetTickCount64() >= give_up) return S_FALSE;
    Sleep(1);
  }
  HRESULT hr = compositor.blit(slot->view.Get());
  if (SUCCEEDED(hr)) hr = sample->SetSampleTime(tick_time_100ns(tick, choice_.fps));
  if (SUCCEEDED(hr)) hr = sample->SetSampleDuration(tick_duration_100ns(choice_.fps));
  ComPtr<IMFTrackedSample> tracked;
  if (SUCCEEDED(hr)) hr = sample.As(&tracked);
  if (SUCCEEDED(hr)) hr = tracked->SetAllocator(slot.Get(), nullptr);
  if (FAILED(hr)) {
    slot->give(std::move(sample));
    return hr;
  }
  // From here the slot gets the sample back through Invoke once the last reference goes, even if the write fails.
  tracked.Reset();
  if (times_) times_->wrote(tick);
  return writer_->WriteSample(stream_, sample.Get());
}

HRESULT Encoder::write_audio(size_t track, int64_t first_frame, const std::vector<float>& stereo) {
  if (!writer_ || track >= audio_streams_.size()) return E_UNEXPECTED;
  const size_t frames = stereo.size() / 2;
  if (frames == 0) return S_OK;
  pcm_.resize(frames * 2);
  for (size_t i = 0; i < pcm_.size(); ++i) pcm_[i] = pcm16(stereo[i]);
  const DWORD bytes = DWORD(pcm_.size() * sizeof(int16_t));
  ComPtr<IMFMediaBuffer> buffer;
  ComPtr<IMFSample> sample;
  BYTE* data = nullptr;
  HRESULT hr = MFCreateMemoryBuffer(bytes, &buffer);
  if (FAILED(hr) || FAILED(hr = buffer->Lock(&data, nullptr, nullptr))) return hr;
  memcpy(data, pcm_.data(), bytes);
  buffer->Unlock();
  if (FAILED(hr = buffer->SetCurrentLength(bytes)) || FAILED(hr = MFCreateSample(&sample)) ||
      FAILED(hr = sample->AddBuffer(buffer.Get())))
    return hr;
  // Both ends from frame numbers, so consecutive samples tile the timeline without rounding drift.
  const int64_t start = frames_to_100ns(first_frame);
  if (FAILED(hr = sample->SetSampleTime(start)) ||
      FAILED(hr = sample->SetSampleDuration(frames_to_100ns(first_frame + int64_t(frames)) - start)))
    return hr;
  return writer_->WriteSample(audio_streams_[track], sample.Get());
}

HRESULT Encoder::finalize() {
  if (!writer_) return E_UNEXPECTED;
  const HRESULT hr = writer_->Finalize();
  abandon();
  return hr;
}

}  // namespace video
}  // namespace javil
