#pragma once

#include "../engine/env/envProcessor.h"

/**
 * Положение ручки времени ENV для заданных секунд в режиме ms (D-140): тесты пишут время по-человечески
 */
inline float envTime(const char* key, float seconds) {
  const ParameterDescriptor* parameter = findByKey(ENV_DESCRIPTOR.parameters, key);

  return parameter->timeScale->isZeroAtMinimum && seconds <= 0.0f ? 0.0f : fromSeconds(*parameter->timeScale, seconds);
}

/**
 * Положение ручки времени ENV для ступени режима BPM по её подписи: «1/4», «2 bars T», «0»
 */
inline float envStep(const char* key, const char* label) {
  const ParameterDescriptor* parameter = findByKey(ENV_DESCRIPTOR.parameters, key);

  return parseTime(*parameter->timeScale, label, true).value_or(-1.0f);
}
