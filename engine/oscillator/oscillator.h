#pragma once

enum class WAVE_TYPE {
  SIN = 1,
  SQR = 2,
  SAW = 3,
  TNG = 4,
};

/**
 * Форма волны без сглаживания разрывов: фаза 0..1, значение -1..1. В точке разрыва — значение после него.
 * Из неё же звучит осциллятор, по ней экран редактора рисует волну (D-094, D-108)
 */
float shapeWave(WAVE_TYPE type, float phase);

/**
 * Первая реализация осциллятора
 *
 * Осциллятор генерирует волну, и больше ничего не делает
 */
class Oscillator {
  public:
    Oscillator();
    float currentSample;
    void setWave(WAVE_TYPE);
    WAVE_TYPE getWave();
    void stopWave();
    void setSampleRate(float sampleRate);
    void setPhase(float phase);

    /**
     * Высчитывает и меняет значение текущего семпла
     */
    void doSample() {
      // Сдвиг не больше периода, поэтому одного вычитания хватает. При нулевом сдвиге фаза та же до бита.
      // Пока сдвиг меняется, настоящий шаг фазы отличается от phaseStep и polyBLEP сглаживает разрыв чуть неточно
      float shifted = this->phase + this->phaseOffset;

      if (shifted >= 1.0f) {
        shifted -= 1.0f;
      }

      this->currentSample = this->calculateWave(shifted);

      this->phase += this->phaseStep;

      // Удерживаем фазу в пределах от 0.0 до 1.0, чтобы избежать переполнения float
      if (this->phase >= 1.0f) {
        this->phase -= 1.0f;
      }
    }

    /**
     * Установить значение громкости
     */
    void setVolume(float volume) {
      this->volume = volume;
    }

    /**
     * Установить значение частоты. Меняет и значение шага фазы.
     */
    void setFreq(float freq) {
      this->freq = freq;
      this->setPhaseStep();
    }

    /**
     * Сдвиг фазы, доля периода 0..1. Действует сразу, в том числе на звучащую ноту (D-105)
     */
    void setPhaseOffset(float offset) {
      this->phaseOffset = offset;
    }

  private:
    WAVE_TYPE waveType;
    float sampleRate;
    float freq;
    float phase;
    float phaseOffset;
    float phaseStep;
    float volume;

    /**
     * Установить шаг фазы
     */
    void setPhaseStep() {
      this->phaseStep = this->freq / this->sampleRate;
    }

    float polyBlep(float phase, float phaseStep);
    float calculateWave(float phase);
};
