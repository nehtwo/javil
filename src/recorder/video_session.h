#pragma once
// The recording's video path, recorder process only:
// Windows.Graphics.Capture -> D3D11 canvas -> D3D11 video processor (scale + BGRA->NV12) -> Media Foundation sink
// writer (H.264 High, MP4), all on the GPU, at a constant frame rate. With any audio setting on, it also records the
// sound (AudioCapture) into an AAC track of the same file. d3d11, dxgi, mfplat, mfreadwrite, mmdevapi and the
// WinRT DLLs are delay-loaded; nothing here runs in the tray.
#include <windows.h>

#include <cstdint>
#include <memory>
#include <string>
#include <vector>

#include "core/picker_logic.h"  // CaptureTarget
#include "core/resolution.h"    // EncodeChoice
#include "core/settings.h"

struct IMFByteStream;

namespace javil {

class Camera;
class PictureTimes;
struct MarksSnapshot;

class VideoSession {
 public:
  VideoSession();
  ~VideoSession();
  VideoSession(const VideoSession&) = delete;
  VideoSession& operator=(const VideoSession&) = delete;

  // Starts capturing and encoding `target` into `out_path`. Tick k of the constant frame rate is due at
  // qpc_start + k / fps seconds (QueryPerformanceCounter units) and gets sample time k / fps; the ticks between
  // qpc_start and the first captured frame repeat that frame. The calling thread must be an STA that pumps messages
  // while recording (the capture items' Closed events arrive there). The sound sources settings.mic / system_sound /
  // app_sound switch on are captured on the same timeline (timeline 0 = qpc_start) and written 200 ms behind real time;
  // the audio track ends where the video ends. At least one frame is written before a stop or a source ending is
  // honoured, so the file always finalizes. On failure nothing keeps running and the partial file is deleted.
  // With `camera` (started by the caller, which stops it only after stop()), its newest frame is drawn into every
  // video frame at settings.camera_aspect / camera_size / camera_corner; a camera that fails, now or later, is
  // dropped and the recording goes on without it (CameraBlocked or CameraFailed). One still opening is not a warning.
  // Once enable_marks() succeeded, the marks set_marks hands over are drawn into every video frame, over the camera.
  HRESULT start(const CaptureTarget& target, const Settings& settings, const std::wstring& out_path,
                int64_t qpc_start, Camera* camera = nullptr);
  // Stops the sound capture, the pacing thread and the video capture, writes the rest of the sound (silence up to the
  // video's end), then finalizes the MP4. Safe to call twice.
  void stop();
  // Instant replay (the --replay process): captures `window` (Window mode) into a fragmented MP4 written to `ring`,
  // which the caller keeps alive until abandon(). The GPU encoder only, through the usual step-down choices
  // (MF_E_TOPO_CODEC_NOT_FOUND when no hardware encoder opens), one keyframe a second. Sound: the game's own
  // (process loopback of window.pid) always, the microphone only with settings.replay_mic, never system sound (but see
  // separate_tracks below); no marks. With `camera` (the caller's, not started; only with settings.replay_camera) the session starts it once
  // everything else has, draws its newest frame into every frame at the camera_* settings, and, when it fails or
  // stalls, closes it and opens it again after a back-off (camera_retry_delay_ms), without a warning. The caller
  // stops it after stop(). A closed window does not end it: window_lost_event() is signalled, and the pacing thread
  // keeps writing the last frame until retarget(). `buffer_dir` is the drive the low-disk check watches. stop() never
  // finalizes; abandon() then releases the writer. Same threading rules as start().
  // With `mode` DESKTOP, `window` is instead a Screen target of one monitor and the sound is all system sound (no
  // game's), except that of the process tree `exclude_pid` (the tray: javil's own sounds stay out; 0: nothing is left
  // out). AUTO starts exactly as DESKTOP (the main monitor, the same sound), and film_window / film_screen then switch
  // what it films for as long as it runs; the canvas and the encoder keep the monitor's size throughout. set_program
  // switches its sound the same way.
  // With settings.separate_tracks every mode records all system sound without `exclude_pid`'s, and the sound groups
  // (core/sound_groups.h) get a track each after the mix and the microphone.
  // `times` (the ring's too, RingStream::set_picture_times) is told when each picture was taken.
  HRESULT start_replay(const CaptureTarget& window, const Settings& settings, IMFByteStream* ring, int64_t qpc_start,
                       const std::wstring& buffer_dir, Camera* camera = nullptr, ReplayMode mode = ReplayMode::Games,
                       uint32_t exclude_pid = 0, std::shared_ptr<PictureTimes> times = nullptr);
  // Before start_replay: AudioCapture::watch_game_lists.
  void watch_game_lists(const std::wstring& ini);
  // Replay only, on the thread that called start_replay: stops the window capture and starts a new one on `hwnd` into
  // the same compositor (the canvas keeps its size; the new window's content is letterboxed into it). On failure the
  // old capture stays stopped and the last frame keeps repeating.
  HRESULT retarget(HWND hwnd);
  // DESKTOP and AUTO replay only (start_replay with `mode` DESKTOP or AUTO): stops the monitor capture and starts a
  // new one on the main monitor as it is now. Fails when there is none, or with kResized when its size is not the one
  // the replay was made for; the old capture stays stopped and the last frame keeps repeating.
  HRESULT retarget_primary();
  static constexpr HRESULT kResized = HRESULT_FROM_WIN32(ERROR_INVALID_DATA);
  // AUTO replay only, on the thread that called start_replay: films `hwnd`'s client area, letterboxed into the same
  // frame, instead of what it filmed. A window that cannot be captured changes nothing (the old capture goes on); a
  // capture that opened but would not start goes back to the main monitor, and when even that fails
  // window_lost_event() is signalled. Frames keep repeating during the switch.
  HRESULT film_window(HWND hwnd);
  // AUTO replay only: films the main monitor again (stretched over the whole frame), as retarget_primary: fails when
  // there is none, or with kResized when its size is not the one the replay was made for; the old capture then stays
  // stopped and the last frame keeps repeating.
  HRESULT film_screen();
  // AUTO replay only (a no-op otherwise, and without sound): the PROGRAM sound, kept in the system sound's slot and
  // track, becomes `include_pid`'s process tree alone, or with 0 again every program but `exclude_pid`'s tree
  // (AudioCapture::set_program). Called with film_window and film_screen; never waits, never a warning.
  // Nothing with the sound groups: the mix keeps every program's sound then, and set_game sorts the tracks.
  void set_program(uint32_t include_pid);
  // Replay with the sound groups only (AudioCapture::set_game): `pid` is the game now, 0: none. start_replay starts
  // with window.pid in GAMES. Never waits, never a warning.
  void set_game(uint32_t pid);
  // Replay only: signalled (manual reset) when the captured window closes; retarget() resets it.
  HANDLE window_lost_event() const;
  // The current capture has delivered a frame.
  bool got_frame() const;
  // Releases the encoder without finalizing (replay, after stop()). Safe to call twice.
  void abandon();

