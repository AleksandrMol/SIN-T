#include "./keyboardLayout.h"

#include <string_view>

uint32_t resolveShortcutKey(uint32_t key, uint32_t keycode) {
  const bool isSpecial = key >= 0xE000 && key <= 0xF8FF;

  if ((key == 0 || key > 0x7F) && !isSpecial) {
    if (const std::optional<char> letter = findLatinLetter(keycode)) {
      return (uint32_t)*letter;
    }
  }

  return key;
}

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
