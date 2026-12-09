#pragma once

#include <string_view>

namespace folio {

inline bool ValidUtf8(std::string_view text) {
  for (std::size_t offset = 0; offset < text.size();) {
    const auto first = static_cast<unsigned char>(text[offset++]);
    if (first < 0x80) continue;
    const int tails = first >= 0xf0 ? 3 : first >= 0xe0 ? 2 : 1;
    if (first < 0xc2 || first > 0xf4 || static_cast<std::size_t>(tails) > text.size() - offset) return false;
    const auto second = static_cast<unsigned char>(text[offset]);
    if ((first == 0xe0 && second < 0xa0) || (first == 0xed && second >= 0xa0) ||
        (first == 0xf0 && second < 0x90) || (first == 0xf4 && second >= 0x90)) return false;
    for (int n = 0; n < tails; ++n) {
      if ((static_cast<unsigned char>(text[offset++]) & 0xc0) != 0x80) return false;
    }
  }
  return true;
}

} // namespace folio
