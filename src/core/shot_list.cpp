#include "core/shot_list.h"

#include <windows.h>

#include <algorithm>

#include "core/format.h"
#include "core/replay_logic.h"

namespace javil {
namespace {

bool same(std::wstring_view a, std::wstring_view b) {
  return CompareStringOrdinal(a.data(), int(a.size()), b.data(), int(b.size()), TRUE) == CSTR_EQUAL;
}
bool ends(std::wstring_view name, std::wstring_view with) {
  return name.size() >= with.size() && same(name.substr(name.size() - with.size()), with);
}

}  // namespace

std::wstring shots_dir(const std::wstring& save_dir) { return join_path(save_dir, L"Screenshots"); }

bool is_shot(std::wstring_view name) {
  constexpr std::wstring_view kStart = L"javil-";
  return name.size() > kStart.size() + 4 && same(name.substr(0, kStart.size()), kStart) && (ends(name, L".png") || ends(name, L".gif"));
}

bool is_gif(const ClipFile& f) { return ends(f.name, L".gif"); }

std::vector<ClipFile> scan_shots(const std::wstring& save_dir, const std::vector<ClipFile>& before) {
  if (save_dir.empty()) return {};
  std::vector<ClipFolder> folders{{save_dir, L""}};
  const std::wstring own = shots_dir(save_dir);
  const DWORD is = GetFileAttributesW(own.c_str());
  if (is != INVALID_FILE_ATTRIBUTES && (is & FILE_ATTRIBUTE_DIRECTORY) && !(is & FILE_ATTRIBUTE_REPARSE_POINT))
    folders.push_back({own, L""});
  return scan_files(folders, is_shot, before, false);
}

std::vector<size_t> shots_of(const std::vector<ClipFile>& shots, ShotGroup g) {
  std::vector<size_t> v;
  for (size_t i = 0; i < shots.size(); ++i)
    if (g == ShotGroup::All || is_gif(shots[i]) == (g == ShotGroup::Gifs)) v.push_back(i);
  return v;
}

ShotPlace clamp_shots(ShotPlace p, const std::vector<ClipFile>& shots) {
  const int n = int(shots_of(shots, p.group).size()), rows = (n + kClipCols - 1) / kClipCols;
  p.top = std::clamp(p.top, 0, std::max(0, rows - kClipGridRows));
  p.sel = std::clamp(p.sel, 0, std::max(0, n - 1));
  return p;
}

ShotPlace move_shot(ShotPlace p, const std::vector<ClipFile>& shots, int delta) {
  const int to = p.sel + delta, row = to / kClipCols;
  if (to < 0 || to >= int(shots_of(shots, p.group).size())) return p;
  p.sel = to;
  p.top = std::clamp(p.top, row - kClipGridRows + 1, row);
  return clamp_shots(p, shots);
}

ShotPlace keep_shots(ShotPlace p, const std::vector<ClipFile>& before, const std::vector<ClipFile>& now) {
  const std::vector<size_t> was = shots_of(before, p.group), is = shots_of(now, p.group);
  if (was.empty()) return clamp_shots({p.group, 0, 0}, now);
  const auto follow = [&](int i) {
    for (size_t k = size_t(std::max(i, 0)); k < was.size(); ++k)
      for (size_t n = 0; n < is.size(); ++n)
        if (now[is[n]].path == before[was[k]].path) return int(n);
    return std::max(0, int(is.size()) - 1);
  };
  p.sel = follow(p.sel);
  if (p.top > 0) p.top = follow(p.top * kClipCols) / kClipCols;
  return clamp_shots(p, now);
}

std::wstring shot_size_text(uint64_t bytes) {
  const uint64_t kb = (bytes + 500) / 1000, tenths = (bytes + 50'000) / 100'000;
  if (kb < 1000) return std::to_wstring(std::max<uint64_t>(kb, 1)) + L" KB";
  if (tenths < 100) return std::to_wstring(tenths / 10) + L"." + std::to_wstring(tenths % 10) + L" MB";
  return replay_size_text(bytes);
}

}  // namespace javil
