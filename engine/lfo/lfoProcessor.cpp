#include "./lfoProcessor.h"

#include <cmath>
#include <memory>
#include <numbers>

namespace {
  // Индексы в порядке parameters из описания
  constexpr uint32_t PARAM_WAVE = 0;
  constexpr uint32_t PARAM_RATE = 1;
  constexpr uint32_t PARAM_SYNC = 2;

  enum class LFO_WAVE {
    SINE,
    TRIANGLE,
    SAW,
    SQUARE,
  };

  const TimeScale RATE = { .syncKey = "sync", .minSeconds = 1.0f / 50.0f, .maxSeconds = 100.0f, .isFrequency = true };
  const TimeScale TIME = { .syncKey = "sync", .minSeconds = 0.001f, .maxSeconds = 30.0f, .isZeroAtMinimum = true, .hasZeroStep = true };

  float calculateWave(LFO_WAVE wave, double phase) {
    switch (wave) {
      case LFO_WAVE::SINE:
        return (float)std::sin(2.0 * std::numbers::pi * phase);

      case LFO_WAVE::TRIANGLE:
        // Как и синус, начинается с нуля и идёт вверх
        return (float)(phase < 0.25 ? 4.0 * phase : phase < 0.75 ? 2.0 - 4.0 * phase : 4.0 * phase - 4.0);

      case LFO_WAVE::SAW:
        return (float)(2.0 * phase - 1.0);

      case LFO_WAVE::SQUARE:
        return phase < 0.5 ? 1.0f : -1.0f;
    }

    return 0.0f;
  }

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
      .maxValue = (float)LFO_WAVE::SQUARE,
      .defaultValue = (float)LFO_WAVE::SAW,
      .isStepped = true,
      .isModulatable = true,
      .choices = { "Sine", "Triangle", "Saw Up", "Square" },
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
  },
  .isAllowedInPoly = true,
  .createProcessor = createLfoProcessor,
};

void LfoProcessor::prepare(float sampleRate) {
  this->sampleRate = sampleRate;
}

void LfoProcessor::reset() {
  this->phase = 0.0;
}

void LfoProcessor::process(const ProcessChunk&) {}

void LfoProcessor::modulate(const ModulationChunk& chunk) {
  const bool isSynced = chunk.parameters[PARAM_SYNC].end > 0.5f;
  const float frequency = 1.0f / toSeconds(RATE, chunk.parameters[PARAM_RATE].end, isSynced, chunk.tempo);

  this->phase = std::fmod(this->phase + (double)frequency * chunk.frames / this->sampleRate, 1.0);

  chunk.outputs[0] = calculateWave((LFO_WAVE)chunk.parameters[PARAM_WAVE].end, this->phase);
}
