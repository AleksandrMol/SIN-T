#include "./lfoShape.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <numbers>

namespace {
  // Готовятся до запуска звука. Крайние изгибы дают точные четверти синусоиды.
  const std::array<LfoShape, (size_t)LFO_WAVE::CUSTOM> TEMPLATES = {{
    { { 0, 0.5f, 1 }, { 0.25f, 1, -1 }, { 0.5f, 0.5f, 1 }, { 0.75f, 0, -1 }, { 1, 0.5f } },
    { { 0, 0.5f }, { 0.25f, 1 }, { 0.75f, 0 }, { 1, 0.5f } },
    { { 0, 0 }, { 1, 1 } },
    { { 0, 1 }, { 0.5f, 1 }, { 0.5f, 0 }, { 1, 0 } },
    { { 0, 1 }, { 1, 0 } },
    { { 0, 0.5f }, { 1, 0.5f } },
  }};
}

bool isValidLfoShape(const LfoShape& shape) {
  if (shape.size() < 2 || shape.size() > MAX_LFO_NODES || shape.front().x != 0 || shape.back().x != 1) {
    return false;
  }

  float previous = 0;

  for (const LfoNode& node : shape) {
    if (!(node.x >= previous && node.x <= 1 && node.y >= 0 && node.y <= 1 && std::abs(node.curve) <= 1)) {
      return false;
    }

    previous = node.x;
  }

  return true;
}

const LfoShape& getLfoTemplate(LFO_WAVE wave) {
  return TEMPLATES[(size_t)wave < TEMPLATES.size() ? (size_t)wave : (size_t)LFO_WAVE::SAW_UP];
}

double sampleLfoShape(const LfoShape& shape, double phase) {
  const auto right = std::ranges::upper_bound(shape, phase, {}, &LfoNode::x);

  if (right == shape.end()) {
    return shape.back().y;
  }

  if (right == shape.begin()) {
    return right->y;
  }

  const LfoNode& left = *(right - 1);
  double t = (phase - left.x) / ((double)right->x - left.x);

  if (left.curve != 0) {
    const double angle = t * std::numbers::pi / 2;
    const double curved = left.curve > 0 ? std::sin(angle) : 1 - std::cos(angle);

    t = std::lerp(t, curved, std::abs(left.curve));
  }

  return std::lerp((double)left.y, (double)right->y, t);
}
