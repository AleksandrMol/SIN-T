#include "./svf.h"

SvfCoefficients Svf::getCoefficients(float g, float k) {
  const float a1 = 1.0f / (1.0f + g * (g + k));
  const float a2 = g * a1;

  return { k, a1, a2, g * a2 };
}

void Svf::reset() {
  this->ic1 = 0.0f;
  this->ic2 = 0.0f;
}

SvfOutput Svf::process(float in, const SvfCoefficients& coefficients) {
  const float v3 = in - this->ic2;
  const float v1 = coefficients.a1 * this->ic1 + coefficients.a2 * v3;
  const float v2 = this->ic2 + coefficients.a2 * this->ic1 + coefficients.a3 * v3;

  this->ic1 = 2.0f * v1 - this->ic1;
  this->ic2 = 2.0f * v2 - this->ic2;

  return { v2, v1 };
}
