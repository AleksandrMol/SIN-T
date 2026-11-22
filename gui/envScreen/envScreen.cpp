#include "./envScreen.h"

#include <algorithm>
#include <array>
#include <cmath>

#include "../colorTools/colorTools.h"
#include "../elementTools/elementTools.h"
#include "../meshBuilder/meshBuilder.h"

namespace {
  constexpr int STEPS = 32;

  // Отступ огибающей от краёв экрана, dp: узлы на краю видны целиком
  constexpr float MARGIN = 6.0f;

  // Радиус попадания мышью в ручку и запас, в котором соседние ручки считаются одним местом, dp
  constexpr float HIT_RADIUS = 7.0f;
  constexpr float SAME_PLACE = 2.0f;

  constexpr float NODE_RADIUS = 3.0f;
  constexpr float CURVE_RADIUS = 2.5f;
  constexpr float HIGHLIGHT_RADIUS = 4.5f;

  constexpr float MAX_GRID_LINES = 8.0f;

  // Запас над огибающей при подборе масштаба: узел последней стадии можно потянуть дальше
  constexpr float SPAN_HEADROOM = 1.1f;
  constexpr float MIN_SPAN = 0.01f;

  const Rml::Colourb GRID_COLOR = withAlpha(ACCENT_COLOR, 26);
  const Rml::Colourb SUSTAIN_COLOR = withAlpha(ACCENT_COLOR, 14);
  const Rml::Colourb FILL_COLOR = withAlpha(ACCENT_COLOR, 72);
  const Rml::Colourb FILL_EDGE_COLOR = withAlpha(ACCENT_COLOR, 12);
  const Rml::Colourb GLOW_COLOR = withAlpha(ACCENT_COLOR, 70);
  const Rml::Colourb LINE_COLOR(159, 196, 245);
  const Rml::Colourb NODE_COLOR(159, 196, 245);
  const Rml::Colourb CURVE_COLOR(127, 136, 150);
  const Rml::Colourb HIGHLIGHT_COLOR(230, 240, 255);
  const Rml::Colourb HALO_COLOR = withAlpha(ACCENT_COLOR, 90);

  constexpr std::array<ENV_HANDLE, 7> ALL_HANDLES = {
    ENV_HANDLE::ATTACK,
    ENV_HANDLE::HOLD,
    ENV_HANDLE::DECAY,
    ENV_HANDLE::RELEASE,
    ENV_HANDLE::ATTACK_CURVE,
    ENV_HANDLE::DECAY_CURVE,
    ENV_HANDLE::RELEASE_CURVE,
  };

  float getQuarterSeconds() {
    return 60.0f / ENV_SCREEN_TEMPO;
  }

  /**
   * Наименьшее круглое число не меньше value для шага сетки: 1, 2, 5 и десятичные кратные, в режиме BPM четверть на степень двойки
   */
  float roundUp(float value, bool isSynced) {
    if (isSynced) {
      float step = getQuarterSeconds() / 64.0f;

      while (step < value) {
        step *= 2.0f;
      }

      return step;
    }

    // Десятичная степень считается заново, а не умножением: иначе 0,001 · 10 · 10 · 10 не ровно 1
    for (int power = -3;; power++) {
      for (const double mantissa : { 1.0, 2.0, 5.0 }) {
        const auto candidate = (float)(mantissa * std::pow(10.0, power));

        if (candidate >= value * 0.9999f) {
          return candidate;
        }
      }
    }
  }

  /**
   * Горизонталь 0..1 для времени от начала огибающей, без участка Sustain
   */
  float toX(float seconds, float span) {
    return seconds / span * (1.0f - ENV_SUSTAIN_WIDTH);
  }
}

float fitEnvSpan(const EnvShape& shape) {
  const float total = std::max((shape.attack + shape.hold + shape.decay + shape.release) * SPAN_HEADROOM, MIN_SPAN);

  if (shape.isSynced) {
    return roundUp(total, true);
  }

  // Мельче, чем шаг сетки: при 1, 2, 5 огибающая порой занимала бы половину экрана
  for (int power = -3;; power++) {
    for (const double mantissa : { 1.0, 1.5, 2.0, 3.0, 5.0, 7.5 }) {
      const auto candidate = (float)(mantissa * std::pow(10.0, power));

      if (candidate >= total * 0.9999f) {
        return candidate;
      }
    }
  }
}

