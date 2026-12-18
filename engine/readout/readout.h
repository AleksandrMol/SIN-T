#pragma once

#include <array>
#include <atomic>
#include <memory>
#include <optional>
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
  HISTORY, // Последнее окно сигнала, от старого значения к новому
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

static_assert(std::atomic<float>::is_always_lock_free);
static_assert(std::atomic<uint64_t>::is_always_lock_free);

/**
 * Один писатель (звук). Шаг задаётся долей видимого окна, поэтому размер кольца
 * не зависит от частоты дискретизации и длительности периода.
 */
class ReadoutHistory {
  public:
    static constexpr uint32_t INTERVALS = 512;

    void clear();
    void push(uintptr_t source, double advance, float value);
    std::optional<std::vector<float>> snapshot() const;

  private:
    static constexpr uint32_t CAPACITY = INTERVALS + 1;
    std::array<std::atomic<float>, CAPACITY> samples{};
    std::atomic<uint64_t> published{0}; // Старшие 48 бит — номер последней точки, младшие 16 — длина

    // Только для писателя
    uint64_t last = 0;
    uint32_t count = 0;
    double fraction = 0;
    uintptr_t owner = 0;
};

struct ReadoutCell {
  std::atomic<float> value{};
  std::unique_ptr<ReadoutHistory> history;
};

/**
 * Записывает показание LAST. Ячеек может не быть: голос не последний (D-137), и тогда записывать некуда.
 * Вызывается из аудиопотока
 */
inline void writeReadout(ReadoutCell* cells, uint32_t index, float value) {
  if (cells) {
    cells[index].value.store(value, std::memory_order_relaxed);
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
 * Ставит показаниям LAST значения покоя, очищает историю. PEAK не трогает: нового максимума нет, а старый ещё не прочитан
 */
void writeIdleReadouts(const ReadoutTarget& target);
