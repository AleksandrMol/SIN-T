#include "./lfoScreen.h"

#include <algorithm>
#include <array>
#include <cmath>

#include "../colorTools/colorTools.h"
#include "../elementTools/elementTools.h"
#include "../meshBuilder/meshBuilder.h"

namespace {
  constexpr float MARGIN = 6;
  constexpr float HIT_RADIUS = 9;

  /** Размеры области в rem, одинаковые для попадания мышью и отрисовки. */
  Rml::Vector2f extent(LfoScreen* screen) {
    return screen->GetBox().GetSize(Rml::BoxArea::Border) / getUnitScale(screen) - Rml::Vector2f(2 * MARGIN);
  }

  Rml::Vector2f local(LfoScreen* screen, Rml::Vector2f mouse) {
    return (mouse - screen->GetAbsoluteOffset(Rml::BoxArea::Border)) / getUnitScale(screen) - Rml::Vector2f(MARGIN);
  }

  bool bendable(const LfoNode& a, const LfoNode& b) {
    return a.x < b.x && a.y != b.y;
  }

  Rml::Vector2f marker(const LfoShape& shape, size_t i) {
    const auto& a = shape[i];
    const auto& b = shape[i + 1];
    return { (a.x + b.x) / 2, (float)sampleLfoSegment(a, b, 0.5) };
  }

  /** Одна ломаная для отрисовки и захвата мышью, включая узкие крутые участки. */
  void trace(std::vector<Rml::Vector2f>& points, const LfoNode& a, const LfoNode& b,
             Rml::Vector2f size, float margin = 0) {
    points.clear();
    const int steps = a.curve && bendable(a, b) ? std::max(16, 2 * (int)std::ceil(96 * (b.x - a.x))) : 1;

    for (int step = 0; step <= steps; step++) {
      const float t = (float)step / steps;
      const float x = std::lerp(a.x, b.x, t);
      const float y = step == 0 ? a.y : step == steps ? b.y : (float)sampleLfoSegment(a, b, t);
      points.emplace_back(margin + x * size.x, margin + (1 - y) * size.y);
    }
  }

  float distanceSquared(Rml::Vector2f p, Rml::Vector2f a, Rml::Vector2f b) {
    const auto d = b - a;
    const auto offset = p - a;
    const float lengthSquared = d.DotProduct(d);
    const float t = lengthSquared > 0 ? std::clamp(offset.DotProduct(d) / lengthSquared, 0.0f, 1.0f) : 0;
    const auto delta = offset - d * t;
    return delta.DotProduct(delta);
  }

  enum class HIT { EMPTY, NODE, MARKER, LINE };

  struct Handle {
    HIT kind = HIT::EMPTY;
    size_t index = 0;
  };

  /** Выбираем ближайшую ручку, затем ближайший участок. */
  Handle pick(const LfoShape& shape, Rml::Vector2f p, Rml::Vector2f size) {
    Handle result;
    float best = HIT_RADIUS * HIT_RADIUS;
    const auto test = [&](float x, float y, Handle handle) {
      const float dx = p.x - x * size.x;
      const float dy = p.y - (1 - y) * size.y;
      const float distance = dx * dx + dy * dy;

      if (distance < best) {
        best = distance;
        result = handle;
      }
    };

    if (shape.empty()) {
      return {};
    }

    // При совпадении с краем внутренний узел можно удалить или оттащить обратно.
    for (size_t i = 1; i + 1 < shape.size(); i++) {
      test(shape[i].x, shape[i].y, { HIT::NODE, i });
    }

    test(shape.front().x, shape.front().y, { HIT::NODE, 0 });
    test(shape.back().x, shape.back().y, { HIT::NODE, shape.size() - 1 });

    Handle line;
    float nearest = HIT_RADIUS * HIT_RADIUS;
    std::vector<Rml::Vector2f> points;

    for (size_t i = 0; i + 1 < shape.size(); i++) {
      const auto& a = shape[i];
      const auto& b = shape[i + 1];

      if (!bendable(a, b) || p.x < a.x * size.x - HIT_RADIUS || p.x > b.x * size.x + HIT_RADIUS) {
        continue;
      }

      const auto mid = marker(shape, i);
      test(mid.x, mid.y, { HIT::MARKER, i });

      trace(points, a, b, size);

      for (size_t j = 1; j < points.size(); j++) {
        const float distance = distanceSquared(p, points[j - 1], points[j]);

        if (distance < nearest) {
          line = { HIT::LINE, i };
          nearest = distance;
        }
      }
    }

    return result.kind == HIT::EMPTY ? line : result;
  }
}

void LfoScreen::hover(std::optional<Rml::Vector2f> mouse) {
  std::optional<Highlight> next;

  if (mouse && !this->shape.empty()) {
    const auto [kind, index] = pick(this->shape, local(this, *mouse), extent(this));

    if (kind != HIT::EMPTY) {
      next = Highlight{ index, kind != HIT::NODE };
    }
  }

  if (next != this->highlight) {
    this->highlight = next;
    this->markDirty();
  }
}

std::optional<LfoScreen::Highlight> LfoScreen::getHighlight() const {
  return this->highlight;
}

LfoNode LfoScreen::position(Rml::Vector2f mouse) {
  const auto p = local(this, mouse);
  const auto size = extent(this);
  const auto coordinate = [&](float value, int steps) {
    value = std::clamp(value, 0.0f, 1.0f);
    return this->snap ? std::round(value * steps) / steps : value;
  };

  return { coordinate(p.x / size.x, this->columns), coordinate(1 - p.y / size.y, this->rows) };
}

