#include "./readout.h"

void raiseReadout(ReadoutCell* cells, uint32_t index, float value) {
  if (!cells) {
    return;
  }

  ReadoutCell& cell = cells[index];
  float current = cell.load(std::memory_order_relaxed);

  // Если ячейку тем временем обнулил редактор, current получит новое значение и сравнение пойдёт заново
  while (current < value && !cell.compare_exchange_weak(current, value, std::memory_order_relaxed)) {}
}

float takeReadout(ReadoutCell& cell, READOUT_KIND kind) {
  return kind == READOUT_KIND::PEAK
    ? cell.exchange(0.0f, std::memory_order_relaxed)
    : cell.load(std::memory_order_relaxed);
}

void writeIdleReadouts(const ReadoutTarget& target) {
  const std::vector<ReadoutDescriptor>& descriptors = *target.descriptors;

  for (uint32_t index = 0; index < descriptors.size(); index++) {
    if (descriptors[index].kind == READOUT_KIND::LAST) {
      target.cells[index].store(descriptors[index].idleValue, std::memory_order_relaxed);
    }
  }
}
