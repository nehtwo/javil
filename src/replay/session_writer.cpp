#include "replay/session_writer.h"

#include <algorithm>
#include <chrono>
#include <utility>

#include "core/fmp4.h"
#include "core/format.h"
#include "core/moments.h"
#include "core/own_box.h"
#include "core/track_names.h"

namespace javil::replay {
namespace {

constexpr auto kFlushEvery = std::chrono::seconds(5);
constexpr uint64_t kMostBox = uint64_t(256) << 20;  // a header or a fragment larger than this is not ours
constexpr std::wstring_view kPart = L".part", kNotes = L".marks";

constexpr uint32_t fcc(const char (&s)[5]) {
  return uint32_t(uint8_t(s[0])) << 24 | uint32_t(uint8_t(s[1])) << 16 | uint32_t(uint8_t(s[2])) << 8 | uint8_t(s[3]);
}
uint32_t rd32(const uint8_t* p) { return uint32_t(p[0]) << 24 | uint32_t(p[1]) << 16 | uint32_t(p[2]) << 8 | p[3]; }
uint64_t rd64(const uint8_t* p) { return uint64_t(rd32(p)) << 32 | rd32(p + 4); }

HRESULT last_error() {
  const DWORD e = GetLastError();
  return e ? HRESULT_FROM_WIN32(e) : E_FAIL;
}
HRESULT seek(HANDLE f, uint64_t at) {
  LARGE_INTEGER pos;
  pos.QuadPart = LONGLONG(at);
  return SetFilePointerEx(f, pos, nullptr, FILE_BEGIN) ? S_OK : last_error();
}
HRESULT write_here(HANDLE f, const void* data, size_t n) {
  const uint8_t* p = static_cast<const uint8_t*>(data);
  while (n > 0) {
    const DWORD chunk = DWORD(std::min<size_t>(n, size_t(1) << 26));
    DWORD done = 0;
    if (!WriteFile(f, p, chunk, &done, nullptr)) return last_error();
    if (done != chunk) return HRESULT_FROM_WIN32(ERROR_DISK_FULL);
    p += done;
    n -= done;
  }
  return S_OK;
}
HRESULT write_at(HANDLE f, uint64_t at, const void* data, size_t n) {
  const HRESULT hr = seek(f, at);
  return FAILED(hr) ? hr : write_here(f, data, n);
}
bool read_at(HANDLE f, uint64_t at, void* data, size_t n) {
  DWORD got = 0;
  return SUCCEEDED(seek(f, at)) && ReadFile(f, data, DWORD(n), &got, nullptr) && got == n;
}
uint64_t size_of(HANDLE f) {
  LARGE_INTEGER n{};
  return GetFileSizeEx(f, &n) ? uint64_t(n.QuadPart) : 0;
}
HRESULT cut(HANDLE f, uint64_t at) {
  const HRESULT hr = seek(f, at);
  return FAILED(hr) ? hr : SetEndOfFile(f) ? S_OK : last_error();
}
HRESULT flush(HANDLE f) { return FlushFileBuffers(f) ? S_OK : last_error(); }

struct Handle {
  HANDLE h;
  explicit Handle(HANDLE handle) : h(handle) {}
  Handle(const Handle&) = delete;
  Handle& operator=(const Handle&) = delete;
  ~Handle() {
    if (h != INVALID_HANDLE_VALUE) CloseHandle(h);
  }
};

struct TopBox {
  uint32_t type = 0;
  uint64_t at = 0, size = 0;
  uint64_t end() const { return at + size; }
};
// The box at `at` when it is whole and ends within `length`.
bool box_at(HANDLE f, uint64_t at, uint64_t length, TopBox& b) {
  uint8_t head[16];
  if (at > length || length - at < 8 || !read_at(f, at, head, 8)) return false;
  uint64_t size = rd32(head), header = 8;
  if (size == 1) {
    if (length - at < 16 || !read_at(f, at + 8, head + 8, 8)) return false;
    size = rd64(head + 8);
    header = 16;
  }
  if (size < header || size > length - at) return false;
  b = {rd32(head + 4), at, size};
  return true;
}

std::wstring without_part(const std::wstring& part) { return part.substr(0, part.size() - kPart.size()); }
std::wstring notes_of(const std::wstring& part) { return without_part(part) + std::wstring(kNotes); }
std::wstring folder_of(const std::wstring& path) { return path.substr(0, path.find_last_of(L'\\')); }
bool there(const std::wstring& path) { return GetFileAttributesW(path.c_str()) != INVALID_FILE_ATTRIBUTES; }

HRESULT delete_open(HANDLE f) {
  FILE_DISPOSITION_INFO gone{TRUE};
  return SetFileInformationByHandle(f, FileDispositionInfo, &gone, sizeof gone) ? S_OK : last_error();
}
HRESULT rename_open(HANDLE f, const std::wstring& to) {
  std::vector<uint64_t> room((sizeof(FILE_RENAME_INFO) + to.size() * sizeof(wchar_t)) / sizeof(uint64_t) + 1);
  FILE_RENAME_INFO* info = reinterpret_cast<FILE_RENAME_INFO*>(room.data());
  info->ReplaceIfExists = FALSE;
  info->FileNameLength = DWORD(to.size() * sizeof(wchar_t));
  std::copy(to.begin(), to.end(), info->FileName);
  return SetFileInformationByHandle(f, FileRenameInfo, info, DWORD(room.size() * sizeof(uint64_t))) ? S_OK : last_error();
}

// Everything once the file is an ordinary MP4 that ends with its index.
HRESULT finish_names(HANDLE f, const std::wstring& part, const SessionNotes& notes, int64_t ms, std::wstring& path,
                     const std::function<bool(FinishStep)>& go_on) {
  const auto add = [&](const std::vector<uint8_t>& box) { return box.empty() || append_own_box(f, box); };
  std::vector<int64_t> marks = notes.marks;
  std::erase_if(marks, [&](int64_t t) { return t > ms; });
  if (!add(track_names_box(notes.tracks))) return last_error();
  if (go_on && !go_on(FinishStep::Names)) return E_ABORT;
  if (!add(moments_box(std::move(marks)))) return last_error();
  if (go_on && !go_on(FinishStep::Marks)) return E_ABORT;
  if (!add(session_box(ms, int(std::max<size_t>(notes.parts.size(), 1))))) return last_error();
  if (const HRESULT hr = flush(f); FAILED(hr)) return hr;
  if (go_on && !go_on(FinishStep::Box)) return E_ABORT;
  const std::wstring wanted = without_part(part);
  HRESULT hr = E_FAIL;
  for (int tries = 0; tries < 3; ++tries) {  // the name can be taken between the look and the rename
    path = unique_file(folder_of(wanted), wanted.substr(folder_of(wanted).size() + 1), there);
    hr = rename_open(f, path);
    if (hr != HRESULT_FROM_WIN32(ERROR_ALREADY_EXISTS) && hr != HRESULT_FROM_WIN32(ERROR_FILE_EXISTS)) break;
  }
  if (FAILED(hr)) return hr;
  if (go_on && !go_on(FinishStep::Rename)) return E_ABORT;
  DeleteFileW(notes_of(part).c_str());
  return S_OK;
}

std::string read_text(const std::wstring& path) {
  const Handle f(CreateFileW(path.c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr,
                             OPEN_EXISTING, 0, nullptr));
  if (f.h == INVALID_HANDLE_VALUE) return {};
  std::string s(size_t(std::min<uint64_t>(size_of(f.h), 16 << 20)), '\0');
  return read_at(f.h, 0, s.data(), s.size()) ? s : std::string();
}

// The index of the fragments in a file that was cut short. `end`: after the last whole one.
bool scan(HANDLE f, uint64_t first, uint64_t length, const SessionNotes& notes, SessionIndex& index,
          std::vector<TrackStart> starts, uint64_t& end) {
  std::vector<uint8_t> bytes;
  size_t part = 0;
  end = first;
  for (TopBox moof, mdat; box_at(f, end, length, moof) && moof.type == fcc("moof") && moof.size <= kMostBox; end = mdat.end()) {
    if (!box_at(f, moof.end(), length, mdat) || mdat.type != fcc("mdat") || mdat.size > kMostBox) break;
    bytes.resize(size_t(notes.flags_wrong ? moof.size + mdat.size : moof.size + 8));
    if (!read_at(f, end, bytes.data(), bytes.size())) return false;
    while (part < notes.parts.size() && notes.parts[part].at < end) ++part;
    if (part < notes.parts.size() && notes.parts[part].at == end) {
      if (end != first) index.begin_part();
      starts = notes.parts[part].starts;
    }
    if (!index.add(bytes.data(), bytes.size(), end, starts, !notes.flags_wrong)) break;
    const auto fragment = fmp4::parse_moof(bytes.data(), bytes.size(), 0);
    for (const fmp4::TrackRun& run : fragment->tracks)
      for (TrackStart& s : starts)
        if (s.track_id == run.track_id) s.start += run.duration;
  }
  return true;
}

}  // namespace

// --- Writing -----------------------------------------------------------------------------------------------------

SessionWriter::~SessionWriter() {
  end_thread();
  for (const HANDLE h : {file_, notes_file_})
    if (h != INVALID_HANDLE_VALUE) CloseHandle(h);
}

HRESULT SessionWriter::open(const std::wstring& final_path, const std::vector<uint8_t>& header,
                            const std::vector<std::wstring>& tracks) {
  const auto boxes = fmp4::top_level_boxes(header.data(), header.size());
  // The 16 bytes of finish_session go right after the ftyp.
  if (boxes.size() < 2 || boxes[0].type != fcc("ftyp") || boxes[1].size < 16 || !index_.begin(header.data(), header.size()))
    return E_INVALIDARG;
  part_ = final_path + std::wstring(kPart);
  // Nobody else may write to it: that is how a repair sees that it is in use.
  file_ = CreateFileW(part_.c_str(), GENERIC_READ | GENERIC_WRITE | DELETE, FILE_SHARE_READ, nullptr, CREATE_NEW,
                      FILE_ATTRIBUTE_NORMAL, nullptr);
  if (file_ == INVALID_HANDLE_VALUE) return last_error();
  notes_file_ = CreateFileW(notes_of(part_).c_str(), GENERIC_WRITE, FILE_SHARE_READ | FILE_SHARE_DELETE, nullptr,
                            CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
  HRESULT hr = notes_file_ == INVALID_HANDLE_VALUE ? last_error() : write_here(file_, header.data(), header.size());
  if (SUCCEEDED(hr)) hr = note(tracks_note(tracks));
  if (FAILED(hr)) {
    delete_open(file_);
    CloseHandle(std::exchange(file_, INVALID_HANDLE_VALUE));
    if (notes_file_ != INVALID_HANDLE_VALUE) {
      CloseHandle(std::exchange(notes_file_, INVALID_HANDLE_VALUE));
      DeleteFileW(notes_of(part_).c_str());
    }
    return hr;
  }
  notes_.tracks = tracks;
  at_ = header.size();
  thread_ = std::thread([this] { run(); });
  return S_OK;
}

bool SessionWriter::push(SessionFragment f) {
  {
    std::lock_guard lock(mu_);
    if (refused_ || ending_ || FAILED(error_)) return false;
    if (queued_ + f.bytes.size() > kSessionQueueBytes) {
      refused_ = true;  // one is missing now: none may follow
      return false;
    }
    queued_ += f.bytes.size();
    queue_.push_back({Item::Fragment, std::move(f)});
  }
  wake_.notify_one();
  return true;
}

void SessionWriter::mark(int64_t stream_ms) {
  {
    std::lock_guard lock(mu_);
    queue_.push_back({Item::Mark, {}, stream_ms});
  }
  wake_.notify_one();
}

void SessionWriter::tracks(std::vector<std::wstring> names) {
  {
    std::lock_guard lock(mu_);
    queue_.push_back({Item::Tracks, {}, 0, std::move(names)});
  }
  wake_.notify_one();
}

HRESULT SessionWriter::error() const {
  std::lock_guard lock(mu_);
  return error_;
}

uint64_t SessionWriter::bytes() const {
  std::lock_guard lock(mu_);
  return at_;
}

size_t SessionWriter::queued() const {
  std::lock_guard lock(mu_);
  return queued_;
}

void SessionWriter::run() {
  auto flushed = std::chrono::steady_clock::now();
  std::unique_lock lock(mu_);
  for (;;) {
    wake_.wait_until(lock, flushed + kFlushEvery, [&] { return ending_ || !queue_.empty(); });
    if (queue_.empty() && ending_) return;
    if (!queue_.empty()) {
      Item item = std::move(queue_.front());
      queue_.pop_front();
      const bool failed = FAILED(error_);
      lock.unlock();
      const size_t size = item.fragment.bytes.size();
      const HRESULT hr = failed ? S_OK : write(item);
      lock.lock();
      queued_ -= size;
      if (FAILED(hr)) error_ = hr;
    }
    if (const auto now = std::chrono::steady_clock::now(); now - flushed >= kFlushEvery) {
      lock.unlock();
      FlushFileBuffers(file_);
      FlushFileBuffers(notes_file_);
      flushed = std::chrono::steady_clock::now();
      lock.lock();
    }
  }
}

HRESULT SessionWriter::note(const std::string& line) { return write_here(notes_file_, line.data(), line.size()); }

HRESULT SessionWriter::note_marks() {
  std::vector<int64_t> later;
  for (const int64_t m : waiting_marks_) {
    const auto at = index_.session_ms(m);
    if (!at) {
      later.push_back(m);
      continue;
    }
    notes_.marks.push_back(*at);
    if (const HRESULT hr = note(mark_note(*at)); FAILED(hr)) return hr;
  }
  waiting_marks_ = std::move(later);
  return S_OK;
}

HRESULT SessionWriter::write(Item& item) {
  if (item.what == Item::Mark) {
    waiting_marks_.push_back(item.ms);
    return note_marks();
  }
  if (item.what == Item::Tracks) {
    if (item.names == notes_.tracks) return S_OK;
    notes_.tracks = std::move(item.names);
    return note(tracks_note(notes_.tracks));
  }
  if (before_write_) before_write_();
  SessionFragment& f = item.fragment;
  const uint64_t at = at_;  // only this thread changes it
  const bool first = notes_.parts.empty();
  if (first || f.new_part) {  // in the notes before the file: a place with nothing there yet does no harm
    notes_.parts.push_back({at, f.starts});
    if (const HRESULT hr = note(part_note(notes_.parts.back())); FAILED(hr)) return hr;
    if (!first) index_.begin_part();
  }
  if (!fmp4::shift_offsets(f.bytes.data(), f.bytes.size(), int64_t(at - f.stream_at))) return E_UNEXPECTED;
  if (const HRESULT hr = write_at(file_, at, f.bytes.data(), f.bytes.size()); FAILED(hr)) return hr;
  if (!index_.add(f.bytes.data(), f.bytes.size(), at, f.starts)) return E_UNEXPECTED;
  {
    std::lock_guard lock(mu_);
    at_ = at + f.bytes.size();
  }
  if (index_.flags_wrong() && !notes_.flags_wrong) {
    notes_.flags_wrong = true;
    if (const HRESULT hr = note(flags_note()); FAILED(hr)) return hr;
  }
  return note_marks();
}

void SessionWriter::end_thread() {
  {
    std::lock_guard lock(mu_);
    ending_ = true;
  }
  wake_.notify_one();
  if (thread_.joinable()) thread_.join();
}

SessionWriter::Done SessionWriter::finish() {
  end_thread();
  Done d;
  if (file_ == INVALID_HANDLE_VALUE) {
    d.hr = E_NOT_VALID_STATE;
    return d;
  }
  CloseHandle(std::exchange(notes_file_, INVALID_HANDLE_VALUE));
  d.ms = index_.ms();
  if (d.ms < kShortestSessionMs) {
    d.hr = delete_open(file_);
    CloseHandle(std::exchange(file_, INVALID_HANDLE_VALUE));
    if (SUCCEEDED(d.hr)) DeleteFileW(notes_of(part_).c_str());
    return d;
  }
  std::wstring path;
  d.hr = cut(file_, at_);  // without what a failed write left
  if (SUCCEEDED(d.hr)) d.hr = finish_session(file_, part_, index_, notes_, path);
  if (SUCCEEDED(d.hr)) {
    d.path = path;
    d.bytes = size_of(file_);
  }
  CloseHandle(std::exchange(file_, INVALID_HANDLE_VALUE));
  return d;
}

// --- Finishing ---------------------------------------------------------------------------------------------------

HRESULT finish_session(HANDLE file, const std::wstring& part, const SessionIndex& index, const SessionNotes& notes,
                       std::wstring& path, const std::function<bool(FinishStep)>& go_on) {
  const uint64_t end = size_of(file);
  TopBox ftyp;
  if (!box_at(file, 0, end, ftyp) || ftyp.type != fcc("ftyp") || end - ftyp.end() < 16)
    return HRESULT_FROM_WIN32(ERROR_INVALID_DATA);
  // The index is on the disk before the 16 bytes that bring it into use.
  const std::vector<uint8_t> moov = index.moov();
  HRESULT hr = write_at(file, end, moov.data(), moov.size());
  if (SUCCEEDED(hr)) hr = flush(file);
  if (FAILED(hr)) {
    cut(file, end);
    return hr;
  }
  if (go_on && !go_on(FinishStep::Index)) return E_ABORT;
  const auto mdat = session_mdat(end - ftyp.end());
  if (FAILED(hr = write_at(file, ftyp.end(), mdat.data(), mdat.size())) || FAILED(hr = flush(file))) return hr;
  if (go_on && !go_on(FinishStep::Header)) return E_ABORT;
  return finish_names(file, part, notes, index.ms(), path, go_on);
}

HRESULT repair_session(const std::wstring& part, const std::wstring& root, const std::function<bool(FinishStep)>& go_on) {
  const Handle f(CreateFileW(part.c_str(), GENERIC_READ | GENERIC_WRITE | DELETE, FILE_SHARE_READ, nullptr, OPEN_EXISTING,
                             FILE_FLAG_OPEN_REPARSE_POINT, nullptr));
  if (f.h == INVALID_HANDLE_VALUE) return last_error();
  if (!is_session_place(f.h, root, true)) return HRESULT_FROM_WIN32(ERROR_INVALID_NAME);
  constexpr HRESULT kNotOurs = HRESULT_FROM_WIN32(ERROR_INVALID_DATA);
  const auto drop = [&] {
    const HRESULT hr = delete_open(f.h);
    if (SUCCEEDED(hr)) DeleteFileW(notes_of(part).c_str());
    return hr;
  };
  const uint64_t length = size_of(f.h);
  if (length == 0) return drop();
  uint8_t start[8];
  if (length < 8 || !read_at(f.h, 0, start, 8) || rd32(start + 4) != fcc("ftyp")) return kNotOurs;
  const SessionNotes notes = parse_notes(read_text(notes_of(part)));
  std::wstring path;
  TopBox ftyp, next;
  if (!box_at(f.h, 0, length, ftyp)) return drop();  // cut in the header
  if (box_at(f.h, ftyp.end(), length, next) && next.type == fcc("mdat")) {
    // The index is in use: only what comes after it is done again.
    TopBox moov;
    uint8_t mvhd[44];  // the box's 8 bytes, mvhd's 8, version, two times, the timescale and the length
    if (!box_at(f.h, next.end(), length, moov) || moov.type != fcc("moov") || moov.size < 52 ||
        !read_at(f.h, moov.at + 8, mvhd, sizeof mvhd) || rd32(mvhd + 4) != fcc("mvhd") || mvhd[8] != 1 || rd32(mvhd + 28) == 0)
      return kNotOurs;
    const int64_t ms = int64_t(rd64(mvhd + 32) * 1000 / rd32(mvhd + 28));
    const HRESULT hr = cut(f.h, moov.end());
    return FAILED(hr) ? hr : finish_names(f.h, part, notes, ms, path, go_on);
  }
  uint64_t first = ftyp.end();
  bool found = false;
  for (TopBox b; box_at(f.h, first, length, b) && b.size <= kMostBox; first = b.end())
    if (b.type == fcc("moof")) {
      found = true;
      break;
    }
  if (!found || first > kMostBox) return drop();  // not one whole fragment
  std::vector<uint8_t> header(static_cast<size_t>(first));
  SessionIndex index;
  if (!read_at(f.h, 0, header.data(), header.size())) return last_error();
  if (!index.begin(header.data(), header.size())) return kNotOurs;
  std::vector<TrackStart> starts;
  for (const auto& [id, scale] : fmp4::track_timescales(header.data(), header.size())) starts.push_back({id, 0});
  uint64_t end = 0;
  if (!scan(f.h, first, length, notes, index, std::move(starts), end)) return last_error();
  if (index.ms() < kShortestSessionMs) return drop();
  const HRESULT hr = cut(f.h, end);
  return FAILED(hr) ? hr : finish_session(f.h, part, index, notes, path, go_on);
}

int finish_sessions(const std::vector<std::wstring>& roots) {
  const HANDLE one = CreateMutexW(nullptr, FALSE, L"Local\\javil.finishing");
  const DWORD got = one ? WaitForSingleObject(one, 0) : WAIT_FAILED;
  if (got != WAIT_OBJECT_0 && got != WAIT_ABANDONED) {
    if (one) CloseHandle(one);
    return 0;  // another process is at it
  }
  SetPriorityClass(GetCurrentProcess(), PROCESS_MODE_BACKGROUND_BEGIN);
  int failed = 0;
  const auto names_in = [](const std::wstring& dir, bool folders) {
    std::vector<std::wstring> names;
    WIN32_FIND_DATAW fd;
    const HANDLE h = FindFirstFileW(join_path(dir, L"*").c_str(), &fd);
    if (h == INVALID_HANDLE_VALUE) return names;
    do {
      const std::wstring name = fd.cFileName;
      if (bool(fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) == folders && !(fd.dwFileAttributes & FILE_ATTRIBUTE_REPARSE_POINT) &&
          name != L"." && name != L"..")
        names.push_back(name);
    } while (FindNextFileW(h, &fd));
    FindClose(h);
    return names;
  };
  for (const std::wstring& root : roots)
    for (const std::wstring& game : names_in(root, true)) {
      const std::wstring dir = join_path(root, game);
      for (const std::wstring& name : names_in(dir, false)) {
        if (is_session_part(name)) {
          const HRESULT hr = repair_session(join_path(dir, name), root);
          if (FAILED(hr) && hr != HRESULT_FROM_WIN32(ERROR_SHARING_VIOLATION)) ++failed;
        } else if (name.ends_with(kNotes)) {  // left when the file was finished but not these
          const std::wstring file = name.substr(0, name.size() - kNotes.size());
          if (session_start(file) && !there(join_path(dir, file + std::wstring(kPart)))) DeleteFileW(join_path(dir, name).c_str());
        }
      }
    }
  SetPriorityClass(GetCurrentProcess(), PROCESS_MODE_BACKGROUND_END);
  ReleaseMutex(one);
  CloseHandle(one);
  return failed;
}

}  // namespace javil::replay
