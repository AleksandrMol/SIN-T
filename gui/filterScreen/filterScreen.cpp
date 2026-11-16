#include "./filterScreen.h"

#include <algorithm>
#include <array>
#include <cmath>

#include "../colorTools/colorTools.h"
#include "../meshBuilder/meshBuilder.h"

namespace {
  constexpr int STEPS = 160;

  // Частота дискретизации для экрана: настоящую редактор не знает, а кривая у Найквиста и так почти не видна
  constexpr double SCREEN_SAMPLE_RATE = 48000.0;

  const Rml::Colourb GRID_COLOR = withAlpha(ACCENT_COLOR, 26);
  const Rml::Colourb ZERO_COLOR = withAlpha(ACCENT_COLOR, 56);
  const Rml::Colourb FILL_COLOR = withAlpha(ACCENT_COLOR, 72);
  const Rml::Colourb FILL_EDGE_COLOR = withAlpha(ACCENT_COLOR, 12);
  const Rml::Colourb GLOW_COLOR = withAlpha(ACCENT_COLOR, 70);
  const Rml::Colourb LINE_COLOR(159, 196, 245);

  double toX(double frequency) {
    return std::log(frequency / FILTER_SCREEN_MIN_HZ) / std::log(FILTER_SCREEN_MAX_HZ / FILTER_SCREEN_MIN_HZ);
  }

  double toY(double db) {
    return (db - FILTER_SCREEN_BOTTOM_DB) / (FILTER_SCREEN_TOP_DB - FILTER_SCREEN_BOTTOM_DB);
  }

  bool isSameShape(const FilterShape& first, const FilterShape& second) {
    return first.type == second.type && first.order == second.order && first.cutoff == second.cutoff
      && first.res == second.res && first.mix == second.mix && first.level == second.level;
  }
}

std::vector<Rml::Vector2f> traceFilter(const FilterShape& shape, int steps) {
  std::vector<Rml::Vector2f> points;
  points.reserve((size_t)steps + 2);

  const auto addPoint = [&](double frequency) {
    const double y = toY(getFilterResponseDb(shape, frequency, SCREEN_SAMPLE_RATE));
    points.push_back({ (float)toX(frequency), (float)std::clamp(y, 0.0, 1.0) });
  };

  // Пик резонанса узкий: точка ровно на срезе, иначе на редкой сетке он срежется
  const double cutoffX = toX(std::clamp((double)shape.cutoff, FILTER_SCREEN_MIN_HZ, FILTER_SCREEN_MAX_HZ));
  bool hasCutoff = false;

  for (int step = 0; step <= steps; step++) {
    const double x = (double)step / (double)steps;

    if (!hasCutoff && x >= cutoffX) {
      hasCutoff = true;

      if (x > cutoffX) {
        addPoint(FILTER_SCREEN_MIN_HZ * std::pow(FILTER_SCREEN_MAX_HZ / FILTER_SCREEN_MIN_HZ, cutoffX));
      }
    }

    addPoint(FILTER_SCREEN_MIN_HZ * std::pow(FILTER_SCREEN_MAX_HZ / FILTER_SCREEN_MIN_HZ, x));
  }

  return points;
}

void FilterScreen::setShape(const FilterShape& shape) {
  if (!isSameShape(shape, this->shape)) {
    this->shape = shape;
    this->markDirty();
  }
}

const FilterShape& FilterScreen::getShape() const {
  return this->shape;
}

/**
 * Слои снизу вверх: сетка по декадам частоты и линия 0 дБ, заливка под кривой до низа, свечение, сама линия
 */
void FilterScreen::build(MeshBuilder& builder, Rml::Vector2f size, float scale) {
  for (const double frequency : { 100.0, 1000.0, 10000.0 }) {
    const float x = std::round(size.x * (float)toX(frequency)) + 0.5f;
    const Rml::Vector2f line[2] = { { x, 0.0f }, { x, size.y } };

    builder.addLine(line, scale, GRID_COLOR);
  }

  const float zeroY = std::round(size.y * (1.0f - (float)toY(0.0))) + 0.5f;
  const Rml::Vector2f zero[2] = { { 0.0f, zeroY }, { size.x, zeroY } };

  builder.addLine(zero, scale, ZERO_COLOR);

  std::vector<Rml::Vector2f> points;

  for (const Rml::Vector2f point : traceFilter(this->shape, STEPS)) {
    points.push_back({ point.x * size.x, (1.0f - point.y) * size.y });
  }

  const std::array<Rml::Colourb, 4> quadColors = { FILL_COLOR, FILL_COLOR, FILL_EDGE_COLOR, FILL_EDGE_COLOR };

  for (size_t index = 0; index + 1 < points.size(); index++) {
    const Rml::Vector2f from = points[index];
    const Rml::Vector2f to = points[index + 1];
    const std::array<Rml::Vector2f, 4> quad = { from, to, Rml::Vector2f(to.x, size.y), Rml::Vector2f(from.x, size.y) };

    builder.addConvexPolygon(quad, quadColors);
  }

  builder.addLine(points, 5.0f * scale, GLOW_COLOR);
  builder.addLine(points, 1.6f * scale, LINE_COLOR);
}
