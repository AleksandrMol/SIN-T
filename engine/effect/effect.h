#pragma once

#include <cstdint>
#include <vector>

#include "../moduleProcessor/moduleProcessor.h"
#include "../parameterDescriptor/parameterDescriptor.h"

// Число общих параметров эффекта: Mix, Pan, Level (D-109)
constexpr uint32_t EFFECT_PARAMETER_COUNT = 3;

/**
 * Параметры эффекта: собственные и за ними общие Mix, Pan, Level (D-109).
 * Значение Mix по умолчанию у каждого эффекта своё: при 50 % фильтр в старых проектах стал бы наполовину сухим
 */
std::vector<ParameterDescriptor> withEffectParameters(std::vector<ParameterDescriptor> own, float mixDefault);

/**
 * Множитель громкости для Level в условных единицах: каждое удвоение даёт +10 дБ,
 * 100 — ровно 1, 200 — вдвое громче на слух, 0 — тишина (D-109)
 */
float toLevelGain(float level);

/**
 * Сводит сухой и обработанный сигналы по общим параметрам эффекта (D-109).
 * wet содержит обработанный сигнал и получает итог. firstParameter — индекс Mix среди параметров куска.
 * При Mix 100 %, Pan 0 и Level 100 обработанный сигнал не меняется ни в одном бите
 */
void mixEffectOutput(const ProcessChunk& chunk, uint32_t firstParameter, const AudioBuffer& dry, AudioBuffer& wet);

// Эффект обрабатывает один стереовход. Общие параметры всегда применяются после его DSP.
class EffectProcessor : public ModuleProcessor {
  public:
    void process(const ProcessChunk& chunk) final;

    // D-164. Первое свойство постоянно и читается при сборке плана.
    // Состояние хвоста проверяет только аудиопоток.
    virtual bool canHaveTail() const { return false; }
    virtual bool hasTail() const { return false; }
    bool carriesTail(const ParameterRamp* parameters, bool incoming) const;

  protected:
    explicit EffectProcessor(uint32_t mixIndex) : mixIndex(mixIndex) {}
    virtual void processEffect(const ProcessChunk& chunk) = 0;

  private:
    const uint32_t mixIndex;
};
