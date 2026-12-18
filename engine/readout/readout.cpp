#include "./readout.h"

#include <algorithm>
#include <cmath>

void ReadoutHistory::clear() {
  if (this->count) {
    this->count = 0;
    this->fraction = 0;
    this->published.store(0, std::memory_order_release);
  }
}

void ReadoutHistory::push(uintptr_t source, double advance, float value) {
  if (source != this->owner) {
    this->clear();
    this->owner = source;
  }

  this->fraction += advance * INTERVALS;
  const double steps = std::floor(this->fraction);
  this->fraction -= steps;

  // На быстрых частотах один кусок покрывает несколько точек экрана.
  const uint32_t added = (uint32_t)std::min((double)CAPACITY, steps + (this->count == 0 ? 1 : 0));
  this->count = std::min(CAPACITY, this->count + added);

  if (added) {
    // Перед перезаписью старых точек делаем предыдущий снимок недействительным.
    this->published.store(UINT64_MAX, std::memory_order_release);

    for (uint32_t i = 0; i < added; i++) {
      this->samples[++this->last % CAPACITY].store(value, std::memory_order_release);
    }

    this->published.store((this->last << 16) | this->count, std::memory_order_release);
  } else {
    this->samples[this->last % CAPACITY].store(value, std::memory_order_release);
  }
}

std::optional<std::vector<float>> ReadoutHistory::snapshot() const {
  const uint64_t state = this->published.load(std::memory_order_acquire);

  if (state == UINT64_MAX) {
    return std::nullopt;
  }

  const uint32_t size = state & 0xffff;
  const uint64_t end = (state >> 16) + 1;
  std::vector<float> result(size);

  for (uint32_t i = 0; i < size; i++) {
    result[i] = this->samples[(end - size + i) % CAPACITY].load(std::memory_order_acquire);
  }

  // Кольцо сдвинулось при копировании. Редактор оставит прошлый кадр до следующего тика.
  if (state != this->published.load(std::memory_order_acquire)) {
    return std::nullopt;
  }

  return result;
}

void raiseReadout(ReadoutCell* cells, uint32_t index, float value) {
  if (!cells) {
    return;
  }

  auto& cell = cells[index].value;
  float current = cell.load(std::memory_order_relaxed);

  // Если ячейку тем временем обнулил редактор, current получит новое значение и сравнение пойдёт заново
  while (current < value && !cell.compare_exchange_weak(current, value, std::memory_order_relaxed)) {}
}

float takeReadout(ReadoutCell& cell, READOUT_KIND kind) {
  return kind == READOUT_KIND::PEAK
    ? cell.value.exchange(0.0f, std::memory_order_relaxed)
    : cell.value.load(std::memory_order_relaxed);
}

void writeIdleReadouts(const ReadoutTarget& target) {
  const std::vector<ReadoutDescriptor>& descriptors = *target.descriptors;

  for (uint32_t index = 0; index < descriptors.size(); index++) {
    if (target.cells[index].history) {
      target.cells[index].history->clear();
    } else if (descriptors[index].kind == READOUT_KIND::LAST) {
      target.cells[index].value.store(descriptors[index].idleValue, std::memory_order_relaxed);
    }
  }
}
