#include "core/gabriel.h"

#include <iterator>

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

}  // namespace

std::span<const GabrielQuote> gabriel_quotes() { return kQuotes; }

int next_quote(int current, int count, uint32_t random) {
  if (count <= 1) return 0;
  if (current < 0 || current >= count) return int(random % uint32_t(count));
  // One of the other count-1 indices, uniformly.
  const int k = int(random % uint32_t(count - 1));
  return k >= current ? k + 1 : k;
}

}  // namespace javil
