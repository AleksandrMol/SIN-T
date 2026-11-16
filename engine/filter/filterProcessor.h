#pragma once

#include <array>
#include <cstdint>

#include "../moduleDescriptor/moduleDescriptor.h"
#include "../moduleProcessor/moduleProcessor.h"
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
 * Затухание k = 1/Q звена второго порядка в фильтре Баттерворта порядка order (D-111).
 * Звенья идут по возрастанию добротности: у последнего она наибольшая, ему и достаётся резонанс
 */
float getButterworthDamping(uint32_t order, uint32_t stage);

/**
 * Фильтр как модуль графа и эффект (D-109, D-110): LP, HP, BP, Notch с крутизной 6–48 дБ/окт.
 * У каждого канала своя история
 */
class FilterProcessor : public ModuleProcessor {
  public:
    void prepare(float sampleRate) override;
    void reset() override;
    void process(const ProcessChunk& chunk) override;

  private:
    struct Channel {
      Filter legacy; // Прежний однополюсный фильтр: только LP 6 дБ/окт, звук старых проектов бит в бит
      OnePole onePole; // Звено первого порядка у нечётных порядков, кроме LP 6 дБ/окт
      std::array<Svf, MAX_FILTER_ORDER> stages;
    };

    std::array<Channel, 2> channels;
    float sampleRate = 44100.0f;

    // Тип и порядок прошлого куска: при смене неиспользуемые звенья очищаются
    FILTER_TYPE lastType = FILTER_TYPE::LOW_PASS;
    uint32_t lastOrder = 0;
};
