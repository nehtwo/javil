#pragma once
// The Annunciation woodcut's slow movement: wings, hand, dove and its light, Mary's head and arms, trees and clouds. The
// picture's tones are bent a few pixels and then dithered as always, so it stays the same woodcut.
#include <cstddef>
#include <cstdint>
#include <memory>
#include <vector>

#include "core/backdrop.h"
#include "core/resolution.h"

namespace javil {

class ArtMotion {
 public:
  // Map pixels; nothing outside moves.
  static constexpr RectI kBox{240, 545, 726, 1012};
  static constexpr int kFrameMs = 66;

  explicit ArtMotion(const ToneMap& t);  // another picture than that one stands still
  ~ArtMotion();

  void at(double seconds);  // 0 is the still picture; the movement grows out of it
  float tone(int x, int y) const;  // 0 (bare paper) .. 1 (solid ink); clamps x and y into the map
  int w() const { return map_.w; }
  int h() const { return map_.h; }

 private:
  struct Plan;
  ToneMap map_;
  std::unique_ptr<Plan> plan_;
  double at_ = 0;
  std::vector<float> still_, now_;  // of kBox; empty: it does not move
};

// Brings cells from art_cells or backdrop_cells, called with the same numbers, to where the picture is now.
void move_art_cells(std::vector<uint8_t>& cells, const ArtMotion& a, int x, int y, int cols, int rows, bool light_ground);
void move_backdrop_cells(std::vector<uint8_t>& cells, const ArtMotion& a, int cols, int rows, float strength);

}  // namespace javil
