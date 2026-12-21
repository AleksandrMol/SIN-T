#include "./filterProcessor.h"

#include <algorithm>
#include <cmath>
#include <memory>
#include <numbers>

#include "../effect/effect.h"

namespace {
  // Индексы в порядке parameters из описания
  constexpr uint32_t PARAM_CUTOFF = 0;
  constexpr uint32_t PARAM_RES = 1;
  constexpr uint32_t PARAM_TYPE = 2;
  constexpr uint32_t PARAM_SLOPE = 3;
  constexpr uint32_t PARAM_KEYTRACK = 4;
  constexpr uint32_t PARAM_MIX = 5;

  constexpr float PERCENT = 100.0f;
  constexpr float SEMITONES_PER_OCTAVE = 12.0f;
  constexpr double REFERENCE_HZ = 440.0; // Частота ноты REFERENCE_PITCH

  // Опора Key track (D-114): нота с этой частотой срез не сдвигает. Опора низкая, поэтому почти любая нота сдвигает срез вверх
  // и верх спектра достижим. Низ ручки (8 Гц) приходится на 2,3 октавы ниже ноты: фильтр можно закрыть и под суб-осциллятором
  constexpr double KEYTRACK_REFERENCE_HZ = 40.0;

  // Выше этой доли частоты дискретизации tan уходит в бесконечность
  constexpr double MAX_CUTOFF_RATIO = 0.49;
  constexpr double MIN_CUTOFF = 1.0;

  // Добротность при Res 100 %: сильный пик без самовозбуждения (D-111)
  constexpr double MAX_Q = 20.0;

  // Добротность звеньев BP и Notch при Res 0
  constexpr double BAND_DAMPING = std::numbers::sqrt2;

  std::unique_ptr<ModuleProcessor> createFilterProcessor() {
    return std::make_unique<FilterProcessor>();
  }

  /**
   * Затухание звена с резонансом: добротность растёт экспоненциально от плоской до MAX_Q,
   * поэтому ручка на слух равномерна. При Res 0 ровно base
   */
  float toResonantDamping(double base, float res) {
    const double amount = std::clamp((double)res / PERCENT, 0.0, 1.0);

    return (float)(base * std::pow(1.0 / (MAX_Q * base), amount));
  }

  /**
   * g = tan(π·срез/частота) для звена второго порядка. Срез ограничен снизу и сверху:
   * у самой частоты Найквиста тангенс бесконечен
   */
  float toSvfGain(double cutoff, double sampleRate) {
    const double limited = std::clamp(cutoff, MIN_CUTOFF, MAX_CUTOFF_RATIO * sampleRate);

    return (float)std::tan(std::numbers::pi * limited / sampleRate);
  }

  /**
   * Горб резонанса у фильтров первого порядка (D-113): во сколько раз подъём на срезе больше 1, минус 1.
   * Вместе со звеном первого порядка (−3 дБ на срезе) пик выходит таким же, как у 12 дБ/окт при том же Res:
   * √2·Q = (MAX_Q·√2)^Res. При Res 0 ровно 0, и звук прежний бит в бит
   */
  float toBellAmount(float res) {
    const double amount = std::clamp((double)res / PERCENT, 0.0, 1.0);

    return (float)(std::pow(MAX_Q * std::numbers::sqrt2, amount) - 1.0);
  }

  /**
   * На срезе ненормированная полоса усиливает синус в Q раз. После снижения Res в звене
   * ещё звучит прежняя полоса: умножение на новый k = 1/Q усилило бы и этот остаток.
   * Оцениваем Q с учётом затухания SVF. Квадрат радиуса полюсов равен 1 − 2·k·a2,
   * поэтому при слабом затухании за сэмпл уходит примерно k·a2 доли амплитуды.
   * Запас 15% выбран по пикам при разных фазах (A-031). Само звено получает k без задержки.
   */
  float bandNormalization(double& bandQ, const SvfCoefficients& coefficients) {
    constexpr double DECAY_FACTOR = 0.85;
    const double target = 1.0 / coefficients.k;

    if (bandQ == 0.0) {
      bandQ = target;
    }

    bandQ += (target - bandQ) * (DECAY_FACTOR * coefficients.k * coefficients.a2);

    // При росте Res не усиливаем полосу сверх обычной нормировки.
    return bandQ > target ? (float)(1.0 / bandQ) : coefficients.k;
  }

