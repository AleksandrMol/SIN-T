#include "./x11Keyboard.h"

#include <X11/XKBlib.h>

#include <array>

#include "../keyboardLayout/keyboardLayout.h"

uint32_t findShortcutKey(void* display, uint32_t puglKey, uint32_t keycode) {
  auto* x11 = (Display*)display;

  if (!x11 || keycode > 255) {
    return puglKey;
  }

  XkbStateRec state{};

  if (XkbGetState(x11, XkbUseCoreKbd, &state) != Success) {
    return puglKey;
  }

  // Уровень 0 — символ без Shift: Ctrl+Shift+Z тоже даёт «z»
  std::array<uint32_t, XkbNumKbdGroups> groups{};

  for (int group = 0; group < XkbNumKbdGroups; group++) {
    groups[(size_t)group] = (uint32_t)XkbKeycodeToKeysym(x11, (KeyCode)keycode, group, 0);
  }

  return resolveShortcutKey(puglKey, (uint32_t)XkbKeycodeToKeysym(x11, (KeyCode)keycode, state.group, 0), groups);
}
