#include "./envProcessor.h"

#include <algorithm>
#include <cmath>
#include <memory>

namespace {
  // Индексы в порядке parameters из описания
  constexpr uint32_t PARAM_ATTACK = 0;
  constexpr uint32_t PARAM_HOLD = 1;
  constexpr uint32_t PARAM_DECAY = 2;
  constexpr uint32_t PARAM_SUSTAIN = 3;
  constexpr uint32_t PARAM_RELEASE = 4;
  constexpr uint32_t PARAM_ATTACK_CURVE = 5;
  constexpr uint32_t PARAM_DECAY_CURVE = 6;
  constexpr uint32_t PARAM_RELEASE_CURVE = 7;
  constexpr uint32_t PARAM_SYNC = 8;

  // Индексы в порядке readouts из описания
  constexpr uint32_t READOUT_POSITION = 0;
  constexpr uint32_t READOUT_VALUE = 1;

  constexpr float MIN_TIME = 0.001f;
  constexpr float MAX_TIME = 10.0f;

  // Кривая 1 даёт показатель степени 1/4: стадия проходит 84% пути за первую половину времени
  constexpr float CURVE_BASE = 4.0f;

  // Шкалы времени стадий (D-138–D-143). До версии 2 время хранилось в секундах
  const TimeScale STAGE_TIME = { .syncKey = "sync", .minSeconds = MIN_TIME, .maxSeconds = MAX_TIME, .hasZeroStep = true };
  const TimeScale HOLD_TIME = { .syncKey = "sync", .minSeconds = MIN_TIME, .maxSeconds = MAX_TIME, .isZeroAtMinimum = true, .hasZeroStep = true };

  std::unique_ptr<ModuleProcessor> createEnvProcessor() {
    return std::make_unique<EnvProcessor>();
  }

  /**
   * Версия 2: время стадии хранится как положение ручки, а не в секундах (D-140). Расчёт тот же, что
   * раньше переводил секунды в 0..1 для звука, поэтому звук старых файлов не меняется
   */
  void migrateTimesToPositions(ParameterValues& values) {
    for (const char* key : { "attack", "decay", "release" }) {
      if (const auto value = values.find(key); value != values.end()) {
        value->second = fromSeconds(STAGE_TIME, value->second);
      }
    }
  }

  ParameterDescriptor makeTime(const char* key, const char* name, const TimeScale& scale, float seconds) {
    return {
      .key = key,
      .name = name,
      .minValue = 0.0f,
      .maxValue = 1.0f,
      .defaultValue = scale.isZeroAtMinimum && seconds <= 0.0f ? 0.0f : fromSeconds(scale, seconds),
      .isModulatable = true,
      .timeScale = scale,
    };
  }
}

float shapeEnvStage(float position, float curve) {
  return std::pow(std::clamp(position, 0.0f, 1.0f), std::pow(CURVE_BASE, -curve));
}

EnvShape readEnvShape(const ParameterValues& values, float tempo) {
  const bool isSynced = values.at("sync") > 0.5f;
  const auto seconds = [&](const char* key, const TimeScale& scale) {
    return toSeconds(scale, values.at(key), isSynced, tempo);
  };

  return {
    .attack = seconds("attack", STAGE_TIME),
    .hold = seconds("hold", HOLD_TIME),
    .decay = seconds("decay", STAGE_TIME),
    .sustain = values.at("sustain"),
    .release = seconds("release", STAGE_TIME),
    .attackCurve = values.at("attackCurve"),
    .decayCurve = values.at("decayCurve"),
    .releaseCurve = values.at("releaseCurve"),
    .isSynced = isSynced,
  };
}

