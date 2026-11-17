#include <doctest/doctest.h>

#include <array>
#include <cstdint>

#include "../../gui/keyboardLayout/keyboardLayout.h"

namespace {
  // Символ от pugl в русской раскладке — случайные байты (лог из Reaper 17 ноября)
  constexpr uint32_t GARBAGE = 0xA2656B00;
  constexpr uint32_t CYRILLIC_YA = 0x6D1; // XK_Cyrillic_ya
  constexpr uint32_t CYRILLIC_HA = 0x6C8; // XK_Cyrillic_ha, на клавише «[»
  constexpr uint32_t XK_ESCAPE = 0xFF1B;
  constexpr uint32_t XK_KP_ADD = 0xFFAB;
  constexpr uint32_t PUGL_ESCAPE = 0x1B;
  constexpr uint32_t PUGL_PAD_ADD = 0xE0AB;
}

TEST_CASE("Сочетание в русской раскладке берётся по латинской букве той же клавиши, мусор от pugl не мешает (D-122)") {
  const std::array<uint32_t, 2> zKey = { 'z', CYRILLIC_YA };

  CHECK(resolveShortcutKey(GARBAGE, CYRILLIC_YA, zKey) == 'z');
  CHECK(resolveShortcutKey(0x1, CYRILLIC_YA, zKey) == 'z');
  CHECK(resolveShortcutKey(0xE053, CYRILLIC_YA, zKey) == 'z');

  // Русская раскладка первой в системе: латиница всё равно находится
  const std::array<uint32_t, 2> russianFirst = { CYRILLIC_YA, 'z' };

  CHECK(resolveShortcutKey(GARBAGE, CYRILLIC_YA, russianFirst) == 'z');
}

TEST_CASE("В латинских раскладках символ берётся из текущей раскладки: Dvorak и AZERTY не путаются с QWERTY") {
  const std::array<uint32_t, 1> qwerty = { 'z' };

  CHECK(resolveShortcutKey('z', 'z', qwerty) == 'z');

  // Dvorak: на месте Z точка с запятой, это другое сочетание
  const std::array<uint32_t, 1> dvorak = { ';' };

  CHECK(resolveShortcutKey(';', ';', dvorak) == ';');

  // AZERTY: на месте Q буква A
  const std::array<uint32_t, 1> azerty = { 'a' };

  CHECK(resolveShortcutKey('a', 'a', azerty) == 'a');

  // Пробел, «=» и «-» есть и в русской раскладке
  CHECK(resolveShortcutKey(GARBAGE, ' ', std::array<uint32_t, 2>{ ' ', ' ' }) == ' ');
  CHECK(resolveShortcutKey(GARBAGE, '=', std::array<uint32_t, 2>{ '=', '=' }) == '=');
}

TEST_CASE("Особые клавиши берутся от pugl, нелатинская клавиша без латинской пары не даёт символа") {
  CHECK(resolveShortcutKey(PUGL_ESCAPE, XK_ESCAPE, std::array<uint32_t, 2>{ XK_ESCAPE, XK_ESCAPE }) == PUGL_ESCAPE);
  CHECK(resolveShortcutKey(PUGL_PAD_ADD, XK_KP_ADD, std::array<uint32_t, 2>{ XK_KP_ADD, XK_KP_ADD }) == PUGL_PAD_ADD);

  // «х» на клавише «[»: латинской буквы на ней нет, мусор от pugl не должен стать сочетанием
  CHECK(resolveShortcutKey(GARBAGE, CYRILLIC_HA, std::array<uint32_t, 2>{ '[', CYRILLIC_HA }) == 0);
}
