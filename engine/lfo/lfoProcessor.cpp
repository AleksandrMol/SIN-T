#include "./lfoProcessor.h"

#include <algorithm>
#include <cmath>
#include <memory>

namespace {
  // Индексы в порядке parameters из описания
  constexpr uint32_t PARAM_WAVE = 0;
  constexpr uint32_t PARAM_DELAY = 3;
  constexpr uint32_t PARAM_FADE = 4;
  constexpr uint32_t PARAM_POLARITY = 5;
  constexpr uint32_t PARAM_MODE = 6;
  constexpr uint32_t PARAM_PHASE = 7;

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
    {
      .key = "mode",
      .name = "Mode",
      .minValue = (float)LFO_MODE::FREE,
      .maxValue = (float)LFO_MODE::ENV,
      .defaultValue = (float)LFO_MODE::FREE,
      .isStepped = true,
      .choices = { "FREE", "RETRIG", "ENV" },
    },
    {
      .key = "phase",
      .name = "Phase",
      .minValue = 0.0f,
      .maxValue = 360.0f,
      .defaultValue = 0.0f,
      .unit = "°",
      .isModulatable = true,
    },
  },
  .isAllowedInPoly = true,
  .createProcessor = createLfoProcessor,
};

void LfoClock::advance(float rate, bool synced, float tempo, float sampleRate) {
  const float frequency = 1.0f / toSeconds(RATE, rate, synced, tempo);

  this->step = (double)frequency / sampleRate;
  this->phase = std::fmod(this->phase + this->step * MAX_CHUNK_FRAMES, 1.0);
}

double LfoClock::at(uint32_t offset) const {
  // К моменту MIDI-события расчёт уже дошёл до правой границы сетки.
  const double position = this->phase - this->step * (MAX_CHUNK_FRAMES - offset);

  return position - std::floor(position);
}

void LfoProcessor::prepare(float sampleRate) {
  this->sampleRate = sampleRate;
}

void LfoProcessor::reset() {
  this->started = false;
  this->pending = false;
  this->catchUp = 0;
  this->delayProgress = 0;
  this->fadeProgress = 0;
  this->phase = 0.0;
  this->hasOutput = false;
  this->fade = 1;
}

void LfoProcessor::rewind() {
  this->clock = {};
}

void LfoProcessor::trigger(uint32_t offset) {
  this->pending = true;
  this->catchUp = offset == 0 ? 0 : MAX_CHUNK_FRAMES - offset;
}

void LfoProcessor::process(const ProcessChunk&) {}

void LfoProcessor::modulate(const ModulationChunk& chunk) {
  const auto mode = (LFO_MODE)chunk.parameters[PARAM_MODE].end;
  const bool free = mode == LFO_MODE::FREE;
  const bool trigger = this->pending && !free;
  const uint32_t frames = chunk.frames + (trigger ? this->catchUp : 0);

  this->pending = false;

  if (trigger || this->mode != mode) {
    this->reset();
    this->mode = mode;
  }

  if (!this->started) {
    if (!free && !trigger && !chunk.voice->isVoice) {
      chunk.outputs[0] = 0;
      return;
    }

    this->started = true;
    this->phase = free ? chunk.freePhase : 0;
  }

  const bool isSynced = chunk.parameters[LFO_SYNC].end > 0.5f;
  double active = frames;

  if (!free) {
    // Доли пройденного времени сохраняются при смене темпа. Остаток участка после Delay
    // сразу идёт в фазу и Fade In, даже если задержка закончилась между границами сетки.
    if (this->delayProgress < 1) {
      const double delay = (double)toSeconds(TIME, chunk.parameters[PARAM_DELAY].end, isSynced, chunk.tempo) * this->sampleRate;
      const double remaining = (1 - this->delayProgress) * delay;

      if (remaining > active) {
        this->delayProgress += active / delay;
        chunk.outputs[0] = 0;
        return;
      }

      active -= remaining;
      this->delayProgress = 1;
    }

    if (this->fadeProgress < 1) {
      const double fade = (double)toSeconds(TIME, chunk.parameters[PARAM_FADE].end, isSynced, chunk.tempo) * this->sampleRate;

      this->fadeProgress = fade > 0 ? std::min(1.0, this->fadeProgress + active / fade) : 1;
    }
  }

  const float frequency = 1.0f / toSeconds(RATE, chunk.parameters[LFO_RATE].end, isSynced, chunk.tempo);
  const double offset = chunk.parameters[PARAM_PHASE].end / 360.0;
  this->phase += (double)frequency / this->sampleRate * active;
  double position = 0;

  if (mode == LFO_MODE::ENV) {
    position = std::min(1.0, this->phase + offset);

    if (position == 1) {
      this->phase = 1; // Удержание не снимается последующей модуляцией Phase
    }
  } else {
    this->phase -= std::floor(this->phase);
    position = this->phase + offset;
    position -= std::floor(position);
  }

  const auto wave = (LFO_WAVE)chunk.parameters[PARAM_WAVE].end;
  const auto& shape = wave == LFO_WAVE::CUSTOM && chunk.lfoShape ? *chunk.lfoShape : getLfoTemplate(wave);
  const bool unipolar = chunk.parameters[PARAM_POLARITY].end > 0.5f;
  const auto sample = [&](double position) {
    const double level = sampleLfoShape(shape, position);

    return (float)(unipolar ? level : 2 * level - 1);
  };

  // Сравниваем в одной фазе: сглаживаем правку, но сохраняем скачки самой волны.
  if (this->hasOutput && sample(this->previousPosition) != this->previousTarget) {
    this->fadeStart = this->output;
    this->fade = 0;
  }

  this->previousPosition = position;
  this->previousTarget = sample(position);
  this->fade = std::min(1.0f, this->fade + chunk.frames / (0.01f * this->sampleRate));
  this->output = std::lerp(this->fadeStart, this->previousTarget, this->fade);
  this->hasOutput = true;
  chunk.outputs[0] = free ? this->output : (float)(this->output * this->fadeProgress);
}