const ModuleDescriptor ENV_DESCRIPTOR = {
  .type = "env",
  .name = "ENV",
  .typeVersion = 2,
  .migrations = { migrateTimesToPositions },
  .modOutputs = { { "out", "Out", MOD_POLARITY::UNIPOLAR } },
  .parameters = {
    makeTime("attack", "Attack", STAGE_TIME, 0.005f),
    makeTime("hold", "Hold", HOLD_TIME, 0.0f),
    makeTime("decay", "Decay", STAGE_TIME, 0.3f),
    {
      .key = "sustain",
      .name = "Sustain",
      .minValue = 0.0f,
      .maxValue = 1.0f,
      .defaultValue = 0.7f,
      .isModulatable = true,
    },
    makeTime("release", "Release", STAGE_TIME, 0.2f),
    {
      .key = "attackCurve",
      .name = "Attack curve",
      .minValue = -1.0f,
      .maxValue = 1.0f,
      .defaultValue = 0.0f,
      .shortName = "A curve",
    },
    {
      .key = "decayCurve",
      .name = "Decay curve",
      .minValue = -1.0f,
      .maxValue = 1.0f,
      .defaultValue = 0.0f,
      .shortName = "D curve",
    },
    {
      .key = "releaseCurve",
      .name = "Release curve",
      .minValue = -1.0f,
      .maxValue = 1.0f,
      .defaultValue = 0.0f,
      .shortName = "R curve",
    },
    {
      .key = "sync",
      .name = "Time sync",
      .minValue = 0.0f,
      .maxValue = 1.0f,
      .defaultValue = 0.0f,
      .isStepped = true,
      .choices = { "ms", "BPM" },
      .shortName = "Sync",
    },
  },
  .readouts = {
    { .key = ENV_POSITION_READOUT, .idleValue = ENV_POSITION_IDLE },
    { .key = ENV_VALUE_READOUT },
  },
  .isAllowedInPoly = true,
  .isVoiceModulator = true,
  .createProcessor = createEnvProcessor,
};

void EnvProcessor::prepare(float sampleRate) {
  this->sampleRate = sampleRate;
}

void EnvProcessor::reset() {
  this->stage = STAGE::ATTACK;
  this->level = 0.0f;
  this->output = 0.0f;
}

void EnvProcessor::process(const ProcessChunk&) {}

bool EnvProcessor::isFinished() const {
  return this->stage == STAGE::IDLE;
}

/**
 * Двигает уровень к цели со скоростью «distance за seconds» и тратит на это кадры.
 * Возвращает true, если цель достигнута: остаток кадров достанется следующей стадии
 */
bool EnvProcessor::moveTo(float target, float seconds, float distance, float& frames) {
  const double rate = static_cast<double>(distance) / (seconds * this->sampleRate);
  const double remaining = std::fabs(target - this->level);

  if (remaining > rate * frames) {
    this->level += std::copysign(rate * frames, target - this->level);
    frames = 0.0f;

    return false;
  }

  this->level = target;
  frames -= remaining / rate;

  return true;
}

/**
 * Держит вершину seconds и тратит на это кадры. Возвращает true, если время вышло: остаток достанется спаду.
 * Нулевое время не тратит кадров, поэтому без Hold огибающая идёт как раньше, вплоть до бита
 */
bool EnvProcessor::hold(float seconds, bool isSynced, float& frames) {
  const float duration = seconds * this->sampleRate;

  // В BPM сохраняем долю стадии, в ms — число уже сыгранных кадров.
  if (isSynced && this->syncedHoldDuration > 0.0f && duration != this->syncedHoldDuration) {
    this->holdFrames *= static_cast<double>(duration) / this->syncedHoldDuration;
  }

  this->syncedHoldDuration = isSynced ? duration : 0.0f;
  const double remaining = std::max(duration - this->holdFrames, 0.0);

  if (remaining > frames) {
    this->holdFrames += frames;
    frames = 0.0f;

    return false;
  }

  frames -= remaining;

  return true;
}

/**
 * Уровень на выходе. Сама огибающая идёт линейно, а кривая меняет только то, что видно снаружи:
 * поэтому время стадии не зависит от кривой, а кривая 0 в точности даёт прежний линейный уровень (D-049)
 */
float EnvProcessor::shapeLevel(const ModulationChunk& chunk, float sustain) const {
  switch (this->stage) {
    case STAGE::ATTACK: {
      const float curve = chunk.parameters[PARAM_ATTACK_CURVE].end;

      return curve != 0.0f ? shapeEnvStage(this->level, curve) : this->level;
    }

    case STAGE::DECAY: {
      const float curve = chunk.parameters[PARAM_DECAY_CURVE].end;
      const float range = 1.0f - sustain;

      return curve != 0.0f && range > 0.0f ? 1.0f - range * shapeEnvStage((1.0f - this->level) / range, curve) : this->level;
    }

    case STAGE::RELEASE: {
      const float curve = chunk.parameters[PARAM_RELEASE_CURVE].end;

      return curve != 0.0f && this->releaseLevel > 0.0f
        ? this->releaseLevel * (1.0f - shapeEnvStage(1.0f - this->level / this->releaseLevel, curve))
        : this->level;
    }

    default:
      return this->level;
  }
}

