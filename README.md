# javil

A screen recorder that lives in the Windows tray. Press a hotkey, pick what to record, get an MP4.

```
C:\> JAVIL.EXE
Idle cost: 0 % CPU, about 1.5 MB of memory. Recording cost: measured below. Editing: not included.
```

javil is one portable `.exe` of about 1.1 MB. It has no installer, no runtime to install, no network access and no
telemetry. It draws its own interface in the QRush style: three flat colours per theme, dithering, IBM Plex Mono,
square corners.

## Requirements

- Windows 11. Per-app audio capture needs it. On older Windows, javil shows one message and exits.
- A GPU with a hardware H.264 encoder is recommended. Without one, javil uses the Windows software encoder, which
  works and uses more CPU.

## Install

1. Download `javil.exe` and put it anywhere you like.
2. Run it. A tray icon appears (it may be under the `^` hidden icons arrow).

The `.exe` is not code-signed, so Windows SmartScreen may say "Windows protected your PC" and name an unknown
publisher. Choose **More info**, then **Run anyway**. Code signing needs a paid certificate and is not part of v1.

For the **CLIP SAVED** notification to appear, Windows notifications must be on (Settings > System >
Notifications).

## Use

- **Left-click the tray icon** to open the picker in Region mode. While recording, a left-click stops.
- **Right-click** for the menu: Record region, Record desktop region, Record window, Record full screen, Open
  recordings folder, Settings, Quit. While recording, the top item is Stop recording.
- Or use the hotkeys below.

### The four modes

| Mode | What it records |
|---|---|
| Region | A rectangle you drag on one monitor. |
| Desktop region | A rectangle you drag anywhere on the desktop, including across monitors. |
| Window | One window, picked by clicking it. Keeps recording if the window is covered. |
| Full screen | One whole monitor, picked by clicking it. |

In the picker, press **1** to **4** or click the mode bar to switch mode. **Esc** cancels. For a region, drag, adjust
with the handles if needed, then press **Enter** or click **[ RECORD ]**.

While recording, a border marks the area and a small bar shows `REC` and the elapsed time with a **[ STOP ]** button.
The border and the bar are never in the video.

### Default hotkeys

| Action | Hotkey |
|---|---|
| Record region | Alt+Shift+R |
| Record desktop region | Alt+Shift+D |
| Record window | Alt+Shift+W |
| Record full screen | Alt+Shift+F |
| Stop recording | Alt+Shift+S |

The Stop hotkey is only held while a recording runs, so idle javil does not take Alt+Shift+S from other apps. If
another app already owns a combination, Settings says so and you pick another.

## Settings

Open Settings from the tray menu (or launch `javil.exe` a second time). Changes save instantly.

- **Resolution:** Original (default), 2160p, 1440p, 1080p, 720p, 480p. This caps the output height, keeps the aspect
  ratio and never upscales.
- **Frame rate:** 24, 30, 60 (default), 120. 120 is only offered when a monitor runs at 120 Hz or more.
- **Audio:** Microphone, Application Sound (one app's audio, by default the recorded window's app) and All System
  Sounds. All are off by default. Everything is mixed into one AAC track.
- **Keybinds:** click a box, press the new combination. Esc cancels, Backspace clears.
- **Theme:** Monochrome (default), Blue Screen, Terminal, Radiation and Paper (light).
- **Save to:** the folder for clips.
- **Start with Windows:** off by default.
- **Save chime:** a short synthesised chime when a clip is saved. Off by default. It plays after recording has
  stopped, so it is never in the video.

Settings are stored in `%APPDATA%\javil\settings.ini`.

## Where clips go

`%USERPROFILE%\Videos\javil\`, unless you change it in Settings. Files are named
`javil_2026-11-30_14-03-22.mp4`. The **CLIP SAVED** notification shows the name, length and size; click it to open
the folder with the file selected.

If the output is too large for the encoder, javil steps the resolution down, then the frame rate, until it is
accepted, and says so in the notification. Protected video (streaming services) records as black. That is a Windows
rule.

## Resource use

Measured on one Windows 11 desktop with an NVIDIA graphics card, a 1440p monitor and the hardware H.264 encoder.

| | Measured |
|---|---|
| Executable size | 1.13 MB (1,181,184 bytes) |
| Idle: CPU time over 60 s | 0 (unchanged) |
| Idle: private bytes | about 1.5 MB (1.47 to 1.54 MB) |
| Idle: threads | 1 (Windows briefly adds up to 3 or 4 after start-up) |
| Idle after 3 recordings and 3 Settings sessions | same as above |
| Recording, full screen 1440p at 60 fps | 1 to 3.6 % of one CPU core in the recorder process |
| Recording: private bytes | about 200 MB, released when it stops |
| Settings open | about 62 MB, released when it closes |

How it stays small: the resident tray process only uses basic Windows APIs. Capture, encoding, the picker and the
Settings window run in short-lived copies of the same `.exe` that exit when they finish. Nothing polls while idle,
and no keyboard hook is used. `scripts\idle-check.ps1` checks these numbers.

These are one machine's numbers. Other GPUs will differ. See `docs/gpu-test-checklist.md` if you can test on AMD or
Intel.

## Build from source

Needs Visual Studio Build Tools 2022 with the **Desktop development with C++** workload and the Windows 11 SDK.
CMake and Ninja come with that workload.

```
powershell -NoProfile -ExecutionPolicy Bypass -File .\build.ps1
.\build\javil_tests.exe
```

Output goes to `build\`: `javil.exe`, `javil_probe.exe` (prints a clip's size, fps and audio) and
`javil_tests.exe`. The CRT is linked statically.

## Licences

javil embeds IBM Plex Mono (regular and bold) under the SIL Open Font License 1.1. See `THIRD_PARTY_NOTICES.md` and
`res/fonts/IBMPlexMono-LICENSE.txt`.
