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
