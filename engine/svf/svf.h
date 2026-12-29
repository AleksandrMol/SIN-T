#pragma once

/**
 * Коэффициенты звена на один сэмпл
 */
struct SvfCoefficients {
  float k; // Затухание, 1/Q
  float a1;
  float a2;
  float a3;
};

/**
 * Выходы звена на одном сэмпле. ВЧ и режекторный выходы получаются из них: high = in − k·band − low
 */
struct SvfOutput {
  float low;
  float band;
};

/**
 * Звено второго порядка: линейный фильтр с переменными состояния, трапециевидное интегрирование
 * (Andrew Simper, Cytomic, «SvfLinearTrapOptimised2», D-111). Устойчиво при любом k > 0,
 * частоту среза можно менять на каждом сэмпле
 */
class Svf {
  public:
    /**
     * Коэффициенты по g = tan(π·срез/частота дискретизации) и затуханию k
     */
    static SvfCoefficients getCoefficients(float g, float k) {
      const float a1 = 1.0f / (1.0f + g * (g + k));
      const float a2 = g * a1;

      return { k, a1, a2, g * a2 };
    }

    void reset();
    SvfOutput process(float in, const SvfCoefficients& coefficients) {
      const float v3 = in - this->ic2;
      const float v1 = coefficients.a1 * this->ic1 + coefficients.a2 * v3;
      const float v2 = this->ic2 + coefficients.a2 * this->ic1 + coefficients.a3 * v3;

      this->ic1 = 2.0f * v1 - this->ic1;
      this->ic2 = 2.0f * v2 - this->ic2;

      return { v2, v1 };
    }

  private:
    float ic1 = 0.0f;
    float ic2 = 0.0f;
};
