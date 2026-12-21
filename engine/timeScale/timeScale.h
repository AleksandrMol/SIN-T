#pragma once

#include <cstddef>
#include <optional>
#include <string>
#include <string_view>

/**
 * Время с двумя режимами (D-138–D-143). Значение параметра — положение ручки 0..1, его смысл задаёт
 * переключатель того же модуля: в режиме ms это секунды по логарифмической шкале, в режиме BPM — ступень
 * из списка долей такта. Хост видит один параметр 0..1 в обоих режимах, меняется только текст (D-140)
 */
struct TimeScale {
  std::string syncKey; // Ключ переключателя BPM/ms того же модуля: значение больше 0,5 — режим BPM
  float minSeconds;
  float maxSeconds;
  bool isZeroAtMinimum = false; // Крайнее левое положение — ровно 0 секунд, а ступень «0» тоже 0 (Hold, D-143)
  bool isFrequency = false; // Rate растёт слева направо, период убывает (D-150)
  bool hasZeroStep = false; // Перед долями такта есть ступень «0» (D-142)
  bool oneBar = false; // Верхняя ступень Delay — один такт
};

/**
 * Число ступеней режима BPM: 39 долей такта и, если есть, ступень «0»
 */
size_t countTimeSteps(const TimeScale& scale);

/**
 * Ступень, на которую указывает положение ручки 0..1
 */
size_t findTimeStep(const TimeScale& scale, float position);

/**
 * Положение ручки 0..1, которое указывает ровно на ступень
 */
float getTimeStepPosition(const TimeScale& scale, size_t step);

/**
 * Время в секундах по положению ручки. Темп в BPM, если он не больше нуля, берётся 120.
 * Без выделения памяти: вызывается в аудиопотоке
 */
float toSeconds(const TimeScale& scale, float position, bool isSynced, float tempo);

/**
 * Положение ручки режима ms для времени в секундах. Обратно к toSeconds в режиме ms
 */
float fromSeconds(const TimeScale& scale, float seconds);

/**
 * Положение ручки для времени в секундах в данном режиме: в режиме ms по логарифмической шкале
 * (у Hold время короче кратчайшего — ровно 0), в режиме BPM ближайшая по отношению длительностей ступень (D-141).
 * Так узел на экране огибающей переводит время под мышью в значение параметра (D-144)
 */
float findTimePosition(const TimeScale& scale, float seconds, bool isSynced, float tempo);

/**
 * Переводит положение ручки в другой режим так, чтобы время почти не изменилось (D-141):
 * в режим BPM — на ближайшую по отношению длительностей ступень, в режим ms — на время этой ступени
 */
float convertTimeMode(const TimeScale& scale, float position, bool isSynced, float tempo);

/**
 * Текст значения. В режиме ms до секунды в миллисекундах «5.0 ms», «250 ms», дальше в секундах «1.50 s»,
 * в тесном поле без пробела перед единицами: единицы здесь часть числа. В режиме BPM подпись ступени «1/4T»
 */
std::string formatTime(const TimeScale& scale, float position, bool isSynced, bool isShort = false);

/**
 * Обратно к formatTime: в режиме ms число с единицами «ms» или «s», без единиц это секунды,
 * в режиме BPM подпись ступени без учёта регистра. Пусто, если текст не подходит
 */
std::optional<float> parseTime(const TimeScale& scale, std::string_view text, bool isSynced);
