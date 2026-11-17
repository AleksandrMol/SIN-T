#pragma once

#include <cstdint>
#include <span>

/**
 * Символ клавиши для сочетаний (Ctrl+Z и другие). pugl в нелатинской раскладке присылает в символе случайные байты:
 * XLookupString не находит для «я» символа Latin-1, а событие pugl создаётся не обнулённым. Поэтому символ
 * берётся из раскладок X11 (keysym) этой физической клавиши, как делают GTK и Qt:
 * - в текущей раскладке там печатный ASCII — он и есть символ (латиница, Dvorak, AZERTY);
 * - там особая клавиша (Esc, стрелки, клавиши цифрового блока) — символ от pugl, особые клавиши она заполняет верно;
 * - там не латиница («я») — латинская буква той же клавиши из другой раскладки системы.
 * currentKeysym — keysym без Shift в текущей раскладке, groupKeysyms — без Shift во всех раскладках
 */
uint32_t resolveShortcutKey(uint32_t puglKey, uint32_t currentKeysym, std::span<const uint32_t> groupKeysyms);
