#pragma once

#include <RmlUi/Core.h>

#include <vector>

#include "../../engine/filter/filterProcessor.h"
#include "../meshElement/meshElement.h"

// Границы экрана фильтра: частоты по логарифмической шкале, усиление в дБ
// Как у ручки Cutoff (D-115): у края ручки срез у края экрана
constexpr double FILTER_SCREEN_MIN_HZ = 8.0;
constexpr double FILTER_SCREEN_MAX_HZ = 22050.0;
constexpr double FILTER_SCREEN_TOP_DB = 30.0;
constexpr double FILTER_SCREEN_BOTTOM_DB = -54.0;

/**
 * Кривая фильтра, как её рисует экран: x 0..1 по логарифму частоты, y 0..1 снизу вверх.
 * Выше и ниже экрана кривая обрезается краем. steps — число отрезков на всю ширину
 */
std::vector<Rml::Vector2f> traceFilter(const FilterShape& shape, int steps);

/**
 * Мини-экран фильтра (D-094, D-112): кривая по параметрам модуля, а не по звуку.
 * Сетка строится только при смене настройки или размера, поэтому в простое кадров нет
 */
class FilterScreen : public MeshElement {
  public:
    using MeshElement::MeshElement;

    void setShape(const FilterShape& shape);
    const FilterShape& getShape() const;

  protected:
    void build(MeshBuilder& builder, Rml::Vector2f size, float scale) override;

  private:
    FilterShape shape;
};
