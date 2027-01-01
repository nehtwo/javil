#include "core/gabriel.h"

#include <algorithm>
#include <iterator>

#include "core/format.h"

namespace javil {
namespace {

// Word for word from the Douay-Rheims. Where a verse opens with narration ("And the angel said to her:") only the
// spoken words are kept; a long verse is cut at a clause break (1:32 after "his father", 1:35 after its first
// sentence, Daniel 9:23 from "therefore"), with its first letter capitalised and a full stop at the end.
constexpr GabrielQuote kQuotes[] = {
    {L"Fear not, Zachary, for thy prayer is heard; and thy wife Elizabeth shall bear thee a son, and thou shalt "
     L"call his name John.",
     L"LUKE 1:13"},
    {L"And thou shalt have joy and gladness, and many shall rejoice in his nativity.", L"LUKE 1:14"},
    {L"I am Gabriel, who stand before God: and am sent to speak to thee, and to bring thee these good tidings.",
     L"LUKE 1:19"},
    {L"Hail, full of grace, the Lord is with thee: blessed art thou among women.", L"LUKE 1:28"},
    {L"Fear not, Mary, for thou hast found grace with God.", L"LUKE 1:30"},
    {L"Behold thou shalt conceive in thy womb, and shalt bring forth a son; and thou shalt call his name Jesus.",
     L"LUKE 1:31"},
    {L"He shall be great, and shall be called the Son of the most High; and the Lord God shall give unto him the "
     L"throne of David his father.",
     L"LUKE 1:32"},
    {L"And of his kingdom there shall be no end.", L"LUKE 1:33"},
    {L"The Holy Ghost shall come upon thee, and the power of the most High shall overshadow thee.", L"LUKE 1:35"},
    {L"Because no word shall be impossible with God.", L"LUKE 1:37"},
    {L"Understand, O son of man, for in the time of the end the vision shall be fulfilled.", L"DANIEL 8:17"},
    {L"I will shew thee what things are to come to pass in the end of the malediction: for the time hath its end.",
     L"DANIEL 8:19"},
    {L"O Daniel, I am now come forth to teach thee, and that thou mightest understand.", L"DANIEL 9:22"},
    {L"Therefore do thou mark the word, and understand the vision.", L"DANIEL 9:23"},
};

// Settings' header, two lines of 40 characters with the verse: short clauses of the same translation, narration and openings
// ("For", "Behold he") left out, with a capital and a full stop.
constexpr GabrielQuote kHeaderLines[kHeaderLineCount] = {
    // Gabriel
    {L"Fear not, Zachary, for thy prayer is heard.", L"LUKE 1:13"},
    {L"Thou shalt have joy and gladness.", L"LUKE 1:14"},
    {L"I am Gabriel, who stand before God.", L"LUKE 1:19"},
    {L"Hail, full of grace, the Lord is with thee.", L"LUKE 1:28"},
    {L"Fear not, Mary, for thou hast found grace with God.", L"LUKE 1:30"},
    {L"Of his kingdom there shall be no end.", L"LUKE 1:33"},
    {L"No word shall be impossible with God.", L"LUKE 1:37"},
    {L"I am now come forth to teach thee.", L"DANIEL 9:22"},
    // Watching over. The psalms by this translation's own numbers: 90 and 120 are 91 and 121 in most others.
    {L"Under his wings thou shalt trust.", L"PSALM 90:4"},
    {L"He hath given his angels charge over thee.", L"PSALM 90:11"},
    {L"In their hands they shall bear thee up.", L"PSALM 90:12"},
    {L"He shall neither slumber nor sleep, that keepeth Israel.", L"PSALM 120:4"},
    {L"The Lord is thy keeper.", L"PSALM 120:5"},
    {L"The Lord keepeth thee from all evil.", L"PSALM 120:7"},
    {L"May the Lord keep thy coming in and thy going out.", L"PSALM 120:8"},
    {L"Behold I will send my angel, who shall go before thee.", L"EXODUS 23:20"},
    {L"The Lord bless thee, and keep thee.", L"NUMBERS 6:24"},
    {L"The Lord turn his countenance to thee, and give thee peace.", L"NUMBERS 6:26"},
    {L"I'd really love a full english breakfast right now :P", L""},
};

}  // namespace

std::span<const GabrielQuote> gabriel_quotes() { return kQuotes; }

int next_quote(int current, int count, uint32_t random) {
  if (count <= 1) return 0;
  if (current < 0 || current >= count) return int(random % uint32_t(count));
  // One of the other count-1 indices, uniformly.
  const int k = int(random % uint32_t(count - 1));
  return k >= current ? k + 1 : k;
}

const GabrielQuote& header_line(int i) { return kHeaderLines[std::clamp(i, 0, kHeaderLineCount - 1)]; }

std::vector<std::wstring> header_text(int i, size_t cols) {
  const GabrielQuote& q = header_line(i);
  std::wstring said = L"\"" + std::wstring(q.text) + L"\"", ref(q.ref);
  if (ref.empty()) return wrap_words(said, cols);
  if (said.size() <= cols) return {said, ref};
  std::vector<std::wstring> v = wrap_words(said, cols);
  if (v.back().size() + 1 + ref.size() <= cols) v.back() += L" " + ref;  // never parted
  else v.push_back(ref);
  return v;
}

int next_header_line(int last, uint32_t random) {
  if (random % 50 == 0 && last != kBreakfastLine) return kBreakfastLine;
  return next_quote(last, kBreakfastLine, random / 50);
}

int parse_header_line(std::wstring_view s) {
  if (s.empty() || s.size() > 2) return -1;
  int n = 0;
  for (wchar_t c : s) {
    if (c < L'0' || c > L'9') return -1;
    n = n * 10 + (c - L'0');
  }
  return n < kHeaderLineCount ? n : -1;
}

}  // namespace javil
