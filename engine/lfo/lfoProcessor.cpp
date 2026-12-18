#include "./lfoProcessor.h"

#include "../random/random.h"

#include <algorithm>
#include <cmath>
#include <memory>

namespace {
  constexpr float PHASE_IDLE = -1.0f;
  constexpr uint32_t READOUT_PHASE = 0;
  constexpr uint32_t READOUT_HISTORY = 1;

  // Индексы в порядке parameters из описания
  constexpr uint32_t PARAM_WAVE = 0;
  constexpr uint32_t PARAM_DELAY = 3;
  constexpr uint32_t PARAM_FADE = 4;
  constexpr uint32_t PARAM_POLARITY = 5;
  constexpr uint32_t PARAM_MODE = 6;
  constexpr uint32_t PARAM_PHASE = 7;
  constexpr uint32_t PARAM_TYPE = 8;
  constexpr uint32_t PARAM_SMOOTH = 9;

  const TimeScale RATE = { .syncKey = "sync", .minSeconds = 1.0f / 50.0f, .maxSeconds = 100.0f, .isFrequency = true };
  const TimeScale TIME = { .syncKey = "sync", .minSeconds = 0.001f, .maxSeconds = 30.0f, .isZeroAtMinimum = true, .hasZeroStep = true };

  // Соседние периоды делят одну точку. Даже при позднем входе в FREE не нужна история.
  float sampleRandom(uint64_t seed, const LfoPosition& position, float smooth) {
    const float target = Random::unitAt(seed, position.cycle + 1);

    if (position.phase >= smooth) {
      return target;
    }

    const float t = (float)(position.phase / smooth);

    return std::lerp(Random::unitAt(seed, position.cycle), target, t * t * (3 - 2 * t));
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
    {
      .key = "type",
      .name = "Type",
      .minValue = 0.0f,
      .maxValue = 1.0f,
      .defaultValue = 0.0f,
      .isStepped = true,
      .choices = { "Classic", "Random" },
    },
    {
      .key = "smooth",
      .name = "Smooth",
      .minValue = 0.0f,
      .maxValue = 100.0f,
      .defaultValue = 0.0f,
      .unit = "%",
      .isModulatable = true,
    },
    {
      .key = "gridX",
      .name = "Grid X",
      .minValue = 1,
      .maxValue = 64,
      .defaultValue = 8,
      .isStepped = true,
    },
    {
      .key = "gridY",
      .name = "Grid Y",
      .minValue = 1,
      .maxValue = 32,
      .defaultValue = 4,
      .isStepped = true,
    },
    {
      .key = "snap",
      .name = "Snap",
      .minValue = 0,
      .maxValue = 1,
      .defaultValue = 0,
      .isStepped = true,
      .choices = { "Off", "On" },
    },
  },
  .readouts = {
    { .key = LFO_PHASE_READOUT, .idleValue = PHASE_IDLE },
    { .key = LFO_HISTORY_READOUT, .kind = READOUT_KIND::HISTORY },
  },
  .isAllowedInPoly = true,
  .createProcessor = createLfoProcessor,
};

void LfoPosition::advance(double cycles) {
  const double next = this->phase + cycles;

  // При неверном темпе хоста исключаем переполнение приведения к целому.
  if (!(next >= 0 && next < 0x1p64)) {
    return;
  }

  this->cycle += (uint64_t)next;
  this->phase = next - std::floor(next);
}

void LfoClock::advance(float rate, bool synced, float tempo, float sampleRate) {
  const float frequency = 1.0f / toSeconds(RATE, rate, synced, tempo);

  this->step = (double)frequency / sampleRate;
  this->start = this->end;
  this->end.advance(this->step * MAX_CHUNK_FRAMES);
}

LfoPosition LfoClock::at(uint32_t offset) const {
  LfoPosition position = this->start;

  position.advance(this->step * offset);
  return position;
}

void LfoProcessor::seed(uint64_t value) {
  this->clock.seed = value;
  this->launches = 0;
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
  this->position = {};
  this->hasOutput = false;
  this->fade = 1;
}