void EnvProcessor::modulate(const ModulationChunk& chunk) {
  const float sustain = chunk.parameters[PARAM_SUSTAIN].end;
  const bool isSynced = chunk.parameters[PARAM_SYNC].end > 0.5f;
  const auto seconds = [&chunk, isSynced](uint32_t parameter, const TimeScale& scale) {
    return toSeconds(scale, chunk.parameters[parameter].end, isSynced, chunk.tempo);
  };

  if (!chunk.voice->gate && this->stage != STAGE::IDLE && this->stage != STAGE::RELEASE) {
    // Спад начинается с того, что слышно, иначе на изогнутой стадии был бы скачок
    this->stage = STAGE::RELEASE;
    this->level = this->output;
    this->releaseLevel = this->output;
  }

  float frames = (float)chunk.frames;

  while (frames > 0.0f && this->stage != STAGE::IDLE) {
    switch (this->stage) {
      case STAGE::ATTACK:
        if (this->moveTo(1.0f, seconds(PARAM_ATTACK, STAGE_TIME), 1.0f, frames)) {
          this->stage = STAGE::HOLD;
          this->holdFrames = 0.0;
          this->syncedHoldDuration = 0.0f;
        }
        break;

      case STAGE::HOLD:
        if (this->hold(seconds(PARAM_HOLD, HOLD_TIME), isSynced, frames)) {
          this->stage = STAGE::DECAY;
        }
        break;

      case STAGE::DECAY:
        // Sustain мог подняться выше уровня из-за модуляции: тогда спадать некуда
        if (this->level <= sustain || this->moveTo(sustain, seconds(PARAM_DECAY, STAGE_TIME), 1.0f - sustain, frames)) {
          this->stage = STAGE::SUSTAIN;
        }
        break;

      case STAGE::SUSTAIN:
        this->level = sustain;
        frames = 0.0f;
        break;

      case STAGE::RELEASE:
        if (this->releaseLevel <= 0.0f || this->moveTo(0.0f, seconds(PARAM_RELEASE, STAGE_TIME), this->releaseLevel, frames)) {
          this->stage = STAGE::IDLE;
        }
        break;

      case STAGE::IDLE:
        break;
    }
  }

  this->output = this->shapeLevel(chunk, sustain);
  chunk.outputs[0] = this->output;

  if (!chunk.readouts) {
    return;
  }

  writeReadout(chunk.readouts, READOUT_POSITION, this->findPosition(seconds(PARAM_HOLD, HOLD_TIME), sustain));
  writeReadout(chunk.readouts, READOUT_VALUE, this->output);
}

/**
 * Где огибающая для указателя на экране: номер стадии и пройденная доля. Доля считается по линейному уровню,
 * а не по времени: время стадии может меняться модуляцией, а уровень всегда знает, сколько пути пройдено
 */
float EnvProcessor::findPosition(float holdSeconds, float sustain) const {
  const auto part = [](float value) {
    return std::clamp(value, 0.0f, 1.0f);
  };

  switch (this->stage) {
    case STAGE::ATTACK:
      return part(this->level);

    case STAGE::HOLD: {
      const float holdFrames = holdSeconds * this->sampleRate;

      return 1.0f + (holdFrames > 0.0f ? part(this->holdFrames / holdFrames) : 1.0f);
    }

    case STAGE::DECAY: {
      const float range = 1.0f - sustain;

      return 2.0f + (range > 0.0f ? part((1.0f - this->level) / range) : 1.0f);
    }

    case STAGE::SUSTAIN:
      return 3.0f;

    case STAGE::RELEASE:
      return 4.0f + (this->releaseLevel > 0.0f ? part(1.0f - this->level / this->releaseLevel) : 1.0f);

    case STAGE::IDLE:
      break;
  }

  return ENV_POSITION_IDLE;
}