float getEnvGridStep(const EnvShape& shape, float span) {
  return roundUp(span / MAX_GRID_LINES, shape.isSynced);
}

float getEnvReleaseStart(const EnvShape& shape, float span) {
  return toX(shape.attack + shape.hold + shape.decay, span) + ENV_SUSTAIN_WIDTH;
}

Rml::Vector2f getEnvHandlePoint(const EnvShape& shape, float span, ENV_HANDLE handle) {
  const float decayStart = shape.attack + shape.hold;
  const float releaseStart = getEnvReleaseStart(shape, span);
  const float fall = 1.0f - shape.sustain;

  switch (handle) {
    case ENV_HANDLE::ATTACK:
      return { toX(shape.attack, span), 1.0f };

    case ENV_HANDLE::HOLD:
      return { toX(decayStart, span), 1.0f };

    case ENV_HANDLE::DECAY:
      return { toX(decayStart + shape.decay, span), shape.sustain };

    case ENV_HANDLE::RELEASE:
      return { releaseStart + toX(shape.release, span), 0.0f };

    case ENV_HANDLE::ATTACK_CURVE:
      return { toX(shape.attack * 0.5f, span), shapeEnvStage(0.5f, shape.attackCurve) };

    case ENV_HANDLE::DECAY_CURVE:
      return { toX(decayStart + shape.decay * 0.5f, span), 1.0f - fall * shapeEnvStage(0.5f, shape.decayCurve) };

    case ENV_HANDLE::RELEASE_CURVE:
      return { releaseStart + toX(shape.release * 0.5f, span), shape.sustain * (1.0f - shapeEnvStage(0.5f, shape.releaseCurve)) };
  }

  return {};
}

std::vector<Rml::Vector2f> traceEnv(const EnvShape& shape, float span, int steps) {
  std::vector<Rml::Vector2f> points;
  points.reserve((size_t)steps * 3 + 4);

  const float decayStart = shape.attack + shape.hold;
  const float releaseStart = getEnvReleaseStart(shape, span);
  const float fall = 1.0f - shape.sustain;

  for (int step = 0; step <= steps; step++) {
    const float part = (float)step / (float)steps;

    points.push_back({ toX(shape.attack * part, span), shapeEnvStage(part, shape.attackCurve) });
  }

  for (int step = 0; step <= steps; step++) {
    const float part = (float)step / (float)steps;

    points.push_back({ toX(decayStart + shape.decay * part, span), 1.0f - fall * shapeEnvStage(part, shape.decayCurve) });
  }

  for (int step = 0; step <= steps; step++) {
    const float part = (float)step / (float)steps;

    points.push_back({ releaseStart + toX(shape.release * part, span), shape.sustain * (1.0f - shapeEnvStage(part, shape.releaseCurve)) });
  }

  return points;
}

float findEnvStageTime(const EnvShape& shape, float span, ENV_HANDLE node, float x) {
  const float seconds = x / (1.0f - ENV_SUSTAIN_WIDTH) * span;

  switch (node) {
    case ENV_HANDLE::ATTACK:
      return std::max(seconds, 0.0f);

    case ENV_HANDLE::HOLD:
      return std::max(seconds - shape.attack, 0.0f);

    case ENV_HANDLE::DECAY:
      return std::max(seconds - shape.attack - shape.hold, 0.0f);

    case ENV_HANDLE::RELEASE:
      return std::max((x - getEnvReleaseStart(shape, span)) / (1.0f - ENV_SUSTAIN_WIDTH) * span, 0.0f);

    default:
      return 0.0f;
  }
}

float getEnvCurveDirection(ENV_HANDLE handle) {
  switch (handle) {
    case ENV_HANDLE::ATTACK_CURVE:
      return 1.0f;

    case ENV_HANDLE::DECAY_CURVE:
    case ENV_HANDLE::RELEASE_CURVE:
      return -1.0f;

    default:
      return 0.0f;
  }
}

bool isEnvCurveHandle(ENV_HANDLE handle) {
  return getEnvCurveDirection(handle) != 0.0f;
}

