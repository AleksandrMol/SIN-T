#include "./timeScale.h"

#include <algorithm>
#include <array>
#include <charconv>
#include <cctype>
#include <cmath>
#include <cstdint>

namespace {
  constexpr float SECONDS_PER_MINUTE = 60.0f;
  constexpr float DEFAULT_TEMPO = 120.0f;

  // Ровные доли от 1/128 (1/32 четверти) до 32 тактов: 2^power / 32 четверти, такт — 4 четверти (D-142)
  constexpr size_t POWER_COUNT = 13;
  constexpr size_t BAR_POWER = 7;

  enum class STEP_KIND : uint8_t {
    TRIPLET, // Две трети ровной доли
    STRAIGHT,
    DOTTED, // Полторы ровной доли
  };

  struct NoteStep {
    uint8_t power;
    STEP_KIND kind;
  };

  constexpr size_t NOTE_STEP_COUNT = POWER_COUNT * 3;

  /**
   * Доли по возрастанию длительности: триоль следующей ровной доли короче точки предыдущей
   * (4/3 против 3/2), поэтому порядок T0, S0, затем T(n), D(n - 1), S(n), и в конце D12
   */
  constexpr std::array<NoteStep, NOTE_STEP_COUNT> NOTE_STEPS = [] {
    std::array<NoteStep, NOTE_STEP_COUNT> steps{};
    size_t index = 0;

    steps[index++] = { 0, STEP_KIND::TRIPLET };
    steps[index++] = { 0, STEP_KIND::STRAIGHT };

    for (uint8_t power = 1; power < POWER_COUNT; power++) {
      steps[index++] = { power, STEP_KIND::TRIPLET };
      steps[index++] = { (uint8_t)(power - 1), STEP_KIND::DOTTED };
      steps[index++] = { power, STEP_KIND::STRAIGHT };
    }

    steps[index++] = { POWER_COUNT - 1, STEP_KIND::DOTTED };

    return steps;
  }();

  constexpr float getQuarters(NoteStep step) {
    const float straight = (float)(1u << step.power) / 32.0f;

    switch (step.kind) {
      case STEP_KIND::TRIPLET:
        return straight * 2.0f / 3.0f;

      case STEP_KIND::DOTTED:
        return straight * 1.5f;

      case STEP_KIND::STRAIGHT:
        return straight;
    }

    return straight;
  }

  // Длительность доли в четвертях: в аудиопотоке берётся из таблицы, без расчёта
  constexpr std::array<float, NOTE_STEP_COUNT> STEP_QUARTERS = [] {
    std::array<float, NOTE_STEP_COUNT> quarters{};

    for (size_t index = 0; index < NOTE_STEP_COUNT; index++) {
      quarters[index] = getQuarters(NOTE_STEPS[index]);
    }

    return quarters;
  }();

  constexpr std::string_view ZERO_STEP_LABEL = "0";

  std::string formatNoteStep(NoteStep step) {
    std::string label;

    if (step.power < BAR_POWER) {
      label = "1/" + std::to_string(128u >> step.power);
    } else {
      const uint32_t bars = 1u << (step.power - BAR_POWER);

      label = std::to_string(bars) + (bars == 1 ? " bar" : " bars");
    }

    const bool isBar = step.power >= BAR_POWER;

    switch (step.kind) {
      case STEP_KIND::TRIPLET:
        return label + (isBar ? " T" : "T");

      case STEP_KIND::DOTTED:
        return label + (isBar ? " D" : "D");

      case STEP_KIND::STRAIGHT:
        return label;
    }

    return label;
  }

  /**
   * Время ступени «0»: у Hold ровно 0, у остальных кратчайшее время режима ms (D-142, D-143)
   */
  float getZeroStepSeconds(const TimeScale& scale) {
    return scale.isZeroAtMinimum ? 0.0f : scale.minSeconds;
  }

  size_t noteIndex(const TimeScale& scale, size_t step) {
    const size_t index = std::min(step, NOTE_STEP_COUNT - 1);

    return scale.isFrequency ? NOTE_STEP_COUNT - 1 - index : index;
  }

  float getStepSeconds(const TimeScale& scale, size_t step, float tempo) {
    if (scale.hasZeroStep) {
      if (step == 0) {
        return getZeroStepSeconds(scale);
      }

      step--;
    }

    return STEP_QUARTERS[noteIndex(scale, step)] * SECONDS_PER_MINUTE / (tempo > 0.0f ? tempo : DEFAULT_TEMPO);
  }

  std::string formatStep(const TimeScale& scale, size_t step) {
    if (scale.hasZeroStep) {
      if (step == 0) {
        return std::string(ZERO_STEP_LABEL);
      }

      step--;
    }

    return formatNoteStep(NOTE_STEPS[noteIndex(scale, step)]);
  }

  bool isSameText(std::string_view first, std::string_view second) {
    return std::ranges::equal(first, second, [](unsigned char left, unsigned char right) {
      return std::tolower(left) == std::tolower(right);
    });
  }

  std::string_view trim(std::string_view text) {
    text.remove_prefix(std::min(text.find_first_not_of(" \t"), text.size()));

    const size_t end = text.find_last_not_of(" \t");

    return end == std::string_view::npos ? std::string_view() : text.substr(0, end + 1);
  }
}

size_t countTimeSteps(const TimeScale& scale) {
  const size_t count = scale.oneBar ? BAR_POWER * 3 + 2 : NOTE_STEP_COUNT;
  return count + (scale.hasZeroStep ? 1 : 0);
}

size_t findTimeStep(const TimeScale& scale, float position) {
  const double limited = std::clamp((double)position, 0.0, 1.0);

  return (size_t)std::lround(limited * (double)(countTimeSteps(scale) - 1));
}

