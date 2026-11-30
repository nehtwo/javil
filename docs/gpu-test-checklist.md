# javil GPU test checklist (AMD and Intel)

javil was developed and measured on NVIDIA graphics only. It picks its H.264 encoder generically and falls back
to the Windows software encoder if the hardware one fails. This checklist is for testers on AMD or Intel graphics,
to confirm that works. It takes about 20 minutes.

Needs Windows 11. The `.exe` is unsigned: on the SmartScreen warning choose More info, then Run anyway.

## Before you start

1. Note your GPU and driver version (Task Manager > Performance > GPU).
2. Note your monitor resolution and refresh rate (Settings > System > Display).
3. Put `javil.exe` and `javil_probe.exe` in one folder. Run `javil.exe`.
4. Open Task Manager > Details and add the CPU column for `javil.exe`, so you can watch the recorder process.
5. Open Settings from the tray menu. Leave everything else at its default unless a step says otherwise.

## The matrix

For each row: set Resolution and Frame rate in Settings, record about 10 seconds with something moving on screen
(a video, or drag a window around), stop, and tick the box if the clip plays in Windows Media Player or a browser
and looks correct. Write down anything odd.

| Mode | Original, 60 fps | Original, 120 fps | 1080p, 60 fps | 1080p, 120 fps |
|---|---|---|---|---|
| Region (Alt+Shift+R, drag about 800x600) | [ ] | [ ] | [ ] | [ ] |
| Desktop region (Alt+Shift+D, drag about 800x600) | [ ] | [ ] | [ ] | [ ] |
| Window (Alt+Shift+W, click a window) | [ ] | [ ] | [ ] | [ ] |
| Full screen (Alt+Shift+F, click the monitor) | [ ] | [ ] | [ ] | [ ] |

120 fps is only offered if a monitor runs at 120 Hz or more. If yours does not, skip those columns and say so.

## Large region

1. Settings: Resolution Original, Frame rate 60.
2. Desktop region (Alt+Shift+D): drag as large an area as the desktop allows. With two monitors, span both.
3. Record 10 seconds and stop.
4. Note whether the **CLIP SAVED** notification mentions a step down in resolution or frame rate. That is expected
   when the encoder cannot take the size. It is not a failure unless the clip is broken.

## What to report

1. GPU, driver version, monitor resolution and refresh rate.
2. For each clip, run:

   ```
   javil_probe.exe <clip.mp4>
   ```

   and paste the output. It looks like `video=2560x1440 fps=60 duration_ms=8299 audio=0 channels=0 rate=0`. Check
   that the size and fps match what you chose, and that the duration is close to what you recorded.
3. Task Manager CPU for the `javil.exe` recorder process (the one that appears while recording) for one Full screen
   60 fps clip and one large-region clip. Note your total logical core count.
4. Whether any clip is green, black, stuttering, the wrong size, or fails to save. Include the notification text.
5. Whether the clip kept recording after you pressed Alt+Shift+S and whether any `javil.exe` process is left in
   Task Manager afterwards. Only the tray one should remain.
6. Optional, to tell hardware from software encoding: during a Full screen 60 fps recording, look at the GPU's
   Video Encode graph in Task Manager > Performance. Activity there means the hardware encoder is in use.

Send the notes and probe output back to the owner. No clips need to be shared.
