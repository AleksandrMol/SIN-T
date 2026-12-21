#pragma once

#include <array>
#include <complex>
#include <cstdint>

#include "../moduleDescriptor/moduleDescriptor.h"
#include "../effect/effect.h"
#include "../onePole/onePole.h"
#include "../svf/svf.h"
#include "./filter.h"

extern const ModuleDescriptor FILTER_DESCRIPTOR;

// Типы фильтра в порядке ступеней параметра filterType (D-110)
enum class FILTER_TYPE {
  LOW_PASS,
  HIGH_PASS,
  BAND_PASS,
  NOTCH,
};

// Наибольший порядок: 48 дБ/окт, по 6 дБ/окт на порядок (D-110)
constexpr uint32_t MAX_FILTER_ORDER = 8;

/**
 * Настройка фильтра, от которой зависит его кривая: для экрана (D-094). Pan и Key track кривую не меняют
 */
struct FilterShape {
  FILTER_TYPE type = FILTER_TYPE::LOW_PASS;
  uint32_t order = 1;
  float cutoff = 1000.0f;
  float res = 0.0f; // %
  float mix = 100.0f; // %
  float level = 100.0f; // Условные единицы (D-109)
};

/**
 * Настройка фильтра из значений параметров модуля в реальных единицах
 */
FilterShape readFilterShape(const ParameterValues& values);

/**
 * Усиление фильтра в дБ на частоте frequency: по тем же звеньям и формулам, что и звук, вместе с Mix и Level.
 * Частота дискретизации нужна, потому что звенья цифровые и у Найквиста кривая отличается от аналоговой
 */
double getFilterResponseDb(const FilterShape& shape, double frequency, double sampleRate);

/**
 * Есть ли у типа фильтра крутизна. Пока у всех, но будущий тип может её не иметь, и редактор тогда прячет переключатель (D-110)
 */
bool hasFilterSlope(FILTER_TYPE type);

/**
 * Затухание k = 1/Q звена второго порядка в фильтре Баттерворта порядка order (D-111).
 * Звенья идут по возрастанию добротности: у последнего она наибольшая, ему и достаётся резонанс
 */
float getButterworthDamping(uint32_t order, uint32_t stage);

/**
 * Фильтр как модуль графа и эффект (D-109, D-110): LP, HP, BP, Notch с крутизной 6–48 дБ/окт.
 * У каждого канала своя история
 */
class FilterProcessor : public EffectProcessor {
  public:
    FilterProcessor();
    void prepare(float sampleRate) override;
    void reset() override;

  private:
    void processEffect(const ProcessChunk& chunk) override;

    struct Channel {
      Filter legacy; // Прежний однополюсный фильтр: только LP 6 дБ/окт, звук старых проектов бит в бит
      OnePole onePole; // Звено первого порядка у нечётных порядков, кроме LP 6 дБ/окт
      std::array<Svf, MAX_FILTER_ORDER> stages;
    };

    struct Path {
      std::array<Channel, 2> channels;
      FILTER_TYPE type = FILTER_TYPE::LOW_PASS;
      uint32_t order = 0;
      double bandQ = 0.0; // Оценка усиления ненормированной полосы, общая для звеньев BP и Notch

      void reset();
    };

    std::array<Path, 2> paths;
    float sampleRate = 44100.0f;
    uint32_t current = 0;
    uint32_t fadeFrames = 441;
    uint32_t fadeLeft = 0;

    void processWet(Path& path, const ProcessChunk& chunk, AudioBuffer& output, uint32_t start, uint32_t end);
};
