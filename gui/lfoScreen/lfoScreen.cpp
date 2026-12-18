#include "./lfoScreen.h"

#include <algorithm>
#include <array>
#include <cmath>

#include "../colorTools/colorTools.h"
#include "../meshBuilder/meshBuilder.h"

void LfoScreen::refresh(const ModuleInstance& module) {
  const auto& values = module.parameters;
  const auto wave = (LFO_WAVE)values.at("wave");
  const auto& classic = wave == LFO_WAVE::CUSTOM && !module.lfoShape.empty() ? module.lfoShape : getLfoTemplate(wave);
  const bool random = values.at("type") > 0;
  const int columns = random ? (values.at("mode") == 2 ? 5 : 8) : (int)values.at("gridX");
  const int rows = random ? 4 : (int)values.at("gridY");
  const bool unipolar = values.at("polarity") > 0;

  if (this->columns == columns && this->rows == rows && this->unipolar == unipolar
    && (random ? this->shape.empty() : this->shape == classic)) {
    return;
  }

  this->columns = columns;
  this->rows = rows;
  this->unipolar = unipolar;

  if (random) {
    this->shape.clear();
  } else {
    this->shape = classic;
  }

  this->markDirty();
}

void LfoScreen::build(MeshBuilder& builder, Rml::Vector2f size, float scale) {
  if (this->columns == 0) {
    return;
  }

  const float margin = 6 * scale;
  const float width = size.x - 2 * margin;
  const float height = size.y - 2 * margin;
  const auto point = [&](float x, float y) {
    return Rml::Vector2f(margin + x * width, margin + (1 - y) * height);
  };
  const auto line = [&](Rml::Vector2f a, Rml::Vector2f b, Rml::byte alpha) {
    builder.addLine(std::array{ a, b }, scale, withAlpha(ACCENT_COLOR, alpha));
  };

  for (int i = 0; i <= this->columns; i++) {
    const float x = (float)i / this->columns;
    line(point(x, 0), point(x, 1), 32);
  }

  for (int i = 0; i <= this->rows; i++) {
    const float y = (float)i / this->rows;
    line(point(0, y), point(1, y), 32);
  }

  const float zero = this->unipolar ? 0 : 0.5f;
  line(point(0, zero), point(1, zero), 92);

  if (this->shape.empty()) {
    return;
  }

  std::vector<Rml::Vector2f> points;
  const Rml::Colourb ink(159, 196, 245);

  // Точные края участков сохраняют вертикальные скачки и независимые концы периода.
  for (size_t i = 0; i < this->shape.size(); i++) {
    const LfoNode& node = this->shape[i];
    points.push_back(point(node.x, node.y));

    if (i + 1 == this->shape.size() || node.curve == 0) {
      continue;
    }

    const float end = this->shape[i + 1].x;
    const int steps = (int)std::ceil(128 * (end - node.x));

    for (int step = 1; step < steps; step++) {
      const float x = std::lerp(node.x, end, (float)step / steps);
      points.push_back(point(x, (float)sampleLfoShape(this->shape, x)));
    }
  }

  builder.addLine(points, 5 * scale, withAlpha(ACCENT_COLOR, 70));
  builder.addLine(points, 1.6f * scale, ink);

  for (const LfoNode& node : this->shape) {
    builder.addRing({ .center = point(node.x, node.y), .outerRadius = 3 * scale }, single(ink), single(ink));
  }
}
