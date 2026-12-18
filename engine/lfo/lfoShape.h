#pragma once

#include <cstddef>
#include <vector>

enum class LFO_WAVE {
  SINE,
  TRIANGLE,
  SAW_UP,
  SQUARE,
  SAW_DOWN,
  FLAT,
  CUSTOM,
};

struct LfoNode {
  float x;
  float y; // Всегда 0..1, полярность применяется к результату
  float curve = 0.0f; // Изгиб участка до следующего узла, -1..1

  bool operator==(const LfoNode&) const = default;
};

using LfoShape = std::vector<LfoNode>;
inline constexpr size_t MAX_LFO_NODES = 64;

bool isValidLfoShape(const LfoShape& shape);
const LfoShape& getLfoTemplate(LFO_WAVE wave);

/**
 * Значение формы 0..1. На скачке берётся последний узел с данной координатой.
 */
double sampleLfoShape(const LfoShape& shape, double phase);
