#include "./effect.h"

#include <algorithm>
#include <cmath>
#include <utility>

namespace {
  constexpr float PERCENT = 100.0f;
  constexpr float PAN_RANGE = 100.0f;
  constexpr float LEVEL_UNITY = 100.0f;
  constexpr float LEVEL_MAX = 200.0f;

  // Показатель степени: удвоение Level даёт +10 дБ, то есть множитель 10^(10/20) = 2^показатель
  constexpr double LEVEL_EXPONENT = 1.6609640474436813; // log₂10 / 2

  /**
   * Баланс по Pan -1..1: ближний к стороне канал остаётся как был, дальний затухает (D-111).
   * Сигнал уже стерео, поэтому это не панорама с постоянной мощностью
   */
  std::pair<float, float> toBalance(float position) {
    return { std::min(1.0f, 1.0f - position), std::min(1.0f, 1.0f + position) };
  }
}

std::vector<ParameterDescriptor> withEffectParameters(std::vector<ParameterDescriptor> own, float mixDefault) {
  own.push_back({
    .key = "mix",
    .name = "Mix",
    .minValue = 0.0f,
    .maxValue = PERCENT,
    .defaultValue = mixDefault,
    .unit = "%",
    .isModulatable = true,
    .decimals = 0,
  });
  own.push_back({
    .key = "pan",
    .name = "Pan",
    .minValue = -PAN_RANGE,
    .maxValue = PAN_RANGE,
    .defaultValue = 0.0f,
    .isModulatable = true,
    .decimals = 0,
  });
  own.push_back({
    .key = "level",
    .name = "Level",
    .minValue = 0.0f,
    .maxValue = LEVEL_MAX,
    .defaultValue = LEVEL_UNITY,
    .isModulatable = true,
    .decimals = 0,
  });

  return own;
}

float toLevelGain(float level) {
  return (float)std::pow((double)std::max(level, 0.0f) / (double)LEVEL_UNITY, LEVEL_EXPONENT);
}

void mixEffectOutput(const ProcessChunk& chunk, uint32_t firstParameter, const AudioBuffer& dry, AudioBuffer& wet) {
  const ParameterRamp& mix = chunk.parameters[firstParameter];
  const ParameterRamp& pan = chunk.parameters[firstParameter + 1];
  const ParameterRamp& level = chunk.parameters[firstParameter + 2];

  // Степень считается только на концах куска, между ними множитель интерполируется
  const ParameterRamp gain = { toLevelGain(level.start), toLevelGain(level.end) };

  for (uint32_t frame = 0; frame < chunk.frames; frame++) {
    const float wetAmount = chunk.at(mix, frame) / PERCENT;
    const float dryAmount = 1.0f - wetAmount;
    const float position = chunk.at(pan, frame) / PAN_RANGE;
    const float value = chunk.at(gain, frame);

    // Обработанный сигнал уходит в сторону Pan, сухой — в противоположную
    const auto [wetLeft, wetRight] = toBalance(position);
    const auto [dryLeft, dryRight] = toBalance(-position);

    wet.left[frame] = value * (wetAmount * wetLeft * wet.left[frame] + dryAmount * dryLeft * dry.left[frame]);
    wet.right[frame] = value * (wetAmount * wetRight * wet.right[frame] + dryAmount * dryRight * dry.right[frame]);
  }
}

bool EffectProcessor::carriesTail(const ParameterRamp* parameters, bool incoming) const {
  const auto& mix = parameters[this->mixIndex];
  const auto& level = parameters[this->mixIndex + 2];
  return (level.start > 0 || level.end > 0) && (incoming || ((mix.start > 0 || mix.end > 0) && this->hasTail()));
}

void EffectProcessor::process(const ProcessChunk& chunk) {
  this->processEffect(chunk);
  mixEffectOutput(chunk, this->mixIndex, *chunk.inputs[0], *chunk.outputs[0]);
}
