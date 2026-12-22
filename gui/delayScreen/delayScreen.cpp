#include "./delayScreen.h"

#include <algorithm>
#include <array>
#include <cmath>

#include "../meshBuilder/meshBuilder.h"

bool DelayScreen::setShape(DelayShape next) {
  if (this->shape == next) {
    return false;
  }
  // Держим масштаб, пока на экране помещаются от 3 до 10 длинных интервалов.
  // За границей сдвигаем шкалу ровно настолько, чтобы вернуться в этот диапазон.
  const float period = std::max(next.left, next.right);
  this->windowSeconds = this->windowSeconds > 0
    ? std::clamp(this->windowSeconds, period * 3.25f, period * 10.25f)
    : period * 4.5f;
  this->shape = next;
  this->markDirty();
  return true;
}

float DelayScreen::getWindowSeconds() const {
  return this->windowSeconds;
}

void DelayScreen::build(MeshBuilder& builder, Rml::Vector2f size, float scale) {
  if (this->windowSeconds <= 0 || size.x <= 0 || size.y <= 0) {
    return;
  }

  const float middle = size.y / 2;
  const float pixel = std::max(1.0f, scale);
  const float left = size.x * this->shape.left / this->windowSeconds;
  const float right = size.x * this->shape.right / this->windowSeconds;

  const auto drawGrid = [&](float interval, float top, float bottom) {
    if (interval <= 0) {
      return;
    }
    // При большой разнице времён оставляем каждое N-е деление короткой дорожки.
    const float stride = std::max(1.0f, std::ceil(6 * pixel / interval));
    const float spacing = interval * stride;
    for (float x = spacing; x < size.x; x += spacing) {
      const float edge = std::round(x);
      if (edge < size.x) {
        builder.addRectangle({ edge, top }, { std::min(edge + pixel, size.x), bottom }, { 154, 128, 207, 48 });
      }
    }
  };
  drawGrid(left, 0, middle);
  drawGrid(right, middle, size.y);
  builder.addRectangle({ 0, middle }, { size.x, middle + pixel }, { 185, 157, 241, 85 });

  // Общая ось времени. В Ping-Pong первое эхо слева, второе через Time R справа.
  for (bool lower : { false, true }) {
    const float interval = lower ? right : left;
    const float step = this->shape.pingPong ? left + right : interval;
    const float start = lower && this->shape.pingPong ? step : interval;
    const float gain = this->shape.feedback;
    const float decay = this->shape.pingPong ? gain * gain : gain;
    const float glow = std::min(std::max(step * 0.85f, pixel), 6 * scale);
    const float core = std::min(glow, 2.2f * scale);
    const float bottom = (lower ? size.y : middle) - 3 * scale;
    float level = lower && this->shape.pingPong ? gain : 1.0f;
    const float count = std::max(1.0f, std::ceil(pixel / step));
    const float multiplier = count == 1 ? decay : std::pow(decay, count);
    // Если несколько повторов попадают в один пиксель, рисуем самый высокий.
    for (float x = start; x < size.x && level > 0.001f;) {
      const float top = bottom - std::max(pixel, level * (middle - 6 * scale));
      const std::array line = { Rml::Vector2f(x, top), Rml::Vector2f(x, bottom) };
      builder.addLine(line, glow, { 158, 76, 255, 75 });
      builder.addLine(line, core, { 206, 160, 255, 255 });
      x += count * step;
      level *= multiplier;
    }
  }
}
