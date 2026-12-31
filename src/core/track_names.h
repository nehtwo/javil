#pragma once
// Which sound track of a clip is which. MP4 players show no such names, so javil writes them itself: one `uuid` box
// (an id of javil's own) after the finished file's last box, which every player skips. Win32 file calls, no Media
// Foundation.
#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

namespace javil {

// The whole box: u32 size, 'uuid', the 16 id bytes, u8 version (1), u8 count, then per name u8 length and UTF-8. A name
// over 255 bytes is cut at a character. Empty for no names or more than 255.
std::vector<uint8_t> track_names_box(const std::vector<std::wstring>& names);
// The names in a box of n bytes, in track order (the mix first). Empty when it is not ours or malformed.
std::vector<std::wstring> parse_track_names(const uint8_t* box, size_t n);

// Adds the box at the end of a finished MP4. Only box headers are read. False, with the file as it was, when its boxes
// do not end exactly at the end of the file (one still open, or cut short), or when it cannot be written.
bool append_track_names(const std::wstring& path, const std::vector<std::wstring>& names);
// The names in the file's own box, or empty.
std::vector<std::wstring> read_track_names(const std::wstring& path);

}  // namespace javil
