#pragma once

#include <cstdint>
#include <optional>

/**
 * Латинская буква физической клавиши по коду клавиши X11, как в раскладке QWERTY. Код X11 — код evdev + 8,
 * он не зависит от раскладки: горячие клавиши (Ctrl+Z) работают и при русской, где на этой клавише «я».
 * Пусто, если клавиша не буквенная
 */
std::optional<char> findLatinLetter(uint32_t keycode);
