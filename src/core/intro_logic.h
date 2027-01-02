#pragma once
// The start-up intro's timing and the drawing of its rare picture, free of any window or graphics API so it can be tested.
// The intro usually shows one of six pictures of the Annunciation, another one each time (core/intro_plates.h). Once in
// 25 it is Death with his hourglass instead, leaning on a stone; the quote cut into it is part of the picture. Its button
// is a slab carved as a (pretend) loading bar: clicked, the view zooms to the wordmark while the rest dissolves to the
// base colour; then Settings opens.
#include <cstdint>
#include <optional>
#include <string_view>
#include <vector>

#include "core/resolution.h"

namespace javil {

inline constexpr int kIntroLoadMs = 2500;     // by now it can be clicked
inline constexpr int kIntroPressMs = 130;     // the Dust picture's slab sinks when clicked
inline constexpr int kIntroOnwardMs = 450;    // "Onward" dithers in after that
inline constexpr int kIntroQuoteMs = 7000;    // a new quote this often
inline constexpr int kIntroQuoteFadeMs = 350; // a new quote dithers in
inline constexpr int kIntroZoomMs = 1600;     // zoom to the wordmark while the rest dissolves
inline constexpr int kIntroHoldMs = 650;      // the wordmark alone
inline constexpr int kIntroOutMs = 350;       // the wordmark dissolves, then Settings opens

// The art's aspect ratio (the source woodcut is 905 x 1280).
inline constexpr int kArtW = 905, kArtH = 1280;

struct PixelWord;

// Six pictures of the Annunciation (core/intro_plates.h), and the rare one.
enum class IntroScene { Arch, Press, Light, Altarpiece, Spoken, Manuscript, Dust };
inline constexpr int kPlateCount = 6;
std::wstring_view intro_scene_name(IntroScene s);
std::optional<IntroScene> parse_intro_scene(std::wstring_view s);
// The Dust picture's cells, in px, in a window this wide: about 450 across, the banner's grain.
int intro_dot(int window_w);
struct IntroPlaces {
  int logo_t = 0, tablet_t = 0;
};
IntroPlaces intro_places(int h);
// Dust for one in 25 values of `random`, or else one of the six other than `last` (-1: none yet).
IntroScene next_intro_scene(int last, uint32_t random);

// Where things sit on the Dust picture, as shares of its width and height, all on the face of the stone: the wordmark at
// its top, the picture's own quote under it and, at its foot, the slab.
inline constexpr float kDustLogoWidth = 0.50f;
inline constexpr float kDustLogoTop = 0.503f;
inline constexpr float kDustTabletTop = 0.869f;
inline constexpr float kDustTabletWidth = 0.565f;
inline constexpr float kDustTabletHeight = 0.088f;
inline constexpr int kTabletMinCells = 237;  // fewer across would leave less than a cell for a pixel of its words

float ease_in_out(float t);  // smoothstep-like, 0..1 -> 0..1
float ease_out(float t);     // cubic

// A screen of `hz` shows a new picture every so many of its refreshes, `least_ms` or more apart, so that each is up equally
// long. Returns how long after a picture's refresh the wait for the next one's may end: half a refresh short of it.
double frame_wait_ms(double hz, double least_ms);

// Pretend loading: 0 at 0 ms, 1 at kIntroLoadMs, eased, with two short pauses so it reads as work being done.
float load_progress(int64_t ms);

// The hover amount (0..1) moved toward 1 while hovered, toward 0 otherwise; settles in about a quarter second.
float approach_hover(float hover, bool hovered, int dt_ms);
// Window size for a work area: as tall as 88 % of it (and as wide as 92 %), at the art's aspect ratio, in whole
// dither cells of `dot` px.
Size intro_window_size(Size work, int dot);

// Wordmark unit (px per font pixel) for an intro `width` px wide: as large as fits `share` of it, at least 1.
int intro_logo_unit(int width, int word_w, float share);

// The zoom after the click, at time t (0..kIntroZoomMs): scale about the wordmark's centre, and how far the
// centre has moved to the window's centre (0..1). The dissolve's coverage of the rest of the picture (0..1).
struct ZoomState {
  float scale = 1.0f;
  float travel = 0.0f;
  float dissolve = 0.0f;
};
ZoomState zoom_state(int64_t t, float end_scale);
// The end scale: the wordmark grows to 86 % of the window width (never smaller than it was).
float zoom_end_scale(int window_w, int logo_w);

// The Dust picture's button, a slab carved from the stone itself, worn at the edges, that reads
// "Memento Mori". Cells: 0 the picture shows through, 1 ink, 2 bare stone.
struct TabletLook {
  float progress = 1.0f;  // carved so far, from left to right
  float word = 1.0f;      // the words, dithering in
  float hover = 0.0f;     // pointed at: it stands out further
  float press = 0.0f;     // 1: sunk into the stone
  int ox = 0, oy = 0;     // where it stands in the picture's cells, so that its dither lines up with theirs
};
struct TabletCells {
  int w = 0, h = 0;
  int word_l = 0, word_t = 0, word_w = 0, word_h = 0;
  std::vector<uint8_t> px;
};
TabletCells tablet_cells(const TabletLook& look, int w, int h);
// The wordmark on the Dust picture, sunk into the stone by the same chisel and as worn as the slab: 1 where inked. It is
// cols x rows cells with `pad` more all round, for the grime about it. (ox, oy): where the letters stand in the art's cells.
struct CutCells {
  int w = 0, h = 0, pad = 0;
  std::vector<uint8_t> px;
};
// The cell it is drawn in, `unit` window px to a font pixel: the art's, or finer where that is too coarse for the letters.
int cut_word_dot(int unit, int art_dot);
CutCells cut_word_cells(const PixelWord& word, int cols, int rows, int ox, int oy);
// The slab's cell size in a window that wide: the picture's own, or finer where its words need it.
int tablet_dot(int window_w, int art_dot);

// The slab as a button: it sinks while held, springs back when let go of elsewhere, and opens once it is all the way in.
struct TabletPress {
  float amount = 0.0f;
  bool held = false, chosen = false;
  void down() { held = true; }
  void up(bool over);
  void choose() { chosen = true; }  // Enter or Space
  float target(bool over) const { return chosen || (held && over) ? 1.0f : 0.0f; }
  bool moving(bool over) const { return amount != target(over); }
  void step(bool over, int dt_ms, bool animate);
  bool go() const { return chosen && amount >= 1.0f; }
};

}  // namespace javil
