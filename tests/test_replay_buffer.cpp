#include <windows.h>

#include <string>

#include "check.h"
#include "core/replay_buffer.h"

using namespace javil;

TEST(replay_buffer_ring_files) {
  CHECK(is_ring_file(L"header.bin"));
  CHECK(is_ring_file(L"piece-12.bin"));
  CHECK(is_ring_file(L"piece-0.bin"));
  CHECK(is_ring_file(L"cut.mp4"));
  CHECK(is_ring_file(L"PIECE-3.BIN"));
  CHECK(!is_ring_file(L"piece-.bin"));
  CHECK(!is_ring_file(L"piece-1x.bin"));
  CHECK(!is_ring_file(L"piece-1.bin.txt"));
  CHECK(!is_ring_file(L"clip.mp4"));
  CHECK(!is_ring_file(L"header.bin.part"));
  CHECK(!is_ring_file(L"notes.txt"));
  CHECK(!is_ring_file(L""));
}

TEST(replay_buffer_empty_leaves_foreign_files) {
  const std::wstring dir = javil_test::tmp_path(L"replay-buffer");
  CHECK(CreateDirectoryW(dir.c_str(), nullptr));
  const auto touch = [&](const wchar_t* name) {
    const HANDLE h = CreateFileW((dir + L"\\" + name).c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, 0, nullptr);
    if (h != INVALID_HANDLE_VALUE) CloseHandle(h);
  };
  const auto exists = [&](const wchar_t* name) {
    return GetFileAttributesW((dir + L"\\" + name).c_str()) != INVALID_FILE_ATTRIBUTES;
  };
  for (const wchar_t* n : {L"header.bin", L"piece-1.bin", L"piece-22.bin", L"cut.mp4", L"keep.txt", L"clip.mp4"})
    touch(n);
  CreateDirectoryW((dir + L"\\piece-5.bin").c_str(), nullptr);  // a folder with a ring name stays
  empty_buffer(dir);
  CHECK(!exists(L"header.bin"));
  CHECK(!exists(L"piece-1.bin"));
  CHECK(!exists(L"piece-22.bin"));
  CHECK(!exists(L"cut.mp4"));
  CHECK(exists(L"keep.txt"));
  CHECK(exists(L"clip.mp4"));
  CHECK(exists(L"piece-5.bin"));
  DeleteFileW((dir + L"\\keep.txt").c_str());
  DeleteFileW((dir + L"\\clip.mp4").c_str());
  RemoveDirectoryW((dir + L"\\piece-5.bin").c_str());
  CHECK(RemoveDirectoryW(dir.c_str()));
}
