#include "./x11Keyboard.h"

#include <X11/XKBlib.h>
#include <X11/keysym.h>

#include <array>

#include "../keyboardLayout/keyboardLayout.h"

uint32_t findShortcutKey(void* display, uint32_t puglKey, uint32_t keycode) {
  auto* x11 = (Display*)display;

  if (!x11 || keycode > 255) {
    return puglKey;
  }

  // Уровень 0 — символ без Shift: Ctrl+Shift+Z тоже даёт «z». Раскладки клиент X11 держит у себя, запроса к серверу нет
  std::array<uint32_t, XkbNumKbdGroups> groups{};

  for (int group = 0; group < XkbNumKbdGroups; group++) {
    groups[(size_t)group] = (uint32_t)XkbKeycodeToKeysym(x11, (KeyCode)keycode, group, 0);
  }

  // Пробел и управляющие клавиши одинаковы во всех раскладках: текущая раскладка не нужна.
  // Это запрос к X-серверу, а зажатый Space присылает нажатия десятки раз в секунду
  if (groups[0] == XK_space) {
    return XK_space;
  }

  if (groups[0] >= 0xFF00 && groups[0] <= 0xFFFF) {
    return puglKey;
  }

  XkbStateRec state{};

  if (XkbGetState(x11, XkbUseCoreKbd, &state) != Success) {
    return puglKey;
  }

  return resolveShortcutKey(puglKey, groups[(size_t)state.group], groups);
}
