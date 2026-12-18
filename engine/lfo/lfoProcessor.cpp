#include "./lfoProcessor.h"

#include <algorithm>
#include <cmath>
#include <memory>

namespace {
  // Индексы в порядке parameters из описания
  constexpr uint32_t PARAM_WAVE = 0;
  constexpr uint32_t PARAM_RATE = 1;
  constexpr uint32_t PARAM_SYNC = 2;

  constexpr uint32_t PARAM_POLARITY = 5;

  const TimeScale RATE = { .syncKey = "sync", .minSeconds = 1.0f / 50.0f, .maxSeconds = 100.0f, .isFrequency = true };
  const TimeScale TIME = { .syncKey = "sync", .minSeconds = 0.001f, .maxSeconds = 30.0f, .isZeroAtMinimum = true, .hasZeroStep = true };

  std::unique_ptr<ModuleProcessor> createLfoProcessor() {
    return std::make_unique<LfoProcessor>();
  }
}

const ModuleDescriptor LFO_DESCRIPTOR = {
  .type = "lfo",
  .name = "LFO",
  .modOutputs = { { "out", "Out", MOD_POLARITY::BIPOLAR } },
  .parameters = {
    {
      .key = "wave",
      .name = "Wave",
      .minValue = (float)LFO_WAVE::SINE,
      .maxValue = (float)LFO_WAVE::CUSTOM,
      .defaultValue = (float)LFO_WAVE::SAW_UP,
      .isStepped = true,
      .choices = { "Sine", "Triangle", "Saw Up", "Square", "Saw Down", "Flat", "Custom" },
    },
    {
      .key = "rate",
      .name = "Rate",
      .minValue = 0.0f,
      .maxValue = 1.0f,
      .defaultValue = fromSeconds(RATE, 0.5f),
      .isModulatable = true,
      .timeScale = RATE,
    },
    {
      .key = "sync",
      .name = "BPM",
      .minValue = 0.0f,
      .maxValue = 1.0f,
      .defaultValue = 0.0f,
      .isStepped = true,
      .choices = { "Off", "On" },
    },
    {
      .key = "delay",
      .name = "Delay",
      .minValue = 0.0f,
      .maxValue = 1.0f,
      .defaultValue = 0.0f,
      .isModulatable = true,
      .timeScale = TIME,
    },
    {
      .key = "fadeIn",
      .name = "Fade In",
      .minValue = 0.0f,
      .maxValue = 1.0f,
      .defaultValue = 0.0f,
      .isModulatable = true,
      .timeScale = TIME,
    },
    {
      .key = "polarity",
      .name = "Polarity",
      .minValue = 0.0f,
      .maxValue = 1.0f,
      .defaultValue = 0.0f,
      .isStepped = true,
      .choices = { "Bipolar", "Unipolar" },
    },
  },
  .isAllowedInPoly = true,
  .createProcessor = createLfoProcessor,
};

void LfoProcessor::prepare(float sampleRate) {
  this->sampleRate = sampleRate;
}

void LfoProcessor::reset() {
  this->phase = 0.0;
  this->hasOutput = false;
  this->fade = 1;
}

void LfoProcessor::process(const ProcessChunk&) {}

void LfoProcessor::modulate(const ModulationChunk& chunk) {
  const bool isSynced = chunk.parameters[PARAM_SYNC].end > 0.5f;
  const float frequency = 1.0f / toSeconds(RATE, chunk.parameters[PARAM_RATE].end, isSynced, chunk.tempo);

  const auto wave = (LFO_WAVE)chunk.parameters[PARAM_WAVE].end;
  const auto& shape = wave == LFO_WAVE::CUSTOM && chunk.lfoShape ? *chunk.lfoShape : getLfoTemplate(wave);
  const bool unipolar = chunk.parameters[PARAM_POLARITY].end > 0.5f;
  const auto sample = [&](double position) {
    const double level = sampleLfoShape(shape, position);

    return (float)(unipolar ? level : 2 * level - 1);
  };

  // Сравниваем в одной фазе: сглаживаем правку, но сохраняем скачки самой волны.
  if (this->hasOutput && sample(this->phase) != this->previousTarget) {
    this->fadeStart = this->output;
    this->fade = 0;
  }

  this->phase = std::fmod(this->phase + (double)frequency * chunk.frames / this->sampleRate, 1.0);
  this->previousTarget = sample(this->phase);
  this->fade = std::min(1.0f, this->fade + chunk.frames / (0.01f * this->sampleRate));
  this->output = std::lerp(this->fadeStart, this->previousTarget, this->fade);
  this->hasOutput = true;
  chunk.outputs[0] = this->output;
}