const char* getEnvHandleParameter(ENV_HANDLE handle) {
  switch (handle) {
    case ENV_HANDLE::ATTACK:
      return "attack";
    case ENV_HANDLE::HOLD:
      return "hold";
    case ENV_HANDLE::DECAY:
      return "decay";
    case ENV_HANDLE::RELEASE:
      return "release";
    case ENV_HANDLE::ATTACK_CURVE:
      return "attackCurve";
    case ENV_HANDLE::DECAY_CURVE:
      return "decayCurve";
    case ENV_HANDLE::RELEASE_CURVE:
      return "releaseCurve";
  }

  return "";
}

ENV_HANDLE pickEnvHandle(std::span<const ENV_HANDLE> candidates, Rml::Vector2f delta, bool isLater) {
  if (!isLater && std::fabs(delta.y) > std::fabs(delta.x)) {
    for (const ENV_HANDLE handle : candidates) {
      if (isEnvCurveHandle(handle) || handle == ENV_HANDLE::DECAY) {
        return handle;
      }
    }
  }

  return isLater ? candidates.back() : candidates.front();
}

void EnvScreen::setShape(const EnvShape& shape) {
  const float span = this->isFrozen ? this->span : fitEnvSpan(shape);

  if (shape != this->shape || span != this->span) {
    this->shape = shape;
    this->span = span;
    this->markDirty();
  }
}

const EnvShape& EnvScreen::getShape() const {
  return this->shape;
}

float EnvScreen::getSpan() const {
  return this->span;
}

/**
 * Отпущенный экран сразу подстраивает масштаб под огибающую
 */
void EnvScreen::setFrozen(bool isFrozen) {
  this->isFrozen = isFrozen;

  if (!isFrozen) {
    this->setShape(this->shape);
  }
}

void EnvScreen::setHighlight(std::optional<ENV_HANDLE> handle) {
  if (handle != this->highlight) {
    this->highlight = handle;
    this->markDirty();
  }
}

std::optional<ENV_HANDLE> EnvScreen::getHighlight() const {
  return this->highlight;
}

Rml::Vector2f EnvScreen::toScreen(Rml::Vector2f point) {
  const float margin = MARGIN * getUnitScale(this);
  const Rml::Vector2f size = this->GetBox().GetSize(Rml::BoxArea::Border);
  const Rml::Vector2f local = point - this->GetAbsoluteOffset(Rml::BoxArea::Border);
  const Rml::Vector2f extent(std::max(size.x - 2.0f * margin, 1.0f), std::max(size.y - 2.0f * margin, 1.0f));

  return { (local.x - margin) / extent.x, 1.0f - (local.y - margin) / extent.y };
}

Rml::Vector2f EnvScreen::toWindow(Rml::Vector2f point) {
  const float margin = MARGIN * getUnitScale(this);
  const Rml::Vector2f size = this->GetBox().GetSize(Rml::BoxArea::Border);
  const Rml::Vector2f extent(size.x - 2.0f * margin, size.y - 2.0f * margin);

  return this->GetAbsoluteOffset(Rml::BoxArea::Border) + Rml::Vector2f(margin + point.x * extent.x, margin + (1.0f - point.y) * extent.y);
}

Rml::Vector2f EnvScreen::findHandleInWindow(ENV_HANDLE handle) {
  return this->toWindow(getEnvHandlePoint(this->shape, this->span, handle));
}

std::vector<ENV_HANDLE> EnvScreen::findHandles(Rml::Vector2f point) {
  const float scale = getUnitScale(this);

  struct Hit {
    ENV_HANDLE handle;
    float x;
    float distance;
  };

  std::vector<Hit> hits;

  for (const ENV_HANDLE handle : ALL_HANDLES) {
    const Rml::Vector2f at = getEnvHandlePoint(this->shape, this->span, handle);
    const float distance = (this->toWindow(at) - point).Magnitude();

    if (distance <= HIT_RADIUS * scale) {
      hits.push_back({ handle, at.x, distance });
    }
  }

  if (hits.empty()) {
    return {};
  }

  const float nearest = std::ranges::min_element(hits, {}, &Hit::distance)->distance;

  std::erase_if(hits, [&](const Hit& hit) {
    return hit.distance > nearest + SAME_PLACE * scale;
  });

  std::ranges::stable_sort(hits, {}, &Hit::x);

  std::vector<ENV_HANDLE> handles;

  for (const Hit& hit : hits) {
    handles.push_back(hit.handle);
  }

  return handles;
}