  float pickOutput(FILTER_TYPE type, float in, const SvfOutput& out, float k) {
    switch (type) {
      case FILTER_TYPE::LOW_PASS:
        return out.low;
      case FILTER_TYPE::HIGH_PASS:
        return in - k * out.band - out.low;
      case FILTER_TYPE::BAND_PASS:
        // Полоса нормирована: в центре усиление 1 при любой ширине
        return k * out.band;
      case FILTER_TYPE::NOTCH:
        return in - k * out.band;
    }

    return out.low;
  }
}

const ModuleDescriptor FILTER_DESCRIPTOR = {
  .type = "filter",
  .name = "Filter",
  .inputs = { { "in", "In" } },
  .outputs = { { "out", "Out" } },
  // Значения по умолчанию дают прежний звук: LP 6 дБ/окт без резонанса, Mix 100 % (D-041, D-109)
  .parameters = withEffectParameters({
    {
      .key = "cutoff",
      .name = "Cutoff",
      // Шире слышимого, по наблюдению пользователя за Serum 2 (D-115). Значения в файле в герцах, старые остаются в диапазоне
      .minValue = 8.0f,
      .maxValue = 22050.0f,
      .defaultValue = 1000.0f,
      .curve = PARAM_CURVE::LOG,
      .unit = "Hz",
      .isModulatable = true,
    },
    {
      .key = "res",
      .name = "Resonance",
      .minValue = 0.0f,
      .maxValue = PERCENT,
      .defaultValue = 0.0f,
      .unit = "%",
      .isModulatable = true,
      .shortName = "Res",
      .decimals = 0,
    },
    {
      .key = "filterType",
      .name = "Type",
      .minValue = 0.0f,
      .maxValue = 3.0f,
      .defaultValue = 0.0f,
      .isStepped = true,
      .choices = { "Low pass", "High pass", "Band pass", "Notch" },
    },
    {
      .key = "slope",
      .name = "Slope",
      .minValue = 0.0f,
      .maxValue = (float)(MAX_FILTER_ORDER - 1),
      .defaultValue = 0.0f,
      .isStepped = true,
      .choices = { "6 dB/oct", "12 dB/oct", "18 dB/oct", "24 dB/oct", "30 dB/oct", "36 dB/oct", "42 dB/oct", "48 dB/oct" },
    },
    {
      .key = "keytrack",
      .name = "Key track",
      .minValue = 0.0f,
      .maxValue = 1.0f,
      .defaultValue = 0.0f,
      .isStepped = true,
      .choices = { "Off", "On" },
    },
  }, PERCENT),
  .isAllowedInPoly = true,
  .createProcessor = createFilterProcessor,
};

FilterShape readFilterShape(const ParameterValues& values) {
  FilterShape shape;
  const auto read = [&values](const char* key, float fallback) {
    const auto found = values.find(key);
    return found != values.end() ? found->second : fallback;
  };

  shape.type = (FILTER_TYPE)std::clamp((int)std::lround(read("filterType", 0.0f)), 0, 3);
  shape.order = (uint32_t)std::clamp((int)std::lround(read("slope", 0.0f)), 0, (int)MAX_FILTER_ORDER - 1) + 1;
  shape.cutoff = read("cutoff", shape.cutoff);
  shape.res = read("res", shape.res);
  shape.mix = read("mix", shape.mix);
  shape.level = read("level", shape.level);

  return shape;
}

bool hasFilterSlope(FILTER_TYPE) {
  return true;
}

