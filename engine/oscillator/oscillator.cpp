#include "./oscillator.h"

#include <cmath>
#include <numbers>

float shapeWave(WAVE_TYPE type, float phase) {
  switch (type) {
    case WAVE_TYPE::SIN:
      return std::sin(2.0f * std::numbers::pi_v<float> * phase);
    case WAVE_TYPE::SQR:
      return phase < 0.5f ? 1.0f : -1.0f;
    case WAVE_TYPE::SAW:
      return 2.0f * phase - 1.0f;
    case WAVE_TYPE::TNG:
      return phase < 0.5f ? 4.0f * phase - 1.0f : 3.0f - 4.0f * phase;
  }

  return 0.0f;
}

Oscillator::Oscillator() {
  this->sampleRate = 44100.0f;
  this->freq = 440.0f;
  this->volume = 0.1f;
  this->phase = 0.0f;
  this->phaseOffset = 0.0f;
  this->currentSample = 0.0f;

  this->setPhaseStep();
  this->setWave(WAVE_TYPE::SAW);
}

/**
 * Получить значение текущего типа волны
 */
WAVE_TYPE Oscillator::getWave() {
  return this->waveType;
};

/**
 * Мягкое прекращение генерирования волны, возвращение фазы в начальное состояние
 */
void Oscillator::stopWave() {
  this->phase = 0.0f;
  this->currentSample = 0.0f;
};

/**
 * Установить частоту дискретизации. Меняет и значение шага фазы.
 */
void Oscillator::setSampleRate(float sample_rate) {
  this->sampleRate = sample_rate;
  this->setPhaseStep();
}

/**
 * Поставить фазу, доля периода 0..1. Начало ноты (D-105)
 */
void Oscillator::setPhase(float phase) {
  this->phase = phase;
}

/**
 * Установить тип волны
 */
void Oscillator::setWave(WAVE_TYPE waveType) {
  this->waveType = waveType;
}

/**
 * Метод коррекции волны для избавления от алиаса
 */
float Oscillator::polyBlep(float phase, float phaseStep) {
  if(phase < phaseStep) {
    phase /= phaseStep;

    return phase + phase - phase * phase - 1.0f;
  }

  if (phase > 1.0f - phaseStep) {
    phase = (phase - 1.0f) / phaseStep;

    return phase * phase + phase + phase + 1.0f;
  }

  return 0.0f;
};

/**
 * Значение волны: форма из shapeWave, у пилы и меандра разрывы сглажены polyBLEP против алиаса
 */
float Oscillator::calculateWave(float phase) {
  float value = shapeWave(this->waveType, phase);

  if (this->waveType == WAVE_TYPE::SAW) {
    value -= polyBlep(phase, this->phaseStep);
  } else if (this->waveType == WAVE_TYPE::SQR) {
    float shiftedPhase = phase + 0.5f;

    if (shiftedPhase >= 1.0f) {
      shiftedPhase -= 1.0f;
    }

    value += polyBlep(phase, this->phaseStep);
    value -= polyBlep(shiftedPhase, this->phaseStep);
  }

  return value * this->volume;
}
