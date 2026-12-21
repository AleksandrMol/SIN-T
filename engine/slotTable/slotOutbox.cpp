#include "./slotOutbox.h"

void SlotOutbox::raise(uint32_t slot, uint8_t flag) {
  this->flags[slot].fetch_or(flag, std::memory_order_release);
  this->hasEvents.store(true, std::memory_order_release);
}

void SlotOutbox::beginGesture(uint32_t slot) {
  this->editorGestures[slot] = true;

  uint8_t events = this->flags[slot].load(std::memory_order_relaxed);
  uint8_t next;

  // Конец прошлого движения хост ещё не видел. Для него это одно движение: иначе порядок
  // «начало, значение, конец» закрыл бы новое движение раньше времени
  do {
    next = events & FLAG_END ? events & ~FLAG_END : events | FLAG_BEGIN;
  } while (!this->flags[slot].compare_exchange_weak(events, next, std::memory_order_release, std::memory_order_relaxed));

  this->hasEvents.store(true, std::memory_order_release);
}

void SlotOutbox::post(uint32_t slot, float value) {
  this->values[slot].store(value, std::memory_order_release);
  this->raise(slot, FLAG_VALUE);
}

void SlotOutbox::endGesture(uint32_t slot) {
  // Запоздалое отпускание после загрузки не должно закрыть жест по новому адресу
  if (this->editorGestures[slot]) {
    this->editorGestures[slot] = false;
    this->raise(slot, FLAG_END);
  }
}

void SlotOutbox::reset() {
  this->editorGestures.fill(false);

  for (auto& events : this->flags) {
    events.store(FLAG_RESET, std::memory_order_release);
  }

  this->hasEvents.store(true, std::memory_order_release);
}

void SlotOutbox::reset(uint32_t slot) {
  this->editorGestures[slot] = false;
  this->flags[slot].store(FLAG_RESET, std::memory_order_release);
  this->hasEvents.store(true, std::memory_order_release);
}
