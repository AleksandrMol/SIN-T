#include "./onePole.h"

float OnePole::getCoefficient(float g) {
  return g / (1.0f + g);
}

void OnePole::reset() {
  this->state = 0.0f;
}

float OnePole::process(float in, float coefficient) {
  const float v = coefficient * (in - this->state);
  const float low = v + this->state;
  this->state = low + v;

  return low;
}
