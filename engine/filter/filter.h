#pragma once
#include <cstdint>

class Filter {
  public:
    Filter();
    void setSampleRate(float sampleRate);
    void reset();
    float calculateOut(float in);

    /**
     * Шаг обработки с готовым коэффициентом: так куску не нужно считать экспоненту на каждый сэмпл
     */
    float calculateOut(float in, float alpha) {
      float output = this->previousOut + alpha * (in - this->previousOut);
      this->previousOut = output;
      return output;
    }

    /**
     * Коэффициент для частоты среза
     */
    float getAlpha(float cutoff) const;

  private:
    float alpha;
    float previousOut;
    float currentOut;
    uint32_t cutoff;
    float sampleRate;

    void setCutoff(uint32_t cutoff);
    void calculateAlpha();
};