  // stop() finalized a playable MP4.
  bool saved() const;
  // The clip's length: the video ticks written (the last one included) at the chosen frame rate. Valid after stop().
  int64_t duration_ms() const;

  // Makes live drawing's marks layer: the first time drawing turns on, on the UI thread (never the pacing thread),
  // so a recording nobody draws on never pays for it. False before start(), from stop() on, or if it cannot be made:
  // then drawing is not offered any more, and as nothing was drawn into the recording that is no warning.
  bool enable_marks();
  // The live drawing marks to draw from now on (content pixels). Any thread; never waits on a frame. Does nothing
  // before start(), from stop() on, or once the marks failed: a marks failure drops them for the rest of the
  // recording (DrawingFailed) and never stops it. Before enable_marks() the marks are never drawn.
  void set_marks(std::shared_ptr<const MarksSnapshot> m);

  // MARK A MOMENT: the moment at `qpc` (QueryPerformanceCounter), on the thread that started the session. stop() writes a
  // recording's into its file; a replay's caller hands them to replay::join.
  void add_moment(int64_t qpc);
  int64_t stream_ms() const;  // now, as moments() counts
  std::vector<int64_t> moments() const;  // ms from qpc_start, ascending

  // Warning bits: StepDown, Hdr, DiskFull, WriteFailed, WindowClosed, MonitorLost, MicBlocked, MicFallback,
  // AppNotRunning, AudioFailed, CameraBlocked, CameraFailed, DrawingFailed; after a failed start(), GpuFailed or
  // WindowClosed when that was the cause.
  uint32_t warnings() const;
  EncodeChoice choice() const;
  // The video goes through a hardware encoder (false: the software one, by setting or as the fallback).
  bool hardware_encoder() const;
  size_t audio_track_count() const;  // audio tracks in the file; 0 when it has no sound
  // Their names in file order (sound_track_names); empty without sound. stop() writes them into a recording's file; a
  // replay's caller hands them to replay::join. From start() or start_replay() until abandon().
  std::vector<std::wstring> track_names() const;
  // The recording ended on its own: the window closed, a monitor went away, the disk is full or a write failed.
  bool ended_by_source() const;
  // Signalled when ended_by_source() becomes true; owned by the session.
  HANDLE ended_event() const;

 private:
  struct Impl;
  std::unique_ptr<Impl> impl_;
};

}  // namespace javil