/**
 * Слои снизу вверх: участок Sustain, сетка времени, заливка под линией, свечение и линия, ручки изгиба, узлы.
 * Сетка идёт от начала огибающей и заново от начала отпускания: между ними Sustain без времени
 */
void EnvScreen::build(MeshBuilder& builder, Rml::Vector2f size, float scale) {
  const float margin = MARGIN * scale;
  const Rml::Vector2f extent(size.x - 2.0f * margin, size.y - 2.0f * margin);
  const auto toPixel = [&](Rml::Vector2f point) {
    return Rml::Vector2f(margin + point.x * extent.x, margin + (1.0f - point.y) * extent.y);
  };

  const float sustainStart = getEnvHandlePoint(this->shape, this->span, ENV_HANDLE::DECAY).x;
  const float releaseStart = getEnvReleaseStart(this->shape, this->span);

  builder.addRectangle({ toPixel({ sustainStart, 0.0f }).x, 0.0f }, { toPixel({ releaseStart, 0.0f }).x, size.y }, SUSTAIN_COLOR);

  const float gridStep = toX(getEnvGridStep(this->shape, this->span), this->span);

  const auto addGridLine = [&](float x) {
    const float pixel = std::round(toPixel({ x, 0.0f }).x) + 0.5f;
    const Rml::Vector2f line[2] = { { pixel, 0.0f }, { pixel, size.y } };

    builder.addLine(line, scale, GRID_COLOR);
  };

  for (float x = 0.0f; x <= sustainStart + 1e-4f; x += gridStep) {
    addGridLine(x);
  }

  for (float x = releaseStart; x <= 1.0f + margin / extent.x; x += gridStep) {
    addGridLine(x);
  }

  std::vector<Rml::Vector2f> points;

  for (const Rml::Vector2f point : traceEnv(this->shape, this->span, STEPS)) {
    points.push_back(toPixel(point));
  }

  const float bottom = toPixel({ 0.0f, 0.0f }).y;
  const std::array<Rml::Colourb, 4> quadColors = { FILL_COLOR, FILL_COLOR, FILL_EDGE_COLOR, FILL_EDGE_COLOR };

  for (size_t index = 0; index + 1 < points.size(); index++) {
    const Rml::Vector2f from = points[index];
    const Rml::Vector2f to = points[index + 1];

    if (to.x - from.x <= 0.0f) {
      continue;
    }

    const std::array<Rml::Vector2f, 4> quad = { from, to, Rml::Vector2f(to.x, bottom), Rml::Vector2f(from.x, bottom) };

    builder.addConvexPolygon(quad, quadColors);
  }

  builder.addLine(points, 5.0f * scale, GLOW_COLOR);
  builder.addLine(points, 1.6f * scale, LINE_COLOR);

  for (const ENV_HANDLE handle : ALL_HANDLES) {
    const bool isLit = this->highlight == handle;
    const bool isCurve = isEnvCurveHandle(handle);
    const float radius = (isLit ? HIGHLIGHT_RADIUS : isCurve ? CURVE_RADIUS : NODE_RADIUS) * scale;
    const Rml::Vector2f center = toPixel(getEnvHandlePoint(this->shape, this->span, handle));

    if (isLit) {
      builder.addRing({ .center = center, .outerRadius = radius + 3.0f * scale, .feather = 3.0f * scale, .steps = 24 }, single(HALO_COLOR), single(HALO_COLOR));
    }

    // Ручка изгиба — кольцо, узел — точка: так их не спутать
    const float inner = isCurve && !isLit ? radius - 1.2f * scale : 0.0f;
    const Rml::Colourb color = isLit ? HIGHLIGHT_COLOR : isCurve ? CURVE_COLOR : NODE_COLOR;

    builder.addRing({ .center = center, .innerRadius = inner, .outerRadius = radius, .steps = 24 }, single(color), single(color));
  }
}
