#pragma once

/**
 * Звено первого порядка с трапециевидным интегрированием, как у SVF: та же деформация частот,
 * поэтому в паре со звеньями SVF фильтр Баттерворта получается ровным (D-111).
 * Прежний однополюсный фильтр (Filter) остаётся у LP 6 дБ/окт ради совместимости звука
 */
class OnePole {
  public:
    /**
     * Коэффициент по g = tan(π·срез/частота дискретизации)
     */
    static float getCoefficient(float g);

    void reset();

    /**
     * Выход ФНЧ. ФВЧ — это вход минус он
     */
    float process(float in, float coefficient);

  private:
    float state = 0.0f;
};
