#include "settings_app/backdrop_art.h"

#include <memory>
#include <optional>

#include "ui/gfx.h"
#include "ui/resource_ids.h"

namespace javil {

namespace {
std::optional<ToneMap> load_art(int id) {
  const void* data = nullptr;
  DWORD size = 0;
  return load_rcdata(id, data, size) ? parse_tone_map(data, size) : std::nullopt;
}
}  // namespace

const ToneMap* backdrop_art() {
  static const std::optional<ToneMap> art = load_art(IDR_BACKDROP);
  return art ? &*art : nullptr;
}

ArtMotion* backdrop_motion() {
  static const std::unique_ptr<ArtMotion> moving = backdrop_art() ? std::make_unique<ArtMotion>(*backdrop_art()) : nullptr;
  return moving.get();
}

const ToneMap* dust_art() {
  static const std::optional<ToneMap> art = load_art(IDR_DUST);
  return art ? &*art : nullptr;
}

const ToneMap* fools_art() {
  static const std::optional<ToneMap> art = load_art(IDR_FOOLS);
  return art ? &*art : nullptr;
}

}  // namespace javil