double getFilterResponseDb(const FilterShape& shape, double frequency, double sampleRate) {
  using Complex = std::complex<double>;

  const bool isBand = shape.type == FILTER_TYPE::BAND_PASS || shape.type == FILTER_TYPE::NOTCH;
  const bool isLegacy = shape.type == FILTER_TYPE::LOW_PASS && shape.order == 1;
  const bool hasOnePole = !isBand && !isLegacy && shape.order % 2 == 1;
  const bool hasBell = !isBand && shape.order == 1;
  const uint32_t stageCount = isBand ? shape.order : shape.order / 2;

  // Звенья SVF и звено первого порядка — билинейное преобразование аналоговых: s = jΩ, Ω = tan(πf/fs)/g
  const double g = toSvfGain(shape.cutoff, sampleRate);
  const Complex s(0.0, std::tan(std::numbers::pi * std::min(frequency, MAX_CUTOFF_RATIO * sampleRate) / sampleRate) / g);
  const auto lowPass = [&s](double k) { return 1.0 / (s * s + k * s + 1.0); };

  const double resonantBase = isBand || stageCount == 0 ? BAND_DAMPING : getButterworthDamping(shape.order, stageCount - 1);
  const double resonantDamping = toResonantDamping(resonantBase, shape.res);
  Complex response = 1.0;

  if (isLegacy) {
    // Прежний однополюсный фильтр: y[n] = y[n-1] + α(x[n] − y[n-1])
    const double alpha = 1.0 - std::exp(-2.0 * std::numbers::pi * (double)shape.cutoff / sampleRate);
    const Complex zInverse = std::polar(1.0, -2.0 * std::numbers::pi * frequency / sampleRate);
    response *= alpha / (1.0 - (1.0 - alpha) * zInverse);
  }

  if (hasOnePole) {
    const Complex low = 1.0 / (s + 1.0);
    response *= shape.type == FILTER_TYPE::HIGH_PASS ? 1.0 - low : low;
  }

  if (hasBell) {
    response *= 1.0 + (double)toBellAmount(shape.res) * resonantDamping * s * lowPass(resonantDamping);
  }

  for (uint32_t stage = 0; stage < stageCount; stage++) {
    const double k = isBand || stage + 1 == stageCount ? resonantDamping : (double)getButterworthDamping(shape.order, stage);
    const Complex low = lowPass(k);

    switch (shape.type) {
      case FILTER_TYPE::LOW_PASS:
        response *= low;
        break;
      case FILTER_TYPE::HIGH_PASS:
        response *= s * s * low;
        break;
      case FILTER_TYPE::BAND_PASS:
        response *= k * s * low;
        break;
      case FILTER_TYPE::NOTCH:
        response *= (s * s + 1.0) * low;
        break;
    }
  }

  const double wet = std::clamp((double)shape.mix / PERCENT, 0.0, 1.0);
  const double magnitude = std::abs((double)toLevelGain(shape.level) * (wet * response + (1.0 - wet)));

  return 20.0 * std::log10(std::max(magnitude, 1e-12));
}

float getButterworthDamping(uint32_t order, uint32_t stage) {
  // Пары полюсов фильтра Баттерворта: Q = 1/(2·cos θ), то есть k = 2·cos θ
  const double angle = order % 2 == 0
    ? (double)(2 * stage + 1) * std::numbers::pi / (double)(2 * order)
    : (double)(stage + 1) * std::numbers::pi / (double)order;

  return (float)(2.0 * std::cos(angle));
}

void FilterProcessor::prepare(float sampleRate) {
  this->sampleRate = sampleRate;

  this->fadeFrames = std::max(1u, (uint32_t)std::lround(sampleRate * 0.01f));
  this->reset();

  for (Path& path : this->paths) {
    for (Channel& channel : path.channels) {
      channel.legacy.setSampleRate(sampleRate);
    }
  }
}

