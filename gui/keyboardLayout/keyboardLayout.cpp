#include "./keyboardLayout.h"

#include <string_view>

std::optional<char> findLatinLetter(uint32_t keycode) {
  constexpr struct {
    uint32_t first;
    std::string_view letters;
  } ROWS[] = {
    { 24, "qwertyuiop" },
    { 38, "asdfghjkl" },
    { 52, "zxcvbnm" },
  };

  for (const auto& row : ROWS) {
    if (keycode >= row.first && keycode < row.first + row.letters.size()) {
      return row.letters[keycode - row.first];
    }
  }

  return std::nullopt;
}