LfoShape LfoScreen::doubleClick(Rml::Vector2f mouse) {
  if (this->shape.empty()) {
    return {};
  }

  auto edited = this->shape;
  const auto [kind, i] = pick(edited, local(this, mouse), extent(this));

  if (kind == HIT::NODE) {
    if (i == 0 || i + 1 == edited.size()) {
      return {};
    }

    edited.erase(edited.begin() + i);
  } else if (kind == HIT::MARKER) {
    edited[i].curve = 0;
  } else if (edited.size() < MAX_LFO_NODES) {
    const auto node = this->position(mouse);
    const auto next = std::upper_bound(edited.begin() + 1, edited.end() - 1, node.x,
      [](float x, const LfoNode& other) { return x < other.x; });
    edited.insert(next, node);
  }

  return edited;
}

const LfoShape& LfoScreen::getShape() const {
  return this->shape;
}

/** Считаем от начала жеста, чтобы не потерять узел на скачке и при выходе за экран. */
LfoShape LfoScreen::moveHandle(const LfoShape& original, Rml::Vector2f press, Rml::Vector2f mouse) {
  const auto [kind, i] = pick(original, local(this, press), extent(this));

  if (kind == HIT::EMPTY || this->shape.empty()) {
    return {};
  }

  auto edited = original;
  auto& node = edited[i];

  if (kind == HIT::NODE) {
    const auto target = this->position(mouse);
    node.y = target.y;

    if (i > 0 && i + 1 < edited.size()) {
      node.x = std::clamp(target.x, edited[i - 1].x, edited[i + 1].x);
    }
  } else {
    const float direction = edited[i + 1].y > node.y ? 1 : -1;
    const float change = direction * (press.y - mouse.y) / getUnitScale(this) / 40;
    node.curve = std::clamp(node.curve + change, -MAX_LFO_CURVE, MAX_LFO_CURVE);
  }

  return edited;
}

void LfoScreen::refresh(const ModuleInstance& module) {
  const auto& values = module.parameters;
  this->snap = values.at("snap") > 0;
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

  if (random || this->shape.size() != classic.size()) {
    this->highlight.reset();
  }

  if (random) {
    this->shape.clear();
  } else {
    this->shape = classic;
  }

  this->markDirty();
}

bool LfoScreen::setHistory(std::vector<float> values) {
  if (values == this->history) {
    return false;
  }

  this->history = std::move(values);
  this->markDirty();

  return true;
}

const std::vector<float>& LfoScreen::getHistory() const {
  return this->history;
}

bool LfoScreen::setPointer(std::optional<float> pointer) {
  if (pointer == this->pointer) {
    return false;
  }

  this->pointer = pointer;
  this->markDirty();

  return true;
}

std::optional<float> LfoScreen::getPointer() const {
  return this->pointer;
}

void LfoScreen::build(MeshBuilder& builder, Rml::Vector2f size, float scale) {
  if (this->columns == 0) {
    return;
  }

  const float margin = MARGIN * scale;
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

  std::vector<Rml::Vector2f> points;
  const Rml::Colourb ink(159, 196, 245);

  if (this->shape.empty()) {
    points.reserve(this->history.size());

    for (size_t i = 0; i < this->history.size(); i++) {
      const float x = 1 - (float)(this->history.size() - 1 - i) / ReadoutHistory::INTERVALS;
      const float y = this->unipolar ? this->history[i] : (1 + this->history[i]) * 0.5f;
      points.push_back(point(x, std::clamp(y, 0.0f, 1.0f)));
    }

    if (points.size() == 1) {
      points.insert(points.begin(), points.front() - Rml::Vector2f(scale, 0));
    }

    builder.addLine(points, 5 * scale, withAlpha(ACCENT_COLOR, 70));
    builder.addLine(points, 1.6f * scale, ink);
    return;
  }

  // Своя нормаль на каждом конце участка. На остром изломе общая нормаль
  // соседних участков ложилась вдоль линии и сводила толщину к нулю.
  for (size_t i = 0; i + 1 < this->shape.size(); i++) {
    const auto& a = this->shape[i];
    const auto& b = this->shape[i + 1];

    if (a.x == b.x && a.y == b.y) {
      continue;
    }

    trace(points, a, b, { width, height }, margin);
    builder.addLine(points, 5 * scale, withAlpha(ACCENT_COLOR, 70));
    builder.addLine(points, 1.6f * scale, ink);
  }

  for (size_t i = 0; i + 1 < this->shape.size(); i++) {
    if (bendable(this->shape[i], this->shape[i + 1])) {
      const auto mid = marker(this->shape, i);
      builder.addRing({ .center = point(mid.x, mid.y), .innerRadius = 2 * scale, .outerRadius = 3.5f * scale }, single(ink), single(ink));
    }
  }

  for (const LfoNode& node : this->shape) {
    builder.addRing({ .center = point(node.x, node.y), .outerRadius = 3 * scale }, single(ink), single(ink));
  }

  if (this->highlight) {
    const auto [i, curve] = *this->highlight;

    if (!curve || bendable(this->shape[i], this->shape[i + 1])) {
      const auto handle = curve ? marker(this->shape, i) : Rml::Vector2f(this->shape[i].x, this->shape[i].y);
      const auto center = point(handle.x, handle.y);
      const auto halo = single(withAlpha(ACCENT_COLOR, 90));
      const auto lit = single(Rml::Colourb(230, 240, 255));
      builder.addRing({ .center = center, .outerRadius = 7.5f * scale, .feather = 3 * scale, .steps = 24 }, halo, halo);
      builder.addRing({ .center = center, .outerRadius = 4.5f * scale }, lit, lit);
    }
  }

  if (this->pointer) {
    const float x = *this->pointer;
    builder.addLine(std::array{ point(x, 0), point(x, 1) }, scale, withAlpha(ink, 128));
  }
}
