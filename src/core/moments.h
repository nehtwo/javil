#pragma once
// The moments marked while a clip was recorded (MARK A MOMENT): kept inside the clip file, in a box of javil's own
// (own_box.h), and the arithmetic on them. All times are ms from the clip's start, ascending.
#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>
#include <vector>

namespace javil {

inline constexpr size_t kMostMoments = 10'000;
inline constexpr int64_t kMomentGraceMs = 2000;

// The whole box: u32 size, 'uuid', the 16 id bytes, u8 version (1), u16 count, then a u32 each. Sorted, each once, the
// newest kMostMoments. Empty for none.
std::vector<uint8_t> moments_box(std::vector<int64_t> ms);
std::vector<int64_t> parse_moments(const uint8_t* box, size_t n);  // empty when it is not ours or malformed
bool append_moments(const std::wstring& path, const std::vector<int64_t>& ms);  // append_own_box; none: does nothing
std::vector<int64_t> read_moments(const std::wstring& path);

// Those in [from, to), counted from `from`. One up to `grace` after the end goes on the last ms: a clip that is saved
// right after the key was pressed ends a little before the press.
std::vector<int64_t> moments_within(const std::vector<int64_t>& ms, int64_t from, int64_t to, int64_t grace = 0);

// The next (dir 1) or the previous (-1) one from `at`, within [from, to]. `playing`: a second more counts as being on one,
// so that going back again and again gets further back.
std::optional<int64_t> step_moment(const std::vector<int64_t>& ms, int64_t from, int64_t to, int64_t at, int dir, bool playing);
// The one the clip is at, or -1.
int moment_at(const std::vector<int64_t>& ms, int64_t at);

}  // namespace javil
