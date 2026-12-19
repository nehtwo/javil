#pragma once
// javil.log, beside settings.ini: one line for each recording, replay or picker failure, newest last, so a failure
// that the tray can only call "RECORDING FAILED" can still be traced. Steps, sizes and error codes only: never a file
// name, a window title or anything recorded.
#include <windows.h>

#include <cstddef>
#include <string>
#include <string_view>

namespace javil {

inline constexpr size_t kFailureLogCap = 64 * 1024;  // past this, the older half is dropped

std::wstring failure_log_path();  // %APPDATA%\javil\javil.log
// "2026-12-19 18:04:05 <what>" (no newline).
std::wstring failure_log_line(const SYSTEMTIME& t, std::wstring_view what);
// Appends `line` and a CRLF as UTF-8. When the file is already `cap` bytes or more, it first keeps only the lines in
// its last half. False when the file can't be written.
bool append_log_line(const std::wstring& path, std::wstring_view line, size_t cap = kFailureLogCap);
// Both at once, at the current local time, to failure_log_path() (its folder made if missing), with a trailing line
// break dropped from `what`. Never throws; a failure to log is ignored.
void log_failure(std::wstring_view what);

}  // namespace javil
