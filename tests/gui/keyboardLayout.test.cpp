#include <doctest/doctest.h>

#include "../../gui/keyboardLayout/keyboardLayout.h"

TEST_CASE("Буква берётся по физической клавише: сочетания работают в любой раскладке (D-122)") {
  // Коды X11 стандартной клавиатуры: evdev + 8
  CHECK(findLatinLetter(52) == 'z');
  CHECK(findLatinLetter(29) == 'y');
  CHECK(findLatinLetter(54) == 'c');
  CHECK(findLatinLetter(55) == 'v');
  CHECK(findLatinLetter(40) == 'd');
  CHECK(findLatinLetter(38) == 'a');
  CHECK(findLatinLetter(42) == 'g');
  CHECK(findLatinLetter(24) == 'q');
  CHECK(findLatinLetter(33) == 'p');
  CHECK(findLatinLetter(58) == 'm');

  // Скобки, цифры и пробел не буквы
  CHECK_FALSE(findLatinLetter(34));
  CHECK_FALSE(findLatinLetter(47));
  CHECK_FALSE(findLatinLetter(59));
  CHECK_FALSE(findLatinLetter(10));
  CHECK_FALSE(findLatinLetter(65));
}

TEST_CASE("Сочетание в русской раскладке: и «я», и пустой символ на месте Z дают Z, ASCII и особые клавиши не меняются") {
  constexpr uint32_t Z_KEYCODE = 52;
  constexpr uint32_t ESCAPE_KEYCODE = 9;

  CHECK(resolveShortcutKey(0x044F, Z_KEYCODE) == 'z'); // «я»
  CHECK(resolveShortcutKey(0, Z_KEYCODE) == 'z');
  CHECK(resolveShortcutKey('z', Z_KEYCODE) == 'z');

  // Dvorak: на месте Z точка с запятой, это другое сочетание
  CHECK(resolveShortcutKey(';', Z_KEYCODE) == ';');

  // Esc pugl (PUGL_KEY_ESCAPE = 0x1B) и F1 (0xE000) остаются собой
  CHECK(resolveShortcutKey(0x1B, ESCAPE_KEYCODE) == 0x1B);
  CHECK(resolveShortcutKey(0xE000, 67) == 0xE000);

  // Пустой символ не у буквенной клавиши остаётся пустым
  CHECK(resolveShortcutKey(0, 10) == 0);
}
