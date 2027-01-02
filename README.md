<p align="center">
  <img src="docs/banner.png" alt="Javil in blackletter letters, in a burst of rays under the arch of an Annunciation woodcut, with the words of Luke 1:13 below it" width="431">
</p>

# javil

A screen recorder that lives in the Windows tray. Press a hotkey, pick what to record, get an MP4. It also takes
screenshots and makes GIFs, and you can draw on both before you save them.

```
C:\> JAVIL.EXE
Idle cost: no CPU time, about 2 MB of private bytes. Recording cost: measured below. Editing: not included.
```

Latest version: [1.15.0](https://github.com/nehtwo/javil/releases/tag/v1.15.0)

javil is one portable `.exe` of about 16 MB. It has no installer, no runtime to install, no network access and no
telemetry. It draws its own interface in the QRush style: flat colours from your theme, dithering, square corners,
Departure Mono in Settings and IBM Plex Mono everywhere else.

<p align="center">
  <img src="docs/themes.gif" alt="Settings changing through its seven themes: the arch in the top right corner opens, another colour is picked, and the whole window follows, from Monochrome to Blue Screen, Terminal, Radiation, Paper, Acid and Blood" width="804">
</p>

## javil and Snipping Tool

Windows 11's Snipping Tool also records the screen and takes screenshots. How they differ:

**Recording**

| | javil | Snipping Tool (Windows 11) |
|---|---|---|
| Frame rate | 24, 30, 60 or 120 fps, your choice | No setting |
| Resolution | Original, or capped at 2160p down to 480p | No setting |
| Quality / bitrate | A BITRATE slider, 5 to 100 Mbps in steps of 5 (default 15) | No setting |
| Recording areas | Region, full screen, window, or a region spanning several monitors | Region, full screen or window, one monitor at a time |
| Window recording | Records the window itself, even if something covers it | Window mode sizes the selection to a window |
| Audio | Microphone, all system sound, or just one app's sound | Microphone and/or all system sound |
| Shortcut | Five recording hotkeys you can change | Win+Shift+R |
| Video editing | Trim, crop, compress and leave out sound tracks, saved as a copy (GIFs have their own editor, below) | Trim, and export as a GIF (up to 30 s) |

**Screenshots**

| | javil | Snipping Tool (Windows 11) |
|---|---|---|
| Capture | Drag an area, click a window, one screen, or every screen; marked up in place on the frozen screen | Rectangle, freeform, window or full screen; opens in the Snipping Tool window |
| Pens | Draw with four brushes (round, calligraphy, pencil, dither), size, opacity and smoothing | Ballpoint pen, size and colour |
| Highlighter | Marker or see-through highlighter, size, colour, opacity | Highlighter, size and colour |
| Text | Text boxes in any installed font, size, bold, italic, colour, opacity | None in the tool (Edit with Paint) |
| Shapes and arrows | Line, arrow, double arrow, rectangle, rounded rectangle, ellipse, triangle, diamond, star; solid, dashed, dotted or dash-dot; three arrowheads; outline or filled | Rectangle, oval, line and arrow; emojis |
| Eraser and undo | Eraser (exactly what it passes over, or whole items), undo and redo | Eraser, undo and redo |
| Crop | Resize or move the area with its handles at any time, even after marking up | Crop after capture |
| Text from the image (OCR) | None | Text actions: copy the text, redact emails and phone numbers |
| Delay timer | None | 3, 5 or 10 seconds |
| Output | Save As, copy, print, Windows share, search with Google Lens | Saved and copied automatically; print, share |
| Shortcut | Print Screen (you can change it) | Win+Shift+S, or Print Screen |

**GIFs**

| | javil | Snipping Tool (Windows 11) |
|---|---|---|
| Making one | Its own hotkey (Alt+Shift+G): pick an area, record up to 30 s, and it opens ready to edit | Record a video, then export it as a GIF (up to 30 s) |
| Editing | Trim; draw, highlight, text, shapes, arrows and eraser, shown on every frame | Trim |
| Size and smoothness | LOW (10 fps, up to 640 px) or HIGH (15 fps, up to 1280 px) | Low or high quality |
| Output | Save As, copy (as a file, so chat apps get the animation), share; print or Google Lens for the frame on show | Save as a file, or copy |

**Both**

| | javil | Snipping Tool (Windows 11) |
|---|---|---|
| Size and install | One portable 16 MB `.exe` | Built into Windows (a Store app) |
| Trust and support | Unsigned (SmartScreen warns), tested only on NVIDIA graphics | Built into Windows, signed, maintained by Microsoft |

Snipping Tool details as of December 2026, from Microsoft's
[Snipping Tool guide](https://support.microsoft.com/en-us/windows/apps/use-snipping-tool-to-capture-screenshots),
[Microsoft Q&A](https://learn.microsoft.com/en-us/answers/questions/4017672/modify-default-recording-quality-of-snipping-tool)
(its recording quality, resolution and frame rate are fixed),
[the GIF export announcement](https://blogs.windows.com/windows-insider/2025/06/19/gif-export-in-snipping-tool-begins-rolling-out-to-windows-insiders/),
[this GIF guide](https://maketecheasier.com/record-screen-as-gif-snipping-tool/) and
[this guide](https://www.screensnap.pro/blog/snipping-tool-screen-recording-windows). They have not been measured
side by side.

## Requirements

- Windows 11. On older Windows, javil shows one message and exits.
- A GPU with a hardware H.264 encoder is recommended. Without one, javil uses the Windows software encoder, which
  works and uses more CPU.

## Install

1. Download `javil.exe` and put it anywhere you like.
2. Run it. The intro plays (see below), then Settings opens, and a tray icon appears (it may be under the `^`
   hidden icons arrow). The first time, a **JAVIL IS RUNNING** notification says so.

The `.exe` is not code-signed, so Windows SmartScreen may say "Windows protected your PC" and name an unknown
publisher. Choose **More info**, then **Run anyway**. Code signing needs a paid certificate and is not part of v1.

For the **CLIP SAVED** notification to appear, Windows notifications must be on (Settings > System >
Notifications).

## Intro

When you start javil yourself, a short intro plays before Settings opens. It does not play when javil starts with
Windows, or when you open Settings from the tray. Tick **SKIP INTRO** in Settings, under GENERAL, to turn it off: javil
then starts quietly into the tray, like it does with Windows, and Settings does not open.

- It is one of six pictures made from the Annunciation woodcut in your theme's colours (Monochrome on a first run), at
  random, and never the same one twice in a row:
  - **The Arch**: rays open in the arch round the name.
  - **The Press**: a roller inks the picture onto a page, then the name is stamped on.
  - **The Light**: a dark room that the dove lights up. The pointer carries a light of its own.
  - **The Altarpiece**: two carved doors, with a different cross in each panel, open on Gabriel and Mary.
  - **The Spoken Word**: close on the two of them, the words unroll letter by letter.
  - **The Manuscript**: a page writes itself, with a great J and a border of all the symbols.
- Once in 25 starts it is a 1642 engraving instead: Death with his hourglass, leaning on a stone that reads "Remember that
  you are dust, and to dust you shall return". Javil is carved above those words and "Memento Mori" is on a worn slab of the
  same stone, which sinks in when you press it.
- The Annunciation moves a little: Gabriel's wings sway and his hand points, the dove beats its wings in a slow light,
  Mary's head and arms stir, and clouds drift behind trees in the wind. The engraving stays still.
- Each of the six shows words of the angel Gabriel, from the Douay-Rheims Bible, with their verse. New ones appear every
  7 seconds, at random; click them for others.
- After about 2.5 seconds, click **Onward** (or press Enter): the name grows into the middle while the
  picture dissolves round it, then Settings opens.
- Esc skips straight to Settings. Alt+F4 closes the intro without opening Settings. Drag the picture to move the
  window. With Windows animation effects off, the picture is
  there at once and stays still.

## Use

- **Left-click the tray icon** to open the picker in Region mode. While recording, a left-click stops.
- **Right-click** for the menu: Record region, Record desktop region, Record window, Record full screen, Take
  screenshot, Record GIF, Open recordings folder, Settings, Quit. While recording, the top item is Stop recording.
- Or use the hotkeys below.

### The four modes

| Mode | What it records |
|---|---|
| Region | A rectangle you drag on one monitor. |
| Desktop region | A rectangle you drag anywhere on the desktop, including across monitors. |
| Window | One window, picked by clicking it. Keeps recording if the window is covered. The title bar and border are left out. |
| Full screen | One whole monitor, picked by clicking it. |

In the picker, press **1** to **4** or click the mode bar to switch mode. **Esc** cancels. For a region, drag, then
adjust it if needed (everything outside it is dimmed with small see-through copies of the close button's symbol, as it is
for screenshots): drag the handles on its edges and corners to resize it, or drag inside it to move it. Press
**Enter** or click **[ RECORD ]** to start.

While recording, a border marks the area and a small bar shows `REC` and the elapsed time with a **[ STOP ]** button
(and **[ DRAW ]**, see below). The border and the bar are never in the video.

With **WEBCAM** on in Settings, the camera is drawn into the video, in the corner and at the size you chose (in a
window recording, in the corner of the window). GIFs and screenshots never include it. While recording, the same
picture also sits on screen exactly where it is in the video, so you can see yourself; that copy is not recorded
(so the video never shows you twice), and clicks go straight through it. Turn off **SHOW ME ON
SCREEN** to keep the camera in the video without showing it on screen. If the camera is missing, in use, blocked
by Windows privacy settings or stops working, the clip is recorded without it, and the notification says so.

### Drawing while recording

While a recording runs you can draw on the recorded area, and the drawing goes into the video: viewers see the
circles, arrows, highlights and notes appear as you make them.

Click **[ DRAW ]** on the REC bar (`REC 00:42  [ DRAW ]  [ STOP ]`), or press the DRAW ON SCREEN key, **Alt+Shift+P**
by default. The key works in video recordings; in a GIF recording, use the button. `[ DRAW ]` stays highlighted while
you draw, and the screenshot editor's toolbar appears by the recorded area, with the same tools and options:

| Button | What it does |
|---|---|
| Draw | Freehand lines with four brushes (round, calligraphy, pencil, dither), size, colour, opacity and smoothness. |
| Marker | A flat marker, or a see-through highlighter. |
| Text | Click and type, in any installed font; Enter starts a new line. Ctrl+V pastes text. |
| Lines, arrows, shapes | Line, arrow, double arrow, rectangle, rounded rectangle, ellipse, triangle, diamond, star. Hold Shift for 45 degree lines and squares. |
| Eraser | Rubs out exactly what it passes over, or whole items. |
| Undo (Ctrl+Z) | Takes back the last change. Ctrl+Y (or Ctrl+Shift+Z) puts it back. |
| CLEAR | Removes every mark at once. One Undo brings them all back. |

The options are the screenshot editor's own: a colour picked here is picked there too, and the other way round.
While you draw, clicks outside the recorded area still reach the apps there.

To go back to using your apps, press **Esc**, click **[ DRAW ]** again, or press the DRAW ON SCREEN key. (If you are
typing text, the first Esc finishes the text.) The toolbar goes away, clicks and keys reach your apps again, and the
app you were typing in gets the keyboard back. What you drew stays, on screen and in the recording, until you undo
it, rub it out or CLEAR it. Click **[ DRAW ]** again to add more. **[ STOP ]** works while drawing too; text you are
typing goes into the video.

The marks are drawn into the recording itself, in every mode and in GIFs. In a window recording they stay on the
window when it moves. The toolbar, its menus, the eraser's ring and the drawing layer are never in the video or the
GIF. Marks are not kept after the recording ends, and in a GIF they are part of the frames, so the GIF editor cannot
take them off.

Recording a game, or never want it? Turn off **DRAWING WHILE REC.** in Settings. Recordings then have no
`[ DRAW ]`, the DRAW ON SCREEN key is not taken, and the recorder does no drawing work at all. The change applies from
the next recording.

### Default hotkeys

| Action | Hotkey |
|---|---|
| Record region | Alt+Shift+R |
| Record desktop region | Alt+Shift+D |
| Record window | Alt+Shift+W |
| Record full screen | Alt+Shift+F |
| Take screenshot | Print Screen |
| Record GIF | Alt+Shift+G |
| Stop recording | Alt+Shift+S |
| Draw on screen | Alt+Shift+P |
| Save replay | Alt+Shift+F10 |
| Mark a moment | Alt+Shift+M |

The Stop and Draw on screen hotkeys are only held while a video recording runs (Draw on screen only while
**DRAWING WHILE RECORDING** is on), so idle javil does not take Alt+Shift+S or Alt+Shift+P from other apps. Save replay is only registered while
**INSTANT REPLAY** is on, and Mark a moment only while a video recording runs or instant replay is on.

Any key works as a hotkey except Alt+F4, which closes windows. That includes a single key with no modifier, such as F9
or Insert. A single key is taken from every app for as long as javil holds it (always for the capture keys, only while
recording for Stop and Draw), so pick one you can do without.

If another app already holds a combination, javil still saves it and still reacts to it. It catches the key with a
keyboard listener and lets the key through, so the other app may react too. Settings tells you with
`ANOTHER APP ALSO USES THIS KEY. BOTH MAY REACT.` Pick a different combination if you want only one of them to act.
Windows keeps that listener from seeing keys typed into a game or program run as administrator, so such a key may do
nothing there. javil says so once, with a KEY IN USE BY ANOTHER PROGRAM message when it starts or when you change keys,
and writes the keys to `javil.log`. An Alt+Shift combination is rarely taken.

## Screenshots

<p align="center">
  <img src="docs/screenshot-editor.png" alt="javil's screenshot editor on a made-up desktop: a selected area marked up with four brush types, a highlighter stroke, a dashed rounded rectangle, a star, an arrow and the words Look here, with the engraved toolbar between Gabriel and Mary, the Draw options below it, and the rest of the screen dimmed by a grid of crosses" width="800">
</p>

Press **Print Screen** (or pick **Take screenshot** in the tray menu). The screen freezes and dims, and you mark up
the picture right there, over the frozen screen. No separate editor window, no extra app.

What it can do:

- **Four brushes:** round, calligraphy, pencil and dither, with size, colour, opacity and smoothing.
- **Marker and highlighter:** a flat marker, or a see-through highlighter that lets the text show through.
- **Text in any font:** every font on the PC, including ones you installed yourself, bold, italic, any size.
- **Nine shapes:** line, arrow, double arrow, rectangle, rounded rectangle, ellipse, triangle, diamond and star, with
  solid, dashed, dotted or dash-dot lines, three kinds of arrowhead, outline or filled.
- **Eraser, undo and redo.**
- **Six ways out:** save, copy, print, share through Windows, search with Google Lens, or close.
- **Your theme:** the toolbar and menus are drawn in the same colours, frame and lines as Settings.

- **Drag** an area, **click** a window, or press **Space** for the whole screen under the pointer (**Ctrl+A**: every
  screen). Esc or a right-click cancels.
- **Adjust the area** at any time, as in Lightshot: drag the handles on its edges and corners to resize it, or, with
  no tool picked, drag inside it to move it. The toolbar follows.
- A toolbar engraved like the Annunciation, with Gabriel at its left end and Mary at its right, appears under the area, or above it, or inside its bottom-right corner when
  the area fills the screen. Point at a button to see what it does.

| Button | What it does |
|---|---|
| Draw | Freehand lines, smoothed as you draw. |
| Marker | A flat marker, or a see-through highlighter. |
| Text | Click and type; Enter starts a new line, Esc or a click elsewhere finishes. Ctrl+V pastes text. |
| Lines, arrows, shapes | Line, arrow, double arrow, rectangle, rounded rectangle, ellipse, triangle, diamond, star. Hold Shift for 45 degree lines and squares. |
| Eraser | Rubs out exactly what it passes over, like a paint program: any drawing, shape or text, showing the picture underneath. Or whole items. |
| Undo (Ctrl+Z) | Takes back the last change. Ctrl+Y (or Ctrl+Shift+Z) puts it back. |
| Save (Ctrl+S) | A Save As window in `Screenshots` in your save folder, with a ready-made `javil-...png` name. |
| Copy (Ctrl+C) | Copies the image with your drawings (as a bitmap and as PNG), then closes the editor. Leaves no file, unless **KEEP COPIED ONES** is ticked on the [SCREENSHOTS page](#your-screenshots). |
| Print (Ctrl+P) | The print window, then the image fitted to the page. |
| Search similar (Ctrl+G) | Opens Google Lens in your browser, already searching by the image. |
| Share | Windows' share panel (Mail, Nearby Share, and apps such as X, WhatsApp or Instagram if installed). |
| Close (Esc) | Closes the editor. |

Choosing a tool opens its options under the buttons. Here are the Marker, Shapes and Text options, in the
Monochrome, Paper and Terminal themes:

<p align="center">
  <img src="docs/screenshot-menus.png" alt="Three toolbars with their options open, each over another of the crosses: Marker options in Monochrome, Shape options in Paper, Text options in Terminal" width="820">
</p>


- **Draw:** brush (round, calligraphy, pencil, dither), size, colour, opacity, smoothness.
- **Marker:** marker or highlighter, size, colour, opacity.
- **Text:** font (every font installed on the PC, including ones you added; each shown in its own typeface), size,
  bold and italic, colour, opacity.
- **Lines, arrows, shapes:** shape, line (solid, dashed, dotted, dash-dot), arrowhead (filled, open, thin), thickness,
  outline or filled, colour, opacity.
- **Eraser:** size, and parts or whole items.

Colours are twelve swatches plus **+** for any colour. Each tool's options are kept for next time. Right-click puts
the current tool down.

javil itself never goes online: Share uses Windows' own panel, and for Google javil writes a small page holding
the image to `%TEMP%\javil` and opens it in your browser, which sends the image to Google Lens. Those pages are
deleted an hour later.

**Print Screen and Windows:** Windows 11 can also use Print Screen to open its Snipping Tool. If both open, turn
that off in Settings > Accessibility > Keyboard > **Use the Print screen key to open screen capture**. If another
app holds Print Screen, javil's Settings says so; pick another key for TAKE SCREENSHOT there.

## GIFs

<p align="center">
  <img src="docs/gif-editor.png" alt="javil's GIF editor on a made-up desktop: the recorded area playing with the same drawings as the screenshot example, the timeline above it with pause, the frame strip, trim handles, the time and LOW and HIGH, and the toolbar with the Draw options below it" width="800">
</p>

Press **Alt+Shift+G** (or pick **Record GIF** in the tray menu) and pick the area the same way as for a screenshot:
drag an area, click a window (its area is recorded), or press **Space** for the whole screen. A dragged area waits
for you: resize it with its handles or drag inside it to move it, then press **Enter** or click **[ RECORD ]**. A border and a small `REC` bar show what is
being recorded; neither is in the GIF. Click **[ STOP ]** or press Alt+Shift+G again. It stops by itself at 30
seconds. **[ DRAW ]** on the bar lets you draw while it records, as for videos (see
[Drawing while recording](#drawing-while-recording)).

The GIF then plays in place, in the same editor as screenshots: the same toolbar, the same tools and the same
options. What you draw shows on every frame of the GIF.

A second bar, the timeline, sits on the other side of the area:

<p align="center">
  <img src="docs/gif-timeline.png" alt="The GIF timeline: a pause button, the frame strip with the trimmed ends greyed and a bracket at each end, 0:00.9 / 0:02.4, and LOW and HIGH with HIGH chosen" width="760">
</p>

| Part | What it does |
|---|---|
| Play / pause | Plays and pauses. **Space** does the same; **Left** and **Right** step one frame. |
| Frame strip | Click or drag to see a frame. Drag the dark handles at either end to trim the start and the end. |
| Time | Where you are in the kept part, and how long the GIF will be. |
| LOW / HIGH | LOW: 10 frames a second, at most 640 px wide or tall. HIGH (default): 15 frames a second, at most 1280 px. The choice is kept for next time. |

The buttons do the same as for a screenshot, with the GIF:

| Button | What it does |
|---|---|
| Save (Ctrl+S) | A Save As window in your save folder, with a ready-made `javil-...gif` name. |
| Copy (Ctrl+C) | Copies the GIF as a file (chat apps, mail and Explorer paste it animated), and the frame on show as a picture for apps that only take pictures. |
| Share | Windows' share panel, with the GIF. |
| Print (Ctrl+P), Search (Ctrl+G) | Print the frame on show, or search Google Lens with it. |

Making the GIF takes a few seconds, and the toolbar says how far along it is. Each frame gets its own 256 colours,
blended with error diffusion so gradients stay smooth. A frame identical to the one before it is merged into it, so a
pause where nothing on screen changes costs almost nothing; every other frame is stored whole, so a large, busy area
makes a big file (about 12 MB for 2.5 s of a busy 2560 x 1440 screen at HIGH). LOW or a smaller area makes it much
smaller. While you edit, the frames are kept in memory, compressed; nothing is
written to disk until you save, copy or share. Copy and share write the GIF to `%TEMP%\javil`, and javil deletes
GIFs there an hour later.

## Settings

Open Settings from the tray menu (or launch `javil.exe` a second time). Changes save instantly.

There are four pages: **CAPTURE** (recording, audio, camera, general, sounds), **REPLAY + KEYS** (instant replay, games,
keybinds), **CLIPS** ([what you recorded](#clips)) and **SCREENSHOTS** ([pictures and GIFs](#your-screenshots)). Click a page's name at the top or press Ctrl+Tab to switch; javil
opens the page you used last. The close button in the top right corner is one of 18 crosses and letters (among them the
Maltese, Jerusalem and Celtic crosses, the Chi-Rho, Alpha and Omega), another one each time javil starts. The arch beside it
is the theme in use; click it to show the others, and click one to
pick it. The newest clips are listed beside the picture. Drag the top strip to move the window. On a screen too short for
it, the mouse wheel scrolls everything below that strip.

On **CAPTURE** and **REPLAY + KEYS** the picture has the buttons you need most:

- **RECORD** does what the region key does. Settings minimises itself first, so it is not in the recording, and comes back
  if you close the picker without recording. While something is recorded, the button is **STOP** with the time so far.
- **SAVE REPLAY** saves the last minutes, as its key does. It is greyed out while no replay is running.
- **LAST CLIP** opens your newest clip in the picture's place, with [the same tools](#the-last-clip) as on **CLIPS**.
- The line at the top says what instant replay is doing, how many minutes it keeps and how much room the save folder's
  drive has. The buttons and the line follow javil once a second.

The picture moves gently. It stands still while Settings is minimised or covered, and when animations are off in Windows
(Settings > Accessibility > Visual effects).

**NOW PLAYING**, on the picture, is the recognised game that is running, whether instant replay is on or not. With more
than one, it is the game instant replay follows, else the one nearest the front. It is looked up every 3 seconds while
Settings is open.

The line beside the Javil name stays the same until you quit javil, and is a different one the next time javil starts:
short words of the angel Gabriel, or verses about being watched over, each with its verse in the Douay-Rheims Bible.

A setting with an arrow on each side steps through its choices. Click its name instead to open the whole list, which
scrolls with the mouse wheel or the Up and Down keys when it has more rows than fit. With the keyboard, Tab moves
between controls. Left and Right change a slider, a row of choices or a setting with arrows; Enter or Space opens the
list or the themes. Esc closes those, then Settings.

- **Resolution:** Original (default), 2160p, 1440p, 1080p, 720p, 480p. This caps the output height, keeps the aspect
  ratio and never upscales.
- **Frame rate:** 24, 30, 60 (default), 120. 120 is only offered when a monitor runs at 120 Hz or more.
- **Bitrate:** a slider from 5 to 100 Mbps in steps of 5 (default 15): the H.264 video bitrate the encoder aims for,
  whatever the size or frame rate. Drag it, or press Left and Right while it has focus. The figure, the
  what it is good for is shown as you drag. It is an average, so still screens use less. Higher keeps fast games sharper, with bigger files. Instant
  replay uses the same bitrate. Older settings files that chose Standard, High or Max keep the bitrate they had: it is worked out once from the old
  formula at your resolution and frame rate (for Original, your main monitor's size), rounded to 5 Mbps.
- **Drawing while recording:** **DRAWING WHILE REC.** (on by default) puts **[ DRAW ]** on the REC bar and holds
  the DRAW ON SCREEN key during video recordings (see [Drawing while recording](#drawing-while-recording)). Turn it off,
  for games for example, and recordings show no `[ DRAW ]`, the key is not taken and nothing extra is drawn. It
  applies from the next recording.
- **Audio:** Microphone, Application Sound (the audio of the programs you tick) and All System Sounds. All are off
  by default. Track 1 of a clip is always the full mix, which is what players and chat apps play.
  **SEPARATE TRACKS** (on by default) adds more tracks after it, for editors, in recordings and instant replay clips:
  see [Sound tracks](#sound-tracks). Turn it off to get the mix alone.
  The button under Application Sound opens a list of programs with tick boxes: **RECORDED WINDOW'S APP** (ticked
  by default), the programs playing sound right now, and any program you ticked earlier that is quiet at the moment.
  Click a row or press Space to tick it; the list stays open. Enter, Esc or a click outside closes it, and the choice
  is saved then. You can tick up to 8 programs; a 9th is refused with a note. The button shows **NO PROGRAMS**, the
  program's name, or the first name and **+ N MORE**. Unticking everything turns Application Sound off. A program
  that is not running when the recording starts is looked for every 2 seconds, and its sound is mixed in from the
  moment it appears; one that quits and starts again is picked up again. A program that runs inside another ticked
  program's process tree is recorded once, through the topmost one. If none of
  the ticked programs runs during the whole recording, the notification says so. All System Sounds includes every
  program, so it cannot be on together with Application Sound.
  The setting under Microphone picks **DEFAULT MICROPHONE** (whatever Windows uses) or one microphone by name. If
  the chosen one is not there when you record, the default is used and the notification says so.
  **TEST** listens to the chosen microphone for 15 seconds (or until STOP) and shows its level on the MIC
  LEVEL bar in the picture. If Windows has no microphone or its privacy settings block microphone access, a line in
  the picture says so.
  **NOISE SUPPR.** (noise suppression, off by default) cleans the microphone in recordings and in instant replay, on your PC, with
  DPDFNet, which runs on the machine learning engine that is part of Windows. It takes out fans, hum, hiss and key
  clicks, but not other people's voices, and it can slightly dull a voice that is already clean. A PC whose Windows
  can't run it, or whose processor is too slow, uses RNNoise instead: far lighter, but weaker at key clicks and other
  sudden noise (`javil.log` then says so). The recorded voice is mono, and only the cleaned version is kept, on its own
  track too with SEPARATE TRACKS. Other programs, such as Discord, still hear the microphone as it is. Changing it
  restarts a running replay that records the microphone, which empties its buffer. **LISTEN** records you for 5 seconds,
  then plays it back twice: BEFORE, as the microphone gave it, and AFTER, cleaned (WORKING, in between, takes a second
  or so). The sample stays in memory and is never saved.
- **Camera:** **WEBCAM** (off by default) draws your webcam into recordings. The setting under it picks a camera by
  name; until you pick one, javil uses the first camera it finds. **RES.** lists the sizes that camera offers
  (1280 x 720 by default). **TEST** shows the camera for 15 seconds, cropped as it will be recorded, with its size and
  frame rate, or says why it can't (no camera, in use by another app, blocked by Windows privacy settings). **ASPECT**
  is 16:9 (default), 4:3 or 1:1, **SIZE** is SMALL, MEDIUM (default) or LARGE, and the setting under it picks a
  corner (bottom right by default); its list previews the camera, live, where it would sit. **SHOW ME ON SCREEN** (on
  by default) also shows the camera on screen while you record.
- **Sessions:** **RECORD WHOLE SESSION** (off by default) records every game from start to end while instant replay is on, and
  **USE UP TO** (10 to 500 GB, default 50) is the room for them. When it is full, the oldest are deleted for good. See
  [Whole sessions](#whole-sessions).
- **Keybinds:** click a box, press the new combination. Esc cancels, Backspace clears. DRAW ON SCREEN (Alt+Shift+P
  by default) is the key for drawing while recording. MARK A MOMENT (Alt+Shift+M) is the one for
  [finding a moment again](#mark-a-moment).
- **Theme:** Monochrome (default), Blue Screen, Terminal, Radiation, Paper (light), Acid (bone and acid green) and Blood
  (black and red, with white text). Settings has a few more shades of each theme, for its picture, an Annunciation woodcut; the
  recording bar and the editors use the theme's three colours.
- **Save to:** the folder for clips.
- **Start with Windows:** off by default.
- **Skip intro:** off by default. When on, starting javil by hand shows no intro and does not open Settings; open
  Settings from the tray menu, or start `javil.exe` again.
- **Sounds:** short 90s PC style sounds, generated in code (no audio files), so you know what happened without
  looking. RECORD START and RECORD STOP are a bright two note ding, rising and then the same ding lower and falling.
  REPLAY SAVED is a small rising jingle, played the moment you press SAVE REPLAY (the clip keeps only what came
  before, so the jingle is never in it). SCREENSHOT is a camera shutter. GIF is a click and a film wind whirr when
  the recording starts, and the same in reverse when it stops. Each has its own slider from OFF (0) to 100 in steps
  of 10, default 60, and you hear the sound when you let go of the slider or step it with the arrow keys. The start
  sound finishes before the recording begins and the stop sound plays after the file is saved, so neither is in the
  video, even with ALL SYSTEM SOUNDS. While a video recording runs, the screenshot and GIF sounds stay silent, and
  the REPLAY SAVED jingle is skipped when replay was stopped to make way for a recording, so none of them can get
  into it. REPLAY SAVED also sets how loud the tick of [MARK A MOMENT](#mark-a-moment) is, and OFF turns that off too. Its changes apply at once, without restarting replay. If you had turned on the old save chime,
  its volume becomes RECORD STOP and REPLAY SAVED.
- **Encoder:** GPU (default) or CPU. GPU uses the graphics card's H.264 encoder (NVENC on
  NVIDIA, AMF on AMD, Quick Sync on Intel) and switches to the software encoder by itself if the card refuses. CPU
  always uses the Windows software encoder, which loads the processor more and may not keep up at high resolutions and
  frame rates.

Settings are stored in `%APPDATA%\javil\settings.ini`.

When a recording, replay or the picker fails, javil writes one line about it to `%APPDATA%\javil\javil.log`: the
step that failed and Windows' error code, nothing recorded and no file names. Click the RECORDING FAILED or REPLAY NOT
SAVED message to find the file. It never grows past 64 KB.

## Where clips go

`%USERPROFILE%\Videos\javil\`, unless you change it in Settings. A clip of a game goes in a folder of its own inside
that one, named after the game; anything else goes in the save folder itself. Files are named
`javil_2026-11-30_14-03-22.mp4`. The **CLIP SAVED** notification shows the name, length and size; click it to open
the folder with the file selected.

Which game a clip is of:

| Clip | Game |
|---|---|
| Record window | the window's program |
| Record region, desktop region or full screen | the game under the middle of the area when the recording starts |
| Instant replay, GAMES | the game being kept |
| Instant replay, AUTO | the game filmed when you save, or the last one filmed within the clip |
| Instant replay, DESKTOP | the game under the middle of the main monitor when you save |

Games are recognised as for [instant replay](#instant-replay), and one you added by hand counts too (its folder has the
name of its exe). Clips you already have stay where they are. If the game's folder can't be made, the clip goes in the
save folder.

[Whole sessions](#whole-sessions) go in a folder of their own, `Javil Sessions`, inside the save folder.

If the output is too large for the encoder, javil steps the resolution down (never wider than 4096 pixels), then the
frame rate, until it is accepted, and says so in the notification. Some graphics cards only take sizes that are
multiples of 16; javil then records a few pixels smaller without a note. Protected video (streaming services) records
as black. That is a Windows rule.

While recording, the PC does not sleep and the screen does not turn off. If you sign out, restart or shut down
during a recording, javil stops it and saves the clip first (Windows may show "Saving recording" for a moment).
Quitting javil from the tray menu while recording stops the recording and waits for the clip to be saved.

If a recording fails, the **RECORDING FAILED** notification says why when javil knows: for example the save folder
cannot be written, graphics capture is not available, or the Media Feature Pack is missing. Windows N editions do not
include it; install it from Settings > Apps > Optional features.

## Clips

The **CLIPS** page of Settings shows every `.mp4` in the save folder and one folder down, newest first, by game. A clip
that is still being written is left out until it is finished, and the list follows the folder within 3 seconds. Folders
that are links to other places are not opened.

<p align="center">
  <img src="docs/clips.png" alt="An open clip, with a plain gradient for its picture: COPY, FOLDER, DELETE and CLOSE above it, a 9:16 crop box on it, the icon for the larger view in its bottom right corner, three marked moments and the trim handles on the bar, and the sound tracks, crop, compress and save tools below" width="804">
</p>

- **Find:** pick a game on the left, and scroll with the mouse wheel. Rest the mouse on a clip and it plays there, without
  sound. **OPEN FOLDER** opens the save folder.
- **Watch:** click a clip, here or under **RECENT CLIPS** on the other pages. Click or drag on the bar to go elsewhere in
  it. **CLOSE** goes back to where you were. Minimising Settings closes the clip too.
- **Larger:** the icon with two arrows in the bottom right corner of the picture, or F, makes the clip and its bar as large
  as the screen, so that marked moments close together come apart. Trimming, **COPY** and **SAVE NEW CLIP** work there too.
  The same icon, F or Esc brings the other tools back, and your changes stay.
- **Zoom on the bar:** for a clip over 10 minutes, turn the mouse wheel over the bar to see a shorter part of it, down to 30
  seconds, around the pointer. The thin strip under the bar shows which part that is; drag it to see another. The bar follows
  the clip while it plays.
- **Sound tracks:** a clip with [several sound tracks](#sound-tracks) has a tick box for each. You hear the ticked ones; the
  file stays as it is, and [SAVE NEW CLIP](#save-a-copy-without-a-sound-or-shorter-or-smaller) makes a copy with only those. SILENT means there is nothing to hear on that track. A clip with one sound, or with a mix and a
  single other track, has one box.
- **COPY** puts the clip itself on the clipboard, to paste into a chat or a folder. With changes you have not saved, such as
  a trim or **UNDER 20 MB**, it saves them as a new clip first and copies that one; keep the clip open until it says
  COPIED THE NEW CLIP.
- **Marked moments** are small crosses on the bar. Click one to go there. See [Mark a moment](#mark-a-moment).
- **FOLDER** shows the file in Explorer.
- **DELETE** moves the clip to the Recycle Bin. It asks SURE? first; click again within 3 seconds. On a drive without a
  Recycle Bin, such as a network drive, nothing is deleted. Windows asks by itself when a clip is too large for the bin.

| Key | In the list | While a clip is open |
|---|---|---|
| Arrow keys | Choose a clip, or a game once you clicked one | Left and Right: one picture back or on. Up and Down: the marked moment before, or the next |
| Shift+Left, Shift+Right | | 10 seconds back or on |
| Ctrl+C | | Copies the clip |
| F | | Larger, or smaller again |
| Enter | Opens the clip | |
| Space | | Play or pause |
| I, O | | The kept part starts, or ends, at the picture on screen |
| Delete, twice | Moves the clip to the Recycle Bin | |
| Esc | Closes Settings | Makes a large clip smaller again, or closes the clip |

### Mark a moment

Press MARK A MOMENT (**Alt+Shift+M** by default) when something happens that you want to find again. It works while a video
recording runs and while instant replay keeps the last minutes. Replay answers with a short tick, as loud as REPLAY SAVED is
set; the REC bar says MARKED. Neither is in the video.

The clip then has a cross on its bar at each of those moments. A replay has the ones from the minutes it saves, and a copy
made with **SAVE NEW CLIP** the ones in the part it keeps. They are stored inside the `.mp4`, so they stay with it when you
move or rename it; other players ignore them. Clips from before 1.15.0 have none, and a clip that is already saved cannot get
more.

### Save a copy without a sound, or shorter, or smaller

The tools are under the picture of an open clip. **SAVE NEW CLIP** writes a new file beside the clip, named
`<name> edit.mp4`. The original is never changed.

To leave a sound out, such as your voice chat:

1. Open the clip.
2. Untick it under **SOUND TRACKS**.
3. Click **SAVE NEW CLIP**.

The other tools work together with that:

- **Trim:** drag the two handles on the bar, or press I and O. KEEPS shows the length that is left, 1 second at least.
- **Crop:** pick 16:9, 9:16, 1:1, 4:3 or FREE, then drag the box on the picture, or its corners.
- **Compress:** ORIGINAL keeps the clip's quality, CUSTOM has a slider for the size, and **UNDER 20 MB** never goes over
  20,000,000 bytes. Long clips get a smaller picture for it, and a very long one has to be trimmed first.
- **UNDO ALL CHANGES** puts everything back.

### The last clip

**LAST CLIP** on **CAPTURE** and **REPLAY + KEYS** shows the newest clip where the picture was, and the settings stay under
it. **CROP** and **SIZE** step through the same choices as above, or open as a list when you click the name; **SOUND** opens
the list of tracks to tick. Trimming, the marked moments, the box on the picture, the larger view, **DELETE**,
**SAVE NEW CLIP** and Ctrl+C work as on **CLIPS**. The eye
at the top right hides the clip and shows the picture and its buttons again; so does Esc.

### While a copy is saved

You can go on using Settings, or close it; the notification says when the clip is there. **CANCEL** stops it
and leaves no file. One clip is saved at a time. Leaving a clip with changes you have not saved asks SURE? first.

Clips that other programs made play too if Windows can read them. CANNOT OPEN means it can't.

## Your screenshots

The **SCREENSHOTS** page of Settings shows the screenshots and GIFs javil saved, newest first: every `javil-*.png` and
`javil-*.gif` in the save folder and in its `Screenshots` folder, where new ones go. Other pictures are left out, and so
are links.

- **Find:** pick ALL, SCREENSHOTS or GIFS on the left, and scroll with the mouse wheel. **OPEN FOLDER** opens the
  `Screenshots` folder.
- **Look:** click one to see it large; a GIF plays. Left, Right and the mouse wheel show the next one. **CLOSE** or Esc
  goes back.
- **COPY** copies it again, as the editor does. **FOLDER** shows the file in Explorer.
- **DELETE**, or the Delete key twice, moves it to the Recycle Bin, as for [clips](#clips).
- **KEEP COPIED ONES** (off by default): **Copy** in the screenshot and GIF editors also saves the picture in
  `Screenshots`. When off, a copied picture that you don't save leaves no file.

CANNOT OPEN means the file is damaged, or too large to show.

## Sound tracks

With **SEPARATE TRACKS** on (the default), clips with all system sound, which includes every instant replay, have these
tracks:

1. **Mix:** everything you hear, plus the microphone if it is on
2. **Mic:** only when the microphone is on
3. **Game:** recognised games
4. **Discord**
5. **Browser:** Chrome, Edge, Firefox, Brave, Opera, Vivaldi, Arc and Zen
6. **Other:** every other program

A track with nothing to play is silent. javil's own sounds are never recorded. Up to 16 programs are kept apart at once. Windows' own
sounds, anything past 16 programs, and the sounds of a program that started another one with its own track (Steam's, while
a Steam game runs) are in the mix only. Most video editors show the tracks as Audio 1, 2, 3 and so
on, in this order. A recording with Application Sound has the mix, then the microphone if it is on, then one track for
each ticked program.

**Game replays include Discord and browser sound** while SEPARATE TRACKS is on, in the mix too. Turn it off in Settings
to keep only the game and your microphone. It used to be off by default: if you
update from a version without these tracks, the first start turns it on once and, if instant replay is on, says so in a
notification. After that your choice stays.

Each track adds about 1.4 MB a minute.

## Instant replay

While a game is in front (or, with DESKTOP or AUTO below, as long as replay is on), javil keeps the last 5, 10 or 20 minutes on disk, or a custom 1 to 60 minutes. Press
**SAVE REPLAY** (**Alt+Shift+F10** by default) and the kept part is saved as an MP4 in your save folder, in the [game's own folder](#where-clips-go).

Games are recognised from their Steam, Epic, GOG, Xbox, Battle.net and Riot (League of Legends, VALORANT) installs. Roblox is recognised too.
Games can be added or removed in Settings, under GAMES on the REPLAY + KEYS page. It is off by default. **REFRESH**, beside **ADD GAME**, looks for games again, so
a game you just installed or ran shows up without restarting javil. The list also refreshes when you come back to
the Settings window.

Sound is every program's, each kind on [its own track](#sound-tracks), plus the microphone if **MIC IN REPLAYS** is on.
With **SEPARATE TRACKS** off, a game replay has only the game's own sound, plus that microphone. Replay needs a hardware (GPU) video
encoder.

MODE has three choices. **GAMES** films a recognised game's window, as above. **DESKTOP** films your main monitor all
the time, with all system sound (and the microphone if **MIC IN REPLAYS** is on), while INSTANT REPLAY is on. The sound
follows your default playback device when you change it, and javil's own sounds (such as REPLAY SAVED) are left out.
The games list is not used in that mode, and says so.

**AUTO** films your main monitor like DESKTOP and, within about 3 seconds of a recognised game coming to the front,
switches to just that game's window. When you leave the game it goes back to the monitor. It is one continuous replay: the video keeps the monitor's size (a game window of
another shape is fitted into it with bars), and one saved clip can hold both the desktop and the game. The sound is
every program's all the time; with **SEPARATE TRACKS** off, it is only the game's while the game is filmed. The games list works
as in GAMES, and the tray tooltip says whether AUTO is filming the game or the desktop.

Tick **WEBCAM IN REPLAYS** (off by default) to draw your webcam into replays too. It uses the camera, size and corner
you set under CAMERA, even if WEBCAM is off. Replay keeps running when the game loses focus, until the game closes (or
replay stops), so the camera, and its light, stay on until then, and it records you while the game is in the
background. With DESKTOP or AUTO the camera and its light stay on the whole time replay is on. It is never shown on screen during replay. If the camera can't be opened, or stops working, replay goes on
without it and tries again after 10 seconds, then 30, then every minute, up to 5 times in a game. While a replay holds the camera, Settings'
camera **TEST** may say it is in use.

The buffer lives in `%LOCALAPPDATA%\javil\replay\` and is deleted when replay stops. Settings shows the disk use (for
example about 3.9 GB for 20 minutes at 25 Mbps with five sound tracks). Replay won't start without enough free disk space.

Anti-cheat: javil only reads which program is in front (while Settings is open, also which programs have a window) and
waits for it to close. It never injects into, hooks or reads the memory of a game. Capture uses the same Windows screen capture as normal recordings.

Recordings and GIFs pause replay while they run (replay stops and lets go of the capture and the webcam), and replay
resumes afterwards.

### Whole sessions

With **RECORD WHOLE SESSION** ticked, under SESSIONS on **REPLAY + KEYS**, javil also records each game from start to end, and
you pick the clips out of it afterwards. It is off by default, and works while instant replay is on, in GAMES or AUTO.
**SAVE REPLAY** works as before.

- **What is recorded:** only the game, with the picture, bitrate, sound tracks, microphone and webcam of your replays. With
  **SEPARATE TRACKS** on that is every program's sound, voice chats included. The desktop is never in it: when AUTO films
  another window, the session has a cut there and goes on once the game is back.
- **When it ends:** when the game closes, or when replay stops, for example for a recording or a changed setting. If the game
  still runs when replay starts again, that is a new session. A session under 1 minute is not kept.
- **Watch it:** pick SESSIONS on the left of [CLIPS](#clips), where it is a few seconds after the game closes. It opens like a
  clip, with your [marked moments](#mark-a-moment). Zoom in on the bar to find a place in it. Sessions are not in ALL CLIPS,
  RECENT CLIPS or LAST CLIP.
- **Make a clip of it:** trim it and click **SAVE NEW CLIP**. The clip goes in the game's own folder, named after the time
  that part was recorded, and the session stays as it is.

**USE UP TO** is the room all sessions together may take, 10 to 500 GB (50 by default). The line under it says about how many
hours that is. When it is full while a session records, **the oldest sessions are deleted for good**, not moved to the Recycle
Bin. To keep one, save a clip of it, or rename it or move it out of its folder: javil only deletes sessions it made that still
have their own name and place. The one open in Settings is skipped. Making the room smaller deletes nothing until the next
session records.

A session also ends when it fills that room alone, when the drive has less than 5 GB left (or less than replay itself
needs), or when it can't be written. A notification says which; replay goes on, and nothing is deleted for a full drive.

The files are `Javil Sessions\<game>\javil_2027-01-02_20-15-00 session.mp4` in the save folder. While one is being recorded it
ends in `.part`, with a small `.marks` file beside it. If javil or the PC stops in the middle, it is finished the next time
javil starts, without its last seconds.

## Resource use

Measured on one Windows 11 desktop with an NVIDIA graphics card, a 1440p monitor and the hardware H.264 encoder.

| | Measured |
|---|---|
| Executable size | 15.7 MB (16,418,304 bytes), 11.3 MB of it the noise filters' data |
| Noise suppression, while the microphone is recorded | about 20 % of one CPU core and 50 MB of private bytes |
| Idle: CPU time used over 60 s | none (the total does not change) |
| Idle: private bytes | about 2 MB (1.8 to 2.3 MB) |
| Idle: threads | 1 (Windows briefly adds up to 3 or 4 after start-up) |
| Idle after 3 recordings and 3 Settings sessions | same as above |
| Recording, full screen 1440p at 60 fps | 1 to 3.6 % of one CPU core in the recorder process |
| Recording: private bytes | about 200 MB, released when it stops |
| Settings open | about 70 MB, released when it closes |
| Settings open, its picture moving | 2 to 8 % of one CPU core; none while it is minimised or covered |

Memory figures are private bytes (`Get-Process` PrivateMemorySize64, Process Explorer's Private Bytes). Task
Manager's Memory column shows a different measure (the private working set), so its numbers will not match these.

How it stays small: the resident tray process only uses basic Windows APIs. Capture, encoding, the picker and the
Settings window run in short-lived copies of the same `.exe` that exit when they finish. Nothing polls while idle,
and the tray process uses no keyboard hook unless another app holds one of your hotkeys: hotkeys are registered with
Windows, and only for a combination Windows refuses does the tray add a low-level keyboard listener, removed again
when that hotkey is released or changed (Settings uses a hook only while a key box waits for a new combination). `scripts\idle-check.ps1` checks these numbers.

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
`javil_tests.exe`. The CRT is linked statically. `javil_probe.exe` is a build output only; give it to testers
alongside `javil.exe` (see `docs/gpu-test-checklist.md`).

## Diagnostics

`javil.exe` has a few command-line modes for testing. None of them is needed for normal use.

| Command | What it does |
|---|---|
| `javil.exe --settings [--intro [--scene <annunciation\|dust>]] [--line <n>]` | Opens Settings (as the tray menu does); with `--intro`, the intro plays first, with `--scene` that picture instead of a random one. `--line` picks the line beside the Javil name (0 to 18). |
| `javil.exe --shot` | Takes a screenshot, as Print Screen does. |
| `javil.exe --gif` | Records a GIF, as Alt+Shift+G does. Run again while recording, it stops the recording. |
| `javil.exe --autostart` | Starts the tray without the intro, as Windows does at sign-in when Start with Windows is on. |
| `javil.exe --record <region\|desktop\|window\|screen>` | Runs the picker and records, as a hotkey does. |
| `javil.exe --record <mode> --target <spec> --seconds <n> --out <file.mp4> [--fps <n>] [--res <original\|2160\|1440\|1080\|720\|480>] [--quality <standard\|high\|max>] [--bitrate <mbps>] [--software] [--mic] [--system] [--app <exe>]... [--app-pid <pid>] [--settings <ini>]` | Records without the picker or any window. `--app <exe>` can be repeated (up to 8) to record several programs; a full path is cut to its file name. `<spec>` is `monitor:<i>`, `rect:<l>,<t>,<r>,<b>` or `window:<hex hwnd>`. `--quality` sets the bitrate for this run: standard, high or max are 15, 25 or 40 Mbps. `--bitrate <mbps>` sets it directly (5 to 100, in steps of 5). `--software` uses the CPU encoder for this run, as the CPU (SOFTWARE) setting does. Prints `saved=<path> out=<W>x<H> fps=<n> warnings=<hex> audio=<0\|1> encoder=<gpu\|cpu>` (the encoder that ran), or `failed hr=<hex> warnings=<hex>` (exit code 3); exit code 5 means Media Foundation is missing. `--settings <ini>` reads the sound, SEPARATE TRACKS and other settings from that file instead of your `settings.ini` (never written); an empty file means the defaults. |
| `javil.exe --replay-test (--pid <pid> \| --desktop [--monitor <i>] [--exclude-pid <pid>] \| --auto [--game-at <s> --pid <pid>] [--desktop-at <s>] [--exclude-pid <pid>]) --minutes <n> --buffer <dir> --save-after <s> --out <file.mp4> [--settings <ini>] [--sessions-root <dir>]` | Instant replay without the tray: buffers that process's window (or, with `--desktop`, the main monitor or monitor `<i>` with all system sound, leaving out the sounds of process `<pid>` and its children when `--exclude-pid` is given; with `--auto`, the main monitor as `--desktop`, then process `<pid>`'s window letterboxed into the same video from `--game-at` seconds on, and the main monitor again from `--desktop-at` seconds on) in `<dir>`, saves the last `<n>` minutes to the file after `<s>` seconds and stops. `--sessions-root` records the whole session in that folder too. `--settings <ini>` is read as for `--record`. Prints `saved=<path> ms=<n> bytes=<n>`, or `failed state=<n> hr=<hex>` (exit code 3). |
| `javil.exe --record-gif <file.gif> --target rect:<l>,<t>,<r>,<b> --seconds <n> [--low]` | Records a GIF of that area without the editor and writes it at HIGH (or LOW). Prints `saved=<path> frames=<n> written=<n> out=<W>x<H> fps=<n> ...`, or `failed...` (exit code 3). |
| `javil.exe --pick <mode> [--out <file>] [--capturable]` | Runs the picker only and prints what was picked. `--capturable` lets screenshots show the overlay. |
| `javil.exe --export <clip> [--from <ms>] [--until <ms>] [--crop <l>,<t>,<r>,<b>] [--tracks <1 or 0>,...] [--size <original\|custom:<bytes>\|share>] [--quiet]` | Saves that part of a clip beside it as `<name> edit.mp4`, as SAVE NEW CLIP does. `--crop` is in the clip's own pixels. `--tracks` has a 1 or 0 for each of its sound tracks, the mix first. `share` is UNDER 20 MB. `--quiet`, last, shows no notification. |
| `javil.exe --finish-sessions [<folder>]` | Finishes the [sessions](#whole-sessions) that were cut off by a crash, in that `Javil Sessions` folder, or in the save folder's. The tray does this by itself when it starts. Exit code 3 means one could not be finished. |
| `javil.exe --render-test <file.png> --theme <key> --scale <f>` | Draws the widget sampler into a PNG. |
| `javil.exe --render-settings <file.png> --theme <key> --scale <f> [--page <capture\|replay\|clips\|screenshots> [--open]] [--sample] [--sessions] [--themes]` | Draws a page of the Settings window into a PNG; `--open` with a clip or a picture open, `--sample` fills in made-up games and clips, `--sessions` with it shows made-up sessions on CLIPS, `--themes` shows every theme's arch. |
| `javil.exe --render-shot <file.png> --theme <key> --scale <f> [--tool <draw\|marker\|text\|shape\|eraser\|fonts>]` | Draws the screenshot editor over a made-up screen, with that tool's options open, into a PNG. With `eraser`, parts of the sample drawings are erased. |
| `javil.exe --render-gif <file.png> --theme <key> --scale <f> [--tool <draw\|marker\|text\|shape\|eraser>]` | The same for the GIF editor, over a made-up recording. |
| `javil.exe --render-intro <file.png> --theme <key> --scale <f> --ms <n> [--hover <0..1>] [--zoom-ms <n>] [--quote <i>] [--scene <arch\|press\|light\|altarpiece\|spoken\|manuscript\|dust>] [--press <0..1>] [--work <w>x<h>]` | Draws one frame of the intro, `--ms` after it opened (3100 and later: all there), into a PNG. `--press` is for `dust`, `--work` the size of the screen it is for. |

Theme keys: `mono`, `bluescreen`, `terminal`, `radiation`, `paper`, `acid`, `blood`. The `warnings` value is the sum of the
notification bits in `src/core/format.h`.

## Licences

javil is released under the MIT License. See `LICENSE`.

javil embeds IBM Plex Mono (regular and bold) and Departure Mono under the SIL Open Font License 1.1. See
`THIRD_PARTY_NOTICES.md`, `res/fonts/IBMPlexMono-LICENSE.txt` and `res/fonts/DepartureMono-LICENSE.txt`. The Settings background art comes from Pixabay under the Pixabay Content
License. The Javil wordmark and the intro's "Onward" and "Memento Mori" are set in Jacquard 24 (SIL Open Font License 1.1), and the
quotes in the intro and Settings are from the Douay-Rheims Bible (public domain). Noise suppression uses
DPDFNet (Apache License 2.0) and RNNoise (BSD 3-Clause). See `THIRD_PARTY_NOTICES.md`.
