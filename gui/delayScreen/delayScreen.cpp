#include "./delayScreen.h"

#include <algorithm>
#include <cmath>

#include "../meshBuilder/meshBuilder.h"

bool DelayScreen::setShape(DelayShape next) {
  if (this->shape == next) {
    return false;
  }
  this->shape = next;
  this->markDirty();
  return true;
}

void DelayScreen::build(MeshBuilder& builder, Rml::Vector2f size, float scale) {
  const float period = std::max(this->shape.left, this->shape.right);
  if (period <= 0 || size.x <= 0 || size.y <= 0) {
    return;
  }

  const float middle = size.y / 2;
  // Шаг сетки округляем вверх до степени двойки. Между сменами масштаба
  // при движении общего Time меняется и расстояние между столбцами.
  const float gridSeconds = std::exp2(std::ceil(std::log2(period)));
  const float unit = size.x / 4.5f;
  const float pixel = std::max(1.0f, scale);
  for (int i = 1; i <= 8; ++i) {
    const float x = std::round(i * unit / 2);
    builder.addRectangle({ x, 0 }, { x + pixel, size.y }, { 154, 128, 207, 32 });
  }
  builder.addRectangle({ 0, middle }, { size.x, middle + pixel }, { 185, 157, 241, 85 });

  // Общая ось времени. В Ping-Pong первое эхо слева, второе через Time R справа.
  const float left = unit * this->shape.left / gridSeconds;
  const float right = unit * this->shape.right / gridSeconds;
  for (bool lower : { false, true }) {
    const float interval = lower ? right : left;
    const float step = this->shape.pingPong ? left + right : interval;
    const float start = lower && this->shape.pingPong ? step : interval;
    const float gain = this->shape.feedback;
    const float decay = this->shape.pingPong ? gain * gain : gain;
    const float width = std::clamp(step * 0.45f, pixel, 5 * pixel);
    const float bottom = (lower ? size.y : middle) - 3 * scale;
    float level = lower && this->shape.pingPong ? gain : 1.0f;
    const float count = std::max(1.0f, std::ceil(pixel / step));
    const float multiplier = count == 1 ? decay : std::pow(decay, count);
    // Если несколько повторов попадают в один пиксель, рисуем самый высокий.
    for (float x = start; x < size.x && level > 0.001f;) {
      const float top = bottom - std::max(pixel, level * (middle - 6 * scale));
      const float end = std::min(size.x, x + width);
      builder.addRectangle({ x, top }, { end, bottom }, { 165, 104, 247, 215 });
      builder.addRectangle({ x, top }, { end, top + pixel }, { 232, 209, 255, 255 });
      x += count * step;
      level *= multiplier;
    }
  }
}