void LfoProcessor::rewind() {
  this->clock.start = {};
  this->clock.end = {};
  this->clock.step = 0;
  this->launches = 0;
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

  auto* history = chunk.readouts ? chunk.readouts[READOUT_HISTORY].history.get() : nullptr;

  const bool polarityChanged = this->wasUnipolar != (chunk.parameters[PARAM_POLARITY].end > 0.5f);

  if (history && (!this->started || polarityChanged || chunk.parameters[PARAM_TYPE].end <= 0.5f)) {
    history->clear();
  }

  if (!this->started) {
    if (!free && !trigger && !chunk.voice->isVoice) {
      writeReadout(chunk.readouts, READOUT_PHASE, PHASE_IDLE);
      chunk.outputs[0] = 0;
      return;
    }

    this->started = true;
    this->followsClock = free && chunk.freeClock;
    this->sequence = free ? this->clock.seed : this->clock.seed + ++this->launches;

    if (this->followsClock) {
      const auto& clock = *chunk.freeClock;
      // При старте на границе MIDI приходит до расчёта следующего участка.
      const uint32_t offset = frames ? MAX_CHUNK_FRAMES - frames
        : chunk.voice->noteOffset ? chunk.voice->noteOffset : MAX_CHUNK_FRAMES;

      this->position = clock.at(offset);
      this->sequence = clock.seed;
    }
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
        writeReadout(chunk.readouts, READOUT_PHASE, PHASE_IDLE);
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

  this->render(chunk, active, isSynced);
  writeReadout(chunk.readouts, READOUT_PHASE, this->wasRandom ? PHASE_IDLE : (float)this->previousPosition);
}

void LfoProcessor::render(const ModulationChunk& chunk, double active, bool isSynced) {
  const bool random = chunk.parameters[PARAM_TYPE].end > 0.5f;
  const bool unipolar = chunk.parameters[PARAM_POLARITY].end > 0.5f;
  const bool oneShot = this->mode == LFO_MODE::ENV;
  const auto polarize = [unipolar](double level) {
    return (float)(unipolar ? level : 2 * level - 1);
  };

  // D-154, D-159. В ENV нет периода. В остальных режимах накапливаем
  // реальный ход с учётом модуляции Rate, а не пересчитываем прошлое при смене скорости.
  double windowAdvance = active / (5 * this->sampleRate);

  if (!random || !oneShot) {
    const float frequency = 1.0f / toSeconds(RATE, chunk.parameters[LFO_RATE].end, isSynced, chunk.tempo);
    const double step = (double)frequency / this->sampleRate;

    windowAdvance = step * active / 8;

    if (oneShot) {
      this->position.phase = std::min(1.0, this->position.phase + step * active);
    } else if (active > 0) {
      // После расхождения голос не выравнивается с общим ходом (D-156).
      this->followsClock = this->followsClock && chunk.freeClock && step == chunk.freeClock->step;

      if (this->followsClock) {
        this->position = chunk.freeClock->end;
      } else {
        this->position.advance(step * active);
      }
    }
  }

  bool edited = this->wasRandom != random || this->wasUnipolar != unipolar;
  float target;

  if (random) {
    const float smooth = chunk.parameters[PARAM_SMOOTH].end / 100.0f;

    target = polarize(oneShot ? Random::unitAt(this->sequence, 0) : sampleRandom(this->sequence, this->position, smooth));
  } else {
    double position = this->position.phase + chunk.parameters[PARAM_PHASE].end / 360.0;

    if (oneShot && position >= 1) {
      position = 1;
      this->position.phase = 1;
    } else if (!oneShot) {
      position -= std::floor(position);
    }

    const auto wave = (LFO_WAVE)chunk.parameters[PARAM_WAVE].end;
    const auto& shape = wave == LFO_WAVE::CUSTOM && chunk.lfoShape ? *chunk.lfoShape : getLfoTemplate(wave);

    // Сравниваем в одной фазе: сглаживаем правку, но сохраняем скачки самой волны.
    edited = edited || polarize(sampleLfoShape(shape, this->previousPosition)) != this->previousTarget;
    this->previousPosition = position;
    target = polarize(sampleLfoShape(shape, position));
  }

  if (this->hasOutput && edited) {
    this->fadeStart = this->output;
    this->fade = 0;
  }

  this->wasRandom = random;
  this->wasUnipolar = unipolar;
  this->previousTarget = target;
  this->fade = std::min(1.0f, this->fade + chunk.frames / (0.01f * this->sampleRate));
  this->output = std::lerp(this->fadeStart, this->previousTarget, this->fade);
  this->hasOutput = true;
  chunk.outputs[0] = this->mode == LFO_MODE::FREE ? this->output : (float)(this->output * this->fadeProgress);

  if (random && chunk.readouts) {
    // Адрес различает голоса. Кольцо хранит только номер, процессор через него не читается.
    auto& history = chunk.readouts[READOUT_HISTORY].history;
    history->push(reinterpret_cast<uintptr_t>(this), windowAdvance, chunk.outputs[0]);
  }
}
