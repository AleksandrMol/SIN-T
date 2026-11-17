#pragma once

#include <cstdint>

/**
 * Символ клавиши для сочетаний по раскладкам X11 (resolveShortcutKey). display — Display* из puglGetNativeWorld.
 * Отдельный файл: заголовки X11 определяют макросы None, Bool, Status, с которыми не уживаются RmlUi и pugl
 */
uint32_t findShortcutKey(void* display, uint32_t puglKey, uint32_t keycode);
