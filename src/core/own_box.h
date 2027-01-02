#pragma once
// What javil writes into its own clips: `uuid` boxes, each with an id of its own, after the finished file's last box.
// Every player skips them. Win32 file calls, no Media Foundation.
#include <array>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <string>
#include <vector>

namespace javil {

using BoxId = std::array<uint8_t, 16>;
inline constexpr size_t kOwnBoxHead = 24;  // u32 size, 'uuid', the id

std::vector<uint8_t> begin_own_box(const BoxId& id);  // its size is still 0
void end_own_box(std::vector<uint8_t>& box);          // sets it
// The n bytes are one whole box with this id.
bool is_own_box(const uint8_t* box, size_t n, const BoxId& id);

// Adds the box at the end of a finished MP4. Only box headers are read. False, with the file as it was, when its boxes
// do not end exactly at the end of the file (one still open, or cut short), or when it cannot be written.
bool append_own_box(const std::wstring& path, const std::vector<uint8_t>& box);
bool append_own_box(void* file, const std::vector<uint8_t>& box);  // the same with a HANDLE open for reading and writing
// Calls `on_box` with every `uuid` box of at most `most` bytes, in file order. False when the boxes do not end exactly at
// the end of the file.
bool read_own_boxes(const std::wstring& path, uint64_t most, const std::function<void(const std::vector<uint8_t>&)>& on_box);
// The same with a file (a HANDLE) that is open for reading.
bool read_own_boxes(void* file, uint64_t most, const std::function<void(const std::vector<uint8_t>&)>& on_box);

}  // namespace javil
