#include "./effect.h"

#include <algorithm>
#include <cmath>

namespace {
  constexpr float PERCENT = 100.0f;
  constexpr float PAN_RANGE = 100.0f;
  constexpr float LEVEL_UNITY = 100.0f;
  constexpr float LEVEL_MAX = 200.0f;

  // Показатель степени: удвоение Level даёт +10 дБ, то есть множитель 10^(10/20) = 2^показатель
  constexpr double LEVEL_EXPONENT = 1.6609640474436813; // log₂10 / 2

  struct MixCoefficients {
    float wetLeft;
    float wetRight;
    float dryLeft;
    float dryRight;
    float gain;

    void apply(const AudioBuffer& dry, AudioBuffer& wet, uint32_t frame) const {
      wet.left[frame] = this->gain * (this->wetLeft * wet.left[frame] + this->dryLeft * dry.left[frame]);
      wet.right[frame] = this->gain * (this->wetRight * wet.right[frame] + this->dryRight * dry.right[frame]);
    }
  };

  /**
   * Pan ослабляет дальний канал. У сухого сигнала баланс зеркальный (D-109).
   * Level применяется после сложения, чтобы сохранить порядок округления.
   */
  MixCoefficients mixCoefficients(float mix, float pan, float gain) {
    const float wet = mix / PERCENT;
    const float dry = 1.0f - wet;
    const float position = pan / PAN_RANGE;
    const float left = std::min(1.0f, 1.0f - position);
    const float right = std::min(1.0f, 1.0f + position);

    return { wet * left, wet * right, dry * right, dry * left, gain };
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
  if (level == LEVEL_UNITY) {
    return 1.0f;
  }

  return (float)std::pow((double)std::max(level, 0.0f) / (double)LEVEL_UNITY, LEVEL_EXPONENT);
}

void mixEffectOutput(const ProcessChunk& chunk, uint32_t firstParameter, const AudioBuffer& dry, AudioBuffer& wet) {
  const ParameterRamp& mix = chunk.parameters[firstParameter];
  const ParameterRamp& pan = chunk.parameters[firstParameter + 1];
  const ParameterRamp& level = chunk.parameters[firstParameter + 2];

  const float startGain = toLevelGain(level.start);
  if (mix.start == mix.end && pan.start == pan.end && level.start == level.end) {
    // Как и ParameterRamp::at, приводим постоянный Mix −0 к +0 для побитового совпадения.
    const auto coefficients = mixCoefficients(mix.start + 0.0f, pan.start, startGain);
    for (uint32_t frame = 0; frame < chunk.frames; frame++) {
      coefficients.apply(dry, wet, frame);
    }
    return;
  }

  // При модуляции Level интерполируем усиление, а не положение ручки.
  const ParameterRamp gain = { startGain, level.start == level.end ? startGain : toLevelGain(level.end) };
  for (uint32_t frame = 0; frame < chunk.frames; frame++) {
    const auto coefficients = mixCoefficients(chunk.at(mix, frame), chunk.at(pan, frame), chunk.at(gain, frame));
    coefficients.apply(dry, wet, frame);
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