float getTimeStepPosition(const TimeScale& scale, size_t step) {
  return (float)std::min(step, countTimeSteps(scale) - 1) / (float)(countTimeSteps(scale) - 1);
}

float toSeconds(const TimeScale& scale, float position, bool isSynced, float tempo) {
  const float limited = std::clamp(position, 0.0f, 1.0f);

  if (isSynced) {
    return getStepSeconds(scale, findTimeStep(scale, limited), tempo);
  }

  if (scale.isFrequency) {
    return scale.maxSeconds / std::pow(scale.maxSeconds / scale.minSeconds, limited);
  }

  if (scale.isZeroAtMinimum && limited <= 0.0f) {
    return 0.0f;
  }

  // Тот же расчёт, что у логарифмического параметра в toReal: старые пресеты после миграции звучат так же до бита
  const float seconds = scale.minSeconds * std::pow(scale.maxSeconds / scale.minSeconds, limited);

  return std::clamp(seconds, scale.minSeconds, scale.maxSeconds);
}

float fromSeconds(const TimeScale& scale, float seconds) {
  const float limited = std::clamp(seconds, scale.minSeconds, scale.maxSeconds);

  if (scale.isFrequency) {
    return std::log(scale.maxSeconds / limited) / std::log(scale.maxSeconds / scale.minSeconds);
  }

  // Обратно к toSeconds, тот же расчёт, что в toNormalized
  return std::log(limited / scale.minSeconds) / std::log(scale.maxSeconds / scale.minSeconds);
}

float findTimePosition(const TimeScale& scale, float seconds, bool isSynced, float tempo) {
  // У Hold положение 0 — ровно 0 секунд, туда же fromSeconds приводит всё короче кратчайшего времени
  if (!isSynced) {
    return fromSeconds(scale, seconds);
  }

  if (seconds <= 0.0f) {
    return 0.0f;
  }

  // Ближайшая по отношению длительностей: 300 мс ближе к 250, чем к 375. Ступень «0» сравнивается как кратчайшее время
  size_t nearest = 0;
  double nearestDistance = INFINITY;

  for (size_t step = 0; step < countTimeSteps(scale); step++) {
    const double duration = getStepSeconds(scale, step, tempo);
    // В BPM период может быть короче 1/50 с. Ограничение в Гц действует только вне BPM.
    const double stepSeconds = scale.isFrequency ? duration : std::max(duration, (double)scale.minSeconds);
    const double distance = std::fabs(std::log((double)seconds / stepSeconds));

    if (distance < nearestDistance) {
      nearest = step;
      nearestDistance = distance;
    }
  }

  return getTimeStepPosition(scale, nearest);
}

float convertTimeMode(const TimeScale& scale, float position, bool isSynced, float tempo) {
  if (!isSynced) {
    return fromSeconds(scale, toSeconds(scale, position, true, tempo));
  }

  // Ровно 0 у Hold остаётся ступенью «0»
  const float seconds = toSeconds(scale, position, false, tempo);

  return seconds <= 0.0f ? 0.0f : findTimePosition(scale, seconds, true, tempo);
}

std::string formatTime(const TimeScale& scale, float position, bool isSynced, bool isShort) {
  if (isSynced) {
    return formatStep(scale, findTimeStep(scale, position));
  }

  const float seconds = toSeconds(scale, position, false, DEFAULT_TEMPO);

  if (scale.isFrequency) {
    char text[32];
    const auto written = std::to_chars(text, text + sizeof(text), 1.0f / seconds, std::chars_format::fixed, 2);

    return std::string(text, written.ptr) + (isShort ? "Hz" : " Hz");
  }

  // Граница по округлённому числу: 999,7 мс показываются как «1.00 s», а не «1000 ms»
  const bool isMilliseconds = seconds < 0.9995f;
  const float number = isMilliseconds ? seconds * 1000.0f : seconds;
  const int decimals = isMilliseconds ? (number < 9.95f ? 1 : 0) : (number < 9.995f ? 2 : 1);

  char text[64];
  const auto written = std::to_chars(text, text + sizeof(text), number, std::chars_format::fixed, decimals);
  const std::string unit = isMilliseconds ? "ms" : "s";

  return std::string(text, written.ptr) + (isShort ? "" : " ") + unit;
}

std::optional<float> parseTime(const TimeScale& scale, std::string_view text, bool isSynced) {
  text = trim(text);

  if (isSynced) {
    for (size_t step = 0; step < countTimeSteps(scale); step++) {
      if (isSameText(formatStep(scale, step), text)) {
        return getTimeStepPosition(scale, step);
      }
    }

    return std::nullopt;
  }

  if (text.starts_with('+')) {
    text.remove_prefix(1);
  }

  float number = 0.0f;
  const auto parsed = std::from_chars(text.data(), text.data() + text.size(), number);
  const std::string_view unit = trim(text.substr((size_t)(parsed.ptr - text.data())));

  if (parsed.ec != std::errc() || !std::isfinite(number)) {
    return std::nullopt;
  }

  if (scale.isFrequency) {
    if (!unit.empty() && !isSameText(unit, "Hz")) {
      return std::nullopt;
    }

    return number > 0.0f ? fromSeconds(scale, 1.0f / number) : 0.0f;
  }

  float seconds = number;

  if (isSameText(unit, "ms")) {
    seconds = number / 1000.0f;
  } else if (!unit.empty() && !isSameText(unit, "s")) {
    return std::nullopt;
  }

  return findTimePosition(scale, seconds, false, DEFAULT_TEMPO);
}
