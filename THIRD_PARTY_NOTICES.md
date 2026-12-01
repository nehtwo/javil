# Third-party notices

javil's own code and artwork are the project's. The executable embeds the following third-party components, each
under its own licence.

## IBM Plex Mono (regular and bold)

- **Used for:** the interface font.
- **Files:** `res/fonts/IBMPlexMono-Regular.ttf` and `res/fonts/IBMPlexMono-Bold.ttf` (official TrueType files from
  the IBM Plex releases, unmodified), embedded in `javil.exe` as resources and loaded privately at run time.
- **Author:** IBM Corp.
- **Source:** https://github.com/IBM/plex
- **Licence:** SIL Open Font License 1.1. Full text: `res/fonts/IBMPlexMono-LICENSE.txt`

The fonts are registered in memory for javil's own windows only. They are not installed into Windows.

## Annunciation artwork

- **Used for:** the intro's picture, the dithered picture behind the Settings window, and the README banner
  (`docs/banner.png`).
- **File:** `res/backdrop.bin`, a 452 x 639 tone map (16 grey levels) made from the 1280 px PNG by
  `scripts/make-backdrop.ps1`. javil dithers it into the current theme's colours when it draws a window.
- **Original:** "Annunciation with Virgin Mary and Gabriel" line art, uploaded to Pixabay by GDJ.
- **Source:** https://pixabay.com/vectors/virgin-mary-annunciation-madonna-6370414/
- **Licence:** Pixabay Content License (https://pixabay.com/service/license-summary/). Free to use and modify,
  attribution not required.

## Jacquard 24 (lettering only)

- **Used for:** the Javil wordmark (Settings header, intro and the README banner) and the intro's "Onward".
- **Files:** `src/core/wordmark.cpp` holds the two words as pixel grids read off the font's own 43-per-em pixel grid;
  the font file itself is not included.
- **Author:** The Soft Type Project Authors.
- **Source:** https://github.com/scfried/soft-type-jacquard
- **Licence:** SIL Open Font License 1.1.

## Douay-Rheims Bible

- **Used for:** the angel Gabriel's words in the intro (`src/core/gabriel.cpp`), from Luke 1 and Daniel 8 and 9.
- **Text:** the Douay-Rheims Bible, Challoner revision, as published at https://www.drbo.org.
- **Licence:** public domain.
