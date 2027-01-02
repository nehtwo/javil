#include "core/session_files.h"

#include <algorithm>
#include <charconv>

#include "core/format.h"
#include "core/own_box.h"

namespace javil {
namespace {

constexpr BoxId kId{'j', 'a', 'v', 'i', 'l', '-', 's', 'e', 's', 's', 'i', 'o', 'n', '-', '0', '1'};
constexpr uint8_t kVersion = 1;
constexpr uint64_t kGB = 1'000'000'000;
constexpr std::wstring_view kTag = L" session", kPart = L".part";

struct Handle {
  HANDLE h;
  explicit Handle(HANDLE handle) : h(handle) {}
  Handle(const Handle&) = delete;
  Handle& operator=(const Handle&) = delete;
  ~Handle() {
    if (ok()) CloseHandle(h);
  }
  bool ok() const { return h != INVALID_HANDLE_VALUE; }
};

// The whole path behind an open handle, links and short names resolved.
std::wstring final_path(HANDLE h) {
  std::wstring s(MAX_PATH, L'\0');
  for (int tries = 0; tries < 2; ++tries) {
    const DWORD n = GetFinalPathNameByHandleW(h, s.data(), DWORD(s.size()), FILE_NAME_NORMALIZED | VOLUME_NAME_DOS);
    if (n == 0) return {};
    const bool fits = n < s.size();
    s.resize(n);
    if (fits) return s;
  }
  return {};
}

bool has_session_box(HANDLE file) {
  bool found = false;
  const bool whole = read_own_boxes(file, 4096, [&](const std::vector<uint8_t>& b) { found = found || is_own_box(b.data(), b.size(), kId); });
  return whole && found;
}

Handle open_session(const std::wstring& path, DWORD access) {
  return Handle(CreateFileW(path.c_str(), access, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr,
                            OPEN_EXISTING, FILE_FLAG_OPEN_REPARSE_POINT, nullptr));
}

template <class F>
void each_entry(const std::wstring& dir, const F& f) {
  WIN32_FIND_DATAW fd;
  const HANDLE h = FindFirstFileExW(join_path(dir, L"*").c_str(), FindExInfoBasic, &fd, FindExSearchNameMatch, nullptr, 0);
  if (h == INVALID_HANDLE_VALUE) return;
  do f(fd);
  while (FindNextFileW(h, &fd));
  FindClose(h);
}

// --- The notes: words with a tab between them --------------------------------------------------------------------

std::string escaped(const std::wstring& w) {
  std::string u(size_t(WideCharToMultiByte(CP_UTF8, 0, w.data(), int(w.size()), nullptr, 0, nullptr, nullptr)), '\0');
  WideCharToMultiByte(CP_UTF8, 0, w.data(), int(w.size()), u.data(), int(u.size()), nullptr, nullptr);
  std::string out;
  for (const char c : u) {
    if (c == '\\') out += "\\\\";
    else if (c == '\t') out += "\\t";
    else if (c == '\n') out += "\\n";
    else out += c;
  }
  return out;
}
std::wstring unescaped(std::string_view s) {
  std::string u;
  for (size_t i = 0; i < s.size(); ++i) {
    if (s[i] != '\\' || i + 1 == s.size()) u += s[i];
    else u += s[++i] == 't' ? '\t' : s[i] == 'n' ? '\n' : s[i];
  }
  std::wstring w(size_t(MultiByteToWideChar(CP_UTF8, 0, u.data(), int(u.size()), nullptr, 0)), L'\0');
  MultiByteToWideChar(CP_UTF8, 0, u.data(), int(u.size()), w.data(), int(w.size()));
  return w;
}
std::vector<std::string_view> split(std::string_view s, char at) {
  std::vector<std::string_view> v;
  for (;;) {
    const size_t i = s.find(at);
    v.push_back(s.substr(0, i));
    if (i == std::string_view::npos) return v;
    s.remove_prefix(i + 1);
  }
}
template <class T>
bool number(std::string_view s, T& v) {
  const auto r = std::from_chars(s.data(), s.data() + s.size(), v);
  return r.ec == std::errc() && r.ptr == s.data() + s.size();
}

uint64_t hash_of(std::wstring s) {
  CharLowerBuffW(s.data(), DWORD(s.size()));
  uint64_t h = 14695981039346656037ull;
  for (const wchar_t c : s)
    for (const int byte : {c & 0xff, c >> 8}) h = (h ^ uint64_t(byte)) * 1099511628211ull;
  return h;
}
std::wstring hold_name(const std::wstring& path) { return L"Local\\javil-session-" + std::to_wstring(hash_of(path)); }

}  // namespace

static constexpr wchar_t kFolder[] = L"Javil Sessions";
std::wstring sessions_root(const std::wstring& save_dir) { return join_path(save_dir, kFolder); }

std::wstring session_name(const SYSTEMTIME& start) {
  std::wstring name = clip_filename(start);
  return name.insert(name.size() - 4, kTag);
}

std::optional<SYSTEMTIME> session_start(std::wstring_view n) {
  constexpr std::wstring_view kShape = L"javil_0000-00-00_00-00-00 session", kEnding = L".mp4";
  if (n.size() < kShape.size() + kEnding.size() || n.substr(n.size() - kEnding.size()) != kEnding) return std::nullopt;
  for (size_t i = 0; i < kShape.size(); ++i)
    if (kShape[i] == L'0' ? n[i] < L'0' || n[i] > L'9' : n[i] != kShape[i]) return std::nullopt;
  const std::wstring_view more = n.substr(kShape.size(), n.size() - kShape.size() - kEnding.size());
  if (!more.empty()) {  // _2 and up
    if (more.size() < 2 || more[0] != L'_' || more[1] == L'0' || more == L"_1") return std::nullopt;
    for (const wchar_t c : more.substr(1))
      if (c < L'0' || c > L'9') return std::nullopt;
  }
  const auto num = [&](size_t at, size_t digits) {
    int v = 0;
    for (size_t i = 0; i < digits; ++i) v = v * 10 + (n[at + i] - L'0');
    return WORD(v);
  };
  SYSTEMTIME t{};
  t.wYear = num(6, 4), t.wMonth = num(11, 2), t.wDay = num(14, 2);
  t.wHour = num(17, 2), t.wMinute = num(20, 2), t.wSecond = num(23, 2);
  FILETIME f;
  if (!SystemTimeToFileTime(&t, &f) || !FileTimeToSystemTime(&f, &t)) return std::nullopt;  // the 31st of June
  return t;
}

std::wstring session_clip_name(const std::wstring& session, int64_t from_ms, const std::function<bool(const std::wstring&)>& exists) {
  const size_t name = session.find_last_of(L'\\');
  if (name == std::wstring::npos || name == 0) return {};
  const auto began = session_start(std::wstring_view(session).substr(name + 1));
  const size_t game = session.find_last_of(L'\\', name - 1);
  if (!began || game == std::wstring::npos || game == 0) return {};
  const size_t root = session.find_last_of(L'\\', game - 1);
  if (root == std::wstring::npos || CompareStringOrdinal(session.c_str() + root + 1, int(game - root - 1), kFolder, -1, TRUE) != CSTR_EQUAL)
    return {};
  SYSTEMTIME t{};
  FILETIME f{};
  TzSpecificLocalTimeToSystemTime(nullptr, &*began, &t);
  SystemTimeToFileTime(&t, &f);
  const uint64_t ticks = (uint64_t(f.dwHighDateTime) << 32 | f.dwLowDateTime) + uint64_t(std::max<int64_t>(from_ms, 0)) * 10'000;
  f = {DWORD(ticks), DWORD(ticks >> 32)};
  FileTimeToSystemTime(&f, &t);
  SystemTimeToTzSpecificLocalTime(nullptr, &t, &t);
  std::wstring stem = session.substr(0, root) + session.substr(game, name - game + 1) + clip_filename(t);
  stem.resize(stem.size() - 4);  // .mp4
  for (int n = 1;; ++n) {
    const std::wstring path = stem + (n > 1 ? L" " + std::to_wstring(n) : L"") + L".mp4";
    if (!exists(path)) return path;
  }
}

bool is_session_part(std::wstring_view n) {
  return n.size() > kPart.size() && n.substr(n.size() - kPart.size()) == kPart && session_start(n.substr(0, n.size() - kPart.size()));
}

std::vector<uint8_t> session_box(int64_t ms, int parts) {
  std::vector<uint8_t> b = begin_own_box(kId);
  b.push_back(kVersion);
  for (int shift = 56; shift >= 0; shift -= 8) b.push_back(uint8_t(uint64_t(ms) >> shift));
  for (int shift = 24; shift >= 0; shift -= 8) b.push_back(uint8_t(uint32_t(parts) >> shift));
  end_own_box(b);
  return b;
}

std::string tracks_note(const std::vector<std::wstring>& tracks) {
  std::string s = "tracks";
  for (const std::wstring& t : tracks) s += "\t" + escaped(t);
  return s + "\n";
}
std::string mark_note(int64_t ms) { return "mark\t" + std::to_string(ms) + "\n"; }
std::string part_note(const SessionNotes::Part& part) {
  std::string s = "part\t" + std::to_string(part.at);
  for (const TrackStart& t : part.starts) s += "\t" + std::to_string(t.track_id) + ":" + std::to_string(t.start);
  return s + "\n";
}
std::string flags_note() { return "flags\n"; }

SessionNotes parse_notes(std::string_view text) {
  SessionNotes n;
  for (size_t end; (end = text.find('\n')) != std::string_view::npos; text.remove_prefix(end + 1)) {
    const std::vector<std::string_view> w = split(text.substr(0, end), '\t');
    if (w[0] == "tracks") {
      n.tracks.clear();
      for (size_t i = 1; i < w.size(); ++i) n.tracks.push_back(unescaped(w[i]));
    } else if (w[0] == "mark" && w.size() == 2) {
      int64_t ms = 0;
      if (number(w[1], ms) && ms >= 0) n.marks.push_back(ms);
    } else if (w[0] == "part" && w.size() > 2) {
      SessionNotes::Part p{};
      bool good = number(w[1], p.at);
      for (size_t i = 2; i < w.size(); ++i) {
        const std::vector<std::string_view> pair = split(w[i], ':');
        TrackStart t{};
        good = good && pair.size() == 2 && number(pair[0], t.track_id) && number(pair[1], t.start);
        p.starts.push_back(t);
      }
      if (good) n.parts.push_back(std::move(p));
    } else if (w[0] == "flags" && w.size() == 1) {
      n.flags_wrong = true;
    }
  }
  return n;
}

bool is_session_place(HANDLE file, const std::wstring& root, bool part) {
  FILE_ATTRIBUTE_TAG_INFO info{};
  if (!GetFileInformationByHandleEx(file, FileAttributeTagInfo, &info, sizeof info) ||
      (info.FileAttributes & (FILE_ATTRIBUTE_DIRECTORY | FILE_ATTRIBUTE_REPARSE_POINT)))
    return false;
  const Handle dir(CreateFileW(root.c_str(), 0, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr,
                               OPEN_EXISTING, FILE_FLAG_BACKUP_SEMANTICS, nullptr));
  if (!dir.ok()) return false;
  const std::wstring path = final_path(file), base = final_path(dir.h);
  if (path.empty() || base.empty() || path.size() < base.size() + 4 || path[base.size()] != L'\\' ||
      CompareStringOrdinal(path.c_str(), int(base.size()), base.c_str(), int(base.size()), TRUE) != CSTR_EQUAL)
    return false;
  const std::wstring_view rest = std::wstring_view(path).substr(base.size() + 1);  // <game>\<name>
  const size_t slash = rest.find(L'\\');
  if (slash == std::wstring_view::npos || slash == 0) return false;
  const std::wstring_view name = rest.substr(slash + 1);
  return part ? is_session_part(name) : session_start(name).has_value();
}

namespace {
// Each thing in a game's folder in `root`.
template <class F>
void each_in_games(const std::wstring& root, const F& f) {
  each_entry(root, [&](const WIN32_FIND_DATAW& d) {
    const std::wstring game = d.cFileName;
    if (!(d.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) || (d.dwFileAttributes & FILE_ATTRIBUTE_REPARSE_POINT) ||
        game == L"." || game == L"..")
      return;
    each_entry(join_path(root, game), [&](const WIN32_FIND_DATAW& fd) { f(game, fd.cFileName); });
  });
}
}  // namespace

bool has_session_part(const std::wstring& root) {
  bool found = false;
  each_in_games(root, [&](const std::wstring&, const wchar_t* name) { found = found || is_session_part(name); });
  return found;
}

std::vector<SessionFile> find_sessions(const std::wstring& root) {
  std::vector<SessionFile> out;
  each_in_games(root, [&](const std::wstring& game, const wchar_t* name) {
    const auto start = session_start(name);
    if (!start) return;
    const std::wstring path = join_path(join_path(root, game), name);
    const Handle f = open_session(path, GENERIC_READ);
    LARGE_INTEGER size{};
    if (f.ok() && is_session_place(f.h, root, false) && GetFileSizeEx(f.h, &size) && has_session_box(f.h))
      out.push_back({path, game, uint64_t(size.QuadPart), *start});
  });
  return out;
}

uint64_t sessions_bytes(const std::wstring& root) {
  uint64_t sum = 0;
  for (const SessionFile& s : find_sessions(root)) sum += s.bytes;
  each_in_games(root, [&](const std::wstring& game, const wchar_t* name) {
    WIN32_FILE_ATTRIBUTE_DATA d{};  // asked by name: a folder's listing is behind for a file that is being written
    if (is_session_part(name) && GetFileAttributesExW(join_path(join_path(root, game), name).c_str(), GetFileExInfoStandard, &d))
      sum += uint64_t(d.nFileSizeHigh) << 32 | d.nFileSizeLow;
  });
  return sum;
}

std::wstring session_hours_text(uint64_t limit, uint64_t bytes_per_hour) {
  const uint64_t hours = bytes_per_hour ? limit / bytes_per_hour : 0;
  return hours == 0 ? L"UNDER 1 HOUR" : L"ABOUT " + std::to_wstring(hours) + (hours == 1 ? L" HOUR" : L" HOURS");
}

static std::wstring whole_gb(uint64_t bytes) { return bytes > 0 && bytes < kGB ? L"UNDER 1" : std::to_wstring(bytes / kGB); }
std::wstring session_used_text(uint64_t bytes) { return whole_gb(bytes) + L" GB USED"; }
std::wstring session_space_text(uint64_t bytes, int limit_gb) { return whole_gb(bytes) + L" OF " + std::to_wstring(limit_gb) + L" GB"; }

SpaceStep space_step(const std::vector<SessionFile>& sessions, uint64_t running, uint64_t limit,
                     const std::function<bool(const std::wstring&)>& held) {
  if (running >= limit) return {SpaceStep::End, 0};  // alone too much, whatever is deleted
  uint64_t all = running;
  for (const SessionFile& s : sessions) all += s.bytes;
  if (all <= limit) return {SpaceStep::Fine, 0};
  const auto age = [](const SessionFile& s) {
    FILETIME f{};
    SystemTimeToFileTime(&s.start, &f);
    return uint64_t(f.dwHighDateTime) << 32 | f.dwLowDateTime;
  };
  std::vector<size_t> order(sessions.size());
  for (size_t i = 0; i < order.size(); ++i) order[i] = i;
  std::stable_sort(order.begin(), order.end(), [&](size_t a, size_t b) { return age(sessions[a]) < age(sessions[b]); });
  for (const size_t i : order)
    if (!held(sessions[i].path)) return {SpaceStep::Delete, i};
  return {SpaceStep::End, 0};
}

bool delete_session(const std::wstring& path, const std::wstring& root) {
  // Checked and deleted through one handle, so that it is the same file.
  const Handle f = open_session(path, GENERIC_READ | DELETE);
  if (!f.ok() || !is_session_place(f.h, root, false) || !has_session_box(f.h)) return false;
  FILE_DISPOSITION_INFO gone{TRUE};
  return SetFileInformationByHandle(f.h, FileDispositionInfo, &gone, sizeof gone) != FALSE;
}

uint64_t session_drive_floor(uint64_t replay_estimate) { return std::max(5 * kGB, 2 * replay_estimate + kGB); }

int clamp_sessions_gb(int gb) { return (std::clamp(gb, kSessionsMinGb, kSessionsMaxGb) + kSessionsStepGb / 2) / kSessionsStepGb * kSessionsStepGb; }

SessionHold::SessionHold(const std::wstring& path) : h_(CreateEventW(nullptr, TRUE, FALSE, hold_name(path).c_str())) {}
SessionHold::~SessionHold() {
  if (h_) CloseHandle(h_);
}
bool session_held(const std::wstring& path) {
  const HANDLE h = OpenEventW(SYNCHRONIZE, FALSE, hold_name(path).c_str());
  if (h) CloseHandle(h);
  return h != nullptr;
}

}  // namespace javil
