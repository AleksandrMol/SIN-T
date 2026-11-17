#include "./keyboardLayout.h"

namespace {
  constexpr uint32_t NO_SYMBOL = 0;

  // Особые keysym X11: управляющие клавиши, цифровой блок, функциональные (XK_BackSpace, XK_KP_Add, XK_F1)
  constexpr uint32_t SPECIAL_FIRST = 0xFF00;
  constexpr uint32_t SPECIAL_LAST = 0xFFFF;

  bool isPrintableAscii(uint32_t keysym) {
    return keysym >= 0x20 && keysym <= 0x7E;
  }

  bool isLatinLetter(uint32_t keysym) {
    return keysym >= 'a' && keysym <= 'z';
  }
}

uint32_t resolveShortcutKey(uint32_t puglKey, uint32_t currentKeysym, std::span<const uint32_t> groupKeysyms) {
  if (isPrintableAscii(currentKeysym)) {
    return currentKeysym;
  }

  if (currentKeysym == NO_SYMBOL || (currentKeysym >= SPECIAL_FIRST && currentKeysym <= SPECIAL_LAST)) {
    return puglKey;
  }

  for (const uint32_t keysym : groupKeysyms) {
    if (isLatinLetter(keysym)) {
      return keysym;
    }
  }

  // Нелатинская клавиша без латинской пары: символу от pugl верить нельзя
  return NO_SYMBOL;
}
