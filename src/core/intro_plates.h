#pragma once
// The start-up intro's six pictures of the Annunciation, drawn cell by cell in ink and paper, free of any window or graphics
// API so they can be tested. Each opens in its own way, then shows the Javil wordmark, Gabriel's words with their verse
// and an "Onward" button, and leaves by dissolving into the wordmark.
#include <array>
#include <cstdint>
#include <vector>

#include "core/art_motion.h"
#include "core/backdrop.h"
#include "core/intro_logic.h"
#include "core/resolution.h"

namespace javil {

struct PixelWord;

struct PlateView {
  double s = 0;          // seconds since the intro opened
  double quote_s = 1e6;  // and since these words took the place of others; more than `s` for the first ones
  int quote = 0;
  bool pointed = false;  // at the button
  float light = 0;       // the Light: how bright the pointer's own light is, 0..1, and where, in cells
  float light_x = 0, light_y = 0;
  double out_s = -1;     // seconds since Onward was chosen; negative: not yet
};

class IntroPlate {
 public:
  // cols x rows cells. Without the art the picture stays bare paper.
  IntroPlate(IntroScene scene, int cols, int rows, const ToneMap* art);

  // Takes over the moving part of the picture.
  void move(const ArtMotion& a);
  // One flag per cell, 1 inked.
  const std::vector<uint8_t>& draw(const PlateView& v);

  // Where a click opens Settings, and where it asks for other words, in cells, as last drawn.
  RectI button() const { return button_; }
  RectI words() const { return words_; }
  int cols() const { return w_; }
  int rows() const { return h_; }

 private:
  struct Piece {  // the tones of one part of the picture at one size
    float sx = 0, sy = 0, step = 0;
    int w = 0, h = 0;
    int x = 0, y = 0;  // where it is in the window: that sets its dither
    bool lit = false;  // light falls on it: `bright`, 0..1, is kept instead of `ink`
    uint32_t moved = 0;
    std::vector<uint8_t> ink;
    std::vector<float> bright;
  };
  struct Ray {
    int at;
    float reach, edge;
  };

  float u(float design) const { return design * unit_; }
  int r(float design) const;
  void set(int x, int y, bool ink);
  void rect(int x, int y, int w, int h, bool ink);
  void frame(int x, int y, int w, int h, bool ink, int thick = 1);
  void trim(int x, int y, int w, int h, bool ink);
  void edge(bool ink = true);
  const Piece& piece(int slot, float sx, float sy, float step, int x, int y, int w, int h, bool lit);
  void fill_tones(Piece& p, int l, int t, int r, int b) const;
  // The picture from map point (sx, sy), `step` map pixels to a cell, where `shown(x, y)` says so.
  template <class Shown>
  void art(int slot, float sx, float sy, float step, int x, int y, int w, int h, Shown shown);
  void art(int slot, float sx, float sy, float step, int x, int y, int w, int h);
  void word(const PixelWord& bits, int x, int y, int k, bool ink, int halo = 0, int from = 0, int to = 1 << 20);
  // The same for Javil's name, which stays when the rest goes. Font column `from` is at x.
  void name(int x, int y, int k, bool ink, int halo = 0, int from = 0, int to = 1 << 20);
  void leave(double s);
  void symbol(int s, int x, int y, int k, bool ink);
  void small_symbol(int s, int x, int y, bool ink);
  void letter(wchar_t c, int x, int y, int k, bool ink);
  void line(std::wstring_view s, int x, int y, int k, bool ink);
  enum class Align { Left, Centre };
  // Gabriel's words in a box, from the top or (`middle`, `low`) where said, as far as `letters`. Returns the block.
  enum class Stand { Top, Middle, Low };
  RectI say(const PlateView& v, RectI box, int most, bool ink, Align al, Stand st, bool with_ref, int letters = 1 << 20);
  void onward(const PlateView& v, float cx, float y, float w, float h, bool ink = true);
  template <class F>
  void fade(double t, double from, double over, F f);
  float words_in(const PlateView& v) const;

  void draw_arch(const PlateView& v);
  void draw_press(const PlateView& v);
  void draw_light(const PlateView& v);
  void draw_altarpiece(const PlateView& v);
  void draw_spoken(const PlateView& v);
  void draw_manuscript(const PlateView& v);
  void make_doors();

  IntroScene scene_;
  int w_, h_;
  float unit_;  // cells to a design pixel
  float a_ = 1;  // what is drawn now has dithered in this far
  std::vector<uint8_t> px_;
  std::vector<float> map_;  // the art's tones, where the movement has brought them
  uint32_t moved_ = 1;
  std::array<Piece, 4> pieces_;
  std::vector<Ray> rays_;
  std::vector<float> from_dove_;  // the Light: how far each cell is from it
  std::vector<uint8_t> doors_;
  std::vector<uint8_t> still_, leaf_shape_, dove_shape_;  // the Altarpiece: all that never changes, and where its pictures show
  RectI button_{}, words_{};
  struct NamePart {
    int x, y, k, from, to;
  };
  std::vector<NamePart> name_;  // as last drawn
  bool name_ink_ = true;
  std::vector<float> glow_;  // the same for the Light, as brightness: a dithered room would break into squares as it grows
  int bare_ = -1;  // 0 or 1: the Light's room is all paper or all ink, to find out what is drawn over it
  std::vector<uint8_t> left_;   // once Onward was chosen: the picture of that moment, without the name's letters
};

// Seconds from Onward to Settings: the name grows into the middle while the rest dissolves, stands alone and then goes too.
inline constexpr double kPlateMelt = kIntroZoomMs / 1000.0, kPlateAlone = kIntroHoldMs / 1000.0, kPlateGone = kIntroOutMs / 1000.0;
inline constexpr double kPlateOut = kPlateMelt + kPlateAlone + kPlateGone;
inline constexpr double kPlateOpen = 3.1;  // by now everything is there

// The six pictures' window: whole cells of plate_cell() px. Two are wide, the others have the art's shape.
bool plate_is_wide(IntroScene scene);
int plate_cell(int window_w, IntroScene scene);
Size plate_window_size(Size work, IntroScene scene);

}  // namespace javil