void FilterProcessor::Path::reset() {
  this->order = 0;
  this->bandQ = 0.0;

  for (Channel& channel : this->channels) {
    channel.legacy.reset();
    channel.onePole.reset();

    for (Svf& stage : channel.stages) {
      stage.reset();
    }
  }
}

void FilterProcessor::reset() {
  this->fadeLeft = 0;
  this->paths[this->current].reset();
}

void FilterProcessor::process(const ProcessChunk& chunk) {
  const auto type = (FILTER_TYPE)std::clamp((int)chunk.parameters[PARAM_TYPE].end, 0, 3);
  const uint32_t order = std::clamp((uint32_t)chunk.parameters[PARAM_SLOPE].end, 0u, MAX_FILTER_ORDER - 1) + 1;
  AudioBuffer& output = *chunk.outputs[0];
  uint32_t start = 0;

  while (start < chunk.frames) {
    Path& active = this->paths[this->current];
    if (active.order == 0) {
      active.type = type;
      active.order = order;
    }

    // Доводим начатый переход до конца, затем берём последнюю настройку.
    // Даже при частой автоматизации нужны только две независимые истории.
    Path& next = this->paths[1 - this->current];
    if (!this->fadeLeft && (active.type != type || active.order != order)) {
      next.reset();
      next.type = type;
      next.order = order;
      this->fadeLeft = this->fadeFrames;
    }

    if (!this->fadeLeft) {
      this->processWet(active, chunk, output, start, chunk.frames);
      break;
    }

    AudioBuffer incoming;
    const uint32_t end = std::min(chunk.frames, start + this->fadeLeft);
    this->processWet(active, chunk, output, start, end);
    this->processWet(next, chunk, incoming, start, end);

    for (uint32_t frame = start; frame < end; frame++) {
      const float weight = (float)(this->fadeFrames - this->fadeLeft) / (float)this->fadeFrames;
      output.left[frame] += weight * (incoming.left[frame] - output.left[frame]);
      output.right[frame] += weight * (incoming.right[frame] - output.right[frame]);
      this->fadeLeft--;
    }

    if (!this->fadeLeft) {
      this->current = 1 - this->current;
    }

    start = end;
  }

  mixEffectOutput(chunk, PARAM_MIX, *chunk.inputs[0], output);
}

