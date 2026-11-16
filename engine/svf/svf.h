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
    static SvfCoefficients getCoefficients(float g, float k);

    void reset();
    SvfOutput process(float in, const SvfCoefficients& coefficients);

  private:
    float ic1 = 0.0f;
    float ic2 = 0.0f;
};
