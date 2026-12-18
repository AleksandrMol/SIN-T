#pragma once

#include "../engine/lfo/lfoProcessor.h"

/**
 * Положение Rate для частоты в Гц (D-150)
 */
inline float lfoRate(float hz) {
  return fromSeconds(*findByKey(LFO_DESCRIPTOR.parameters, "rate")->timeScale, 1.0f / hz);
}
