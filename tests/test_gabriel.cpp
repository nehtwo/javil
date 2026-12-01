#include <set>
#include <string>

#include "check.h"
#include "core/gabriel.h"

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