void FilterProcessor::processWet(Path& path, const ProcessChunk& chunk, AudioBuffer& output, uint32_t start, uint32_t end) {
  const FILTER_TYPE type = path.type;
  const uint32_t order = path.order;
  const ParameterRamp& cutoff = chunk.parameters[PARAM_CUTOFF];
  const ParameterRamp& res = chunk.parameters[PARAM_RES];
  const bool isKeytracked = chunk.parameters[PARAM_KEYTRACK].end >= 0.5f;
  const AudioBuffer& input = *chunk.inputs[0];

  // LP и HP — фильтр Баттерворта порядка order, BP и Notch — order одинаковых звеньев (D-111)
  const bool isBand = type == FILTER_TYPE::BAND_PASS || type == FILTER_TYPE::NOTCH;
  const bool isLegacy = type == FILTER_TYPE::LOW_PASS && order == 1;
  const bool hasOnePole = !isBand && !isLegacy && order % 2 == 1;
  const uint32_t stageCount = isBand ? order : order / 2;

  // Звено первого порядка резонировать не может: резонанс у 6 дБ/окт — подъём на срезе отдельным звеном (D-113)
  const bool hasBell = !isBand && order == 1;

  // Срез идёт за нотой октава в октаву: ручка × частота ноты / 40 Гц (D-114). Вне голоса ноты нет, срез прежний
  const bool isTracking = isKeytracked && chunk.voice->isVoice;
  const float tracking = isTracking
    ? (float)(REFERENCE_HZ * std::exp2((double)(chunk.voice->pitch - REFERENCE_PITCH) / SEMITONES_PER_OCTAVE) / KEYTRACK_REFERENCE_HZ)
    : 1.0f;
  const ParameterRamp frequency = isTracking
    ? ParameterRamp{ cutoff.start * tracking, cutoff.end * tracking }
    : cutoff;

  // Тангенс и экспонента считаются только на концах куска, между ними значения интерполируются
  const ParameterRamp alpha = isLegacy
    ? ParameterRamp{ path.channels[0].legacy.getAlpha(frequency.start), path.channels[0].legacy.getAlpha(frequency.end) }
    : ParameterRamp{ 0.0f, 0.0f };
  const ParameterRamp gain = stageCount > 0 || hasOnePole || hasBell
    ? ParameterRamp{ toSvfGain(frequency.start, this->sampleRate), toSvfGain(frequency.end, this->sampleRate) }
    : ParameterRamp{ 0.0f, 0.0f };

  // Резонанс у звена с наибольшей добротностью, у BP и Notch — у всех звеньев
  const double resonantBase = isBand || stageCount == 0
    ? BAND_DAMPING
    : getButterworthDamping(order, stageCount - 1);
  const ParameterRamp resonantDamping = { toResonantDamping(resonantBase, res.start), toResonantDamping(resonantBase, res.end) };

  // Вес подъёма растёт с Res, а затухание k падает. Интерполируем их произведение,
  // иначе при быстром переходе оно может превысить оба крайних значения.
  const ParameterRamp bellBandGain = hasBell
    ? ParameterRamp{
        toBellAmount(res.start) * resonantDamping.start,
        toBellAmount(res.end) * resonantDamping.end,
      }
    : ParameterRamp{ 0.0f, 0.0f };

  std::array<float, MAX_FILTER_ORDER> fixedDamping{};
  for (uint32_t stage = 0; stage < stageCount; stage++) {
    fixedDamping[stage] = isBand ? 0.0f : getButterworthDamping(order, stage);
  }

  std::array<SvfCoefficients, MAX_FILTER_ORDER> coefficients{};

  for (uint32_t frame = start; frame < end; frame++) {
    const float g = chunk.at(gain, frame);
    const float kRes = chunk.at(resonantDamping, frame);

    for (uint32_t stage = 0; stage < stageCount; stage++) {
      const bool isResonant = isBand || stage + 1 == stageCount;
      const float k = isResonant ? kRes : fixedDamping[stage];

      // У BP и Notch все звенья одинаковы, коэффициенты считаются один раз
      coefficients[stage] = isBand && stage > 0 ? coefficients[0] : Svf::getCoefficients(g, k);
    }

    const float bandGain = isBand ? bandNormalization(path.bandQ, coefficients[0]) : 0.0f;
    const float legacyAlpha = isLegacy ? chunk.at(alpha, frame) : 0.0f;
    const float onePoleCoefficient = hasOnePole ? OnePole::getCoefficient(g) : 0.0f;
    const SvfCoefficients bell = hasBell ? Svf::getCoefficients(g, kRes) : SvfCoefficients{};
    const float bellGain = hasBell ? chunk.at(bellBandGain, frame) : 0.0f;

    for (uint32_t index = 0; index < 2; index++) {
      Channel& channel = path.channels[index];
      float value = index == 0 ? input.left[frame] : input.right[frame];

      if (isLegacy) {
        value = channel.legacy.calculateOut(value, legacyAlpha);
      }

      if (hasOnePole) {
        const float low = channel.onePole.process(value, onePoleCoefficient);
        value = type == FILTER_TYPE::HIGH_PASS ? value - low : low;
      }

      // Нормировка полосы на k уже учтена в bellGain
      if (hasBell) {
        const SvfOutput out = channel.stages[0].process(value, bell);
        value += bellGain * out.band;
      }

      for (uint32_t stage = 0; stage < stageCount; stage++) {
        const SvfOutput out = channel.stages[stage].process(value, coefficients[stage]);
        value = pickOutput(type, value, out, isBand ? bandGain : coefficients[stage].k);
      }

      (index == 0 ? output.left[frame] : output.right[frame]) = value;
    }
  }
}
