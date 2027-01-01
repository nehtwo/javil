#include <set>
#include <string>

#include "check.h"
#include "core/format.h"
#include "core/gabriel.h"
#include "core/panel_layout.h"

using namespace javil;

TEST(gabriel_quotes_have_text_and_a_verse) {
  const auto q = gabriel_quotes();
  CHECK(q.size() >= 10);
  std::set<std::wstring> refs;
  for (const GabrielQuote& g : q) {
    CHECK(!g.text.empty() && g.text.size() <= 160);  // fits the plate at a readable size
    CHECK(g.text.back() == L'.');
    CHECK(g.ref.starts_with(L"LUKE 1:") || g.ref.starts_with(L"DANIEL "));
    refs.insert(std::wstring(g.ref));
  }
  CHECK_EQ(refs.size(), q.size());  // one quote per verse
}

TEST(gabriel_annunciation_wording) {
  bool found = false;
  for (const GabrielQuote& g : gabriel_quotes())
    if (g.ref == L"LUKE 1:28")
      found = g.text == L"Hail, full of grace, the Lord is with thee: blessed art thou among women.";
  CHECK(found);
}

TEST(next_quote_never_repeats_and_reaches_all) {
  const int n = 14;
  std::set<int> seen;
  int cur = 3;
  for (uint32_t r = 0; r < 200; ++r) {
    const int next = next_quote(cur, n, r * 2654435761u);
    CHECK(next != cur);
    CHECK(next >= 0 && next < n);
    seen.insert(next);
    cur = next;
  }
  CHECK_EQ(int(seen.size()), n);
  CHECK_EQ(next_quote(0, 1, 7), 0);
  CHECK(next_quote(-1, n, 5) >= 0);
}

TEST(header_lines_fit_beside_the_wordmark) {
  const panel::Layout l = panel::layout(panel::Page::Capture, {24, 30, 60, 120}, {});
  const size_t cols = size_t(l.tagline.w() / panel::text_w(1));
  std::set<std::wstring> seen;
  CHECK(kHeaderLineCount >= 15);
  for (int i = 0; i < kHeaderLineCount; ++i) {
    const GabrielQuote& q = header_line(i);
    const auto said = header_text(i, cols);
    CHECK(!said.empty() && said.size() <= 2);
    std::wstring all;
    for (const std::wstring& s : said) {
      CHECK(s.size() <= cols);
      all += (all.empty() ? L"" : L" ") + s;
    }
    // In speech marks, then the verse, which stays in one piece on the last line.
    const std::wstring ref(q.ref);
    CHECK(all == L"\"" + std::wstring(q.text) + L"\"" + (ref.empty() ? L"" : L" " + ref));
    CHECK(said.back().ends_with(ref) && ref.empty() == (i == kBreakfastLine));
    seen.insert(all);
  }
  CHECK_EQ(int(seen.size()), kHeaderLineCount);
  CHECK(header_line(3).ref == L"LUKE 1:28" && header_line(11).ref == L"PSALM 120:4");
  CHECK(header_text(12, 40) == (std::vector<std::wstring>{L"\"The Lord is thy keeper.\"", L"PSALM 120:5"}));
  CHECK(header_line(kBreakfastLine).text == L"I'd really love a full english breakfast right now :P");
}

TEST(header_line_is_breakfast_once_in_fifty) {
  int breakfast = 0;
  std::set<int> seen;
  for (uint32_t r = 0; r < 5000; ++r) {
    const int next = next_header_line(3, r);
    CHECK(next >= 0 && next < kHeaderLineCount);
    breakfast += next == kBreakfastLine;
    seen.insert(next);
  }
  CHECK_EQ(breakfast, 100);
  CHECK_EQ(int(seen.size()), kHeaderLineCount - 1);  // all but the last one shown
}

TEST(header_line_differs_from_the_last_one) {
  for (int last = 0; last < kHeaderLineCount; ++last)
    for (uint32_t r = 0; r < 2000; ++r) {
      const int next = next_header_line(last, r);
      CHECK(next >= 0 && next < kHeaderLineCount && next != last);
    }
}

TEST(header_line_argument) {
  CHECK_EQ(parse_header_line(L"0"), 0);
  CHECK_EQ(parse_header_line(L"18"), 18);
  for (const wchar_t* bad : {L"", L"19", L"-1", L"x", L"3x", L" 3", L"99999999999"}) CHECK_EQ(parse_header_line(bad), -1);
}
