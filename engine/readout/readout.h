#pragma once

#include <atomic>
#include <cstdint>
#include <string>
#include <vector>

// Сколько показаний может объявить один модуль
constexpr uint32_t MAX_MODULE_READOUTS = 8;

/**
 * Как редактор читает показание (D-145)
 */
enum class READOUT_KIND {
  LAST, // Последнее значение: указатель, уровень модуляции
  PEAK, // Максимум с прошлого чтения: чтение забирает его и обнуляет, поэтому короткий пик между кадрами не пропадает
};

/**
 * Показание модуля: данные от звука к редактору (D-136, D-145). Как параметр, только в обратную сторону.
 * Модуль объявляет его в описании, пишет из звука, редактор читает по модулю и ключу
 */
struct ReadoutDescriptor {
  std::string key;
  READOUT_KIND kind = READOUT_KIND::LAST;
  float idleValue = 0.0f; // Значение LAST, пока модуль не звучит: нет голосов или модуль не исполняется
};

/**
 * Ячейка показания. Пишет аудиопоток, читает главный: одно число, поэтому хватает атомарной записи без блокировок
 */
using ReadoutCell = std::atomic<float>;
static_assert(ReadoutCell::is_always_lock_free);

/**
 * Записывает показание LAST. Ячеек может не быть: голос не последний (D-137), и тогда записывать некуда.
 * Вызывается из аудиопотока
 */
inline void writeReadout(ReadoutCell* cells, uint32_t index, float value) {
  if (cells) {
    cells[index].store(value, std::memory_order_relaxed);
  }
}

/**
 * Поднимает показание PEAK до value, если оно меньше. Вызывается из аудиопотока
 */
void raiseReadout(ReadoutCell* cells, uint32_t index, float value);

/**
 * Читает показание: PEAK забирается и обнуляется одной атомарной операцией. Вызывается на главном потоке
 */
float takeReadout(ReadoutCell& cell, READOUT_KIND kind);

/**
 * Ячейки модуля в плане: по ним пишутся значения покоя
 */
struct ReadoutTarget {
  ReadoutCell* cells;
  const std::vector<ReadoutDescriptor>* descriptors;
};

/**
 * Ставит показаниям LAST значения покоя. PEAK не трогает: нового максимума нет, а старый ещё не прочитан
 */
void writeIdleReadouts(const ReadoutTarget& target);
