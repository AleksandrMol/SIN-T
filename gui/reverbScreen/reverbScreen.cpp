#include "./reverbScreen.h"

#include <algorithm>
#include <array>
#include <cmath>

#include "../../engine/reverb/roomTaps.h"
#include "../meshBuilder/meshBuilder.h"

namespace {
  // Раздвигаем близкие отражения, сохраняя порядок и различия интервалов.
  constexpr auto positions = [] {
    const auto& taps = RoomTaps::reflections;
    std::array<float, taps.size()> result{};
    for (unsigned i = 0; i < taps.size(); ++i) {
      const auto rank = std::ranges::count_if(taps, [&](auto other) { return other.ms < taps[i].ms; });
      result[i] = std::lerp(taps[i].ms / taps.back().ms, (rank + .5f) / taps.size(), .55f);
    }
    return result;
  }();

  // Устойчивый рисунок отражений при повороте ручек и смене масштаба.
  float variation(unsigned index) {
    unsigned value = (index + 1) * 2654435761u;
    value ^= value >> 16;
    value *= 2246822519u;
    return (value >> 16) / 65535.0f;
  }

  float tail(float t) {
    return (1 - t) * (1 - t) * (1 - 0.55f * t);
  }
}

bool ReverbScreen::setActivity(ReverbActivity next) {
  if (this->activity == next) return false;
  this->activity = next;
  this->markDirty();
  return true;
}

void ReverbScreen::refresh(const ModuleInstance& module) {
  const auto read = [&](const char* key) {
    const auto& parameter = *findByKey(module.descriptor->parameters, key);
    return toNormalized(parameter, module.parameters.at(key));
  };
  const bool room = module.parameters.at("type") == 1;
  const ReverbShape next{ read("preDelay"), read("attack"), read("decay"),
                          read("size"), read("diffusion"), read("damping"),
                          room, room ? read("erBalance") : 1.f };
  if (this->shape != next) {
    this->shape = next;
    this->markDirty();
  }
}

void ReverbScreen::build(MeshBuilder& builder, Rml::Vector2f size, float scale) {
  const float pad = 6 * scale;
  const float width = size.x - 2 * pad;
  const float fullHeight = size.y - 2 * pad;
  if (width <= 0 || fullHeight <= 0) return;

  const float base = pad + fullHeight;
  const float height = fullHeight * this->shape.balance;
  const float pixel = std::max(1.0f, scale);
  const float start = pad + this->shape.lateStart() * width;
  const float peak = pad + this->shape.peak() * width;
  const float end = pad + this->shape.end() * width;
  const auto envelope = [&](float x) {
    if (x < peak) {
      const float t = (x - start) / (peak - start);
      return t * t * (3 - 2 * t);
    }
    return tail((x - peak) / (end - peak));
  };

  for (int i = 1; i < 10; ++i) {
    const float x = std::round(pad + i * width / 10);
    builder.addRectangle({ x, pad }, { x + pixel, base }, { 90, 193, 224, 22 });
  }
  for (int i = 1; i <= 4; ++i) {
    const float y = std::round(pad + i * fullHeight / 4);
    builder.addRectangle({ pad, y }, { pad + width, y + pixel }, { 90, 193, 224, 28 });
  }

  if (this->shape.balance < 1) {
    const auto& taps = RoomTaps::reflections;
    const float left = pad + width * this->shape.start();
    const float span = width * this->shape.earlyWidth();
    for (unsigned i = 0; i < taps.size(); ++i) {
      const auto& tap = taps[i];
      const float gain = i < 4 ? 1.f : this->shape.diffusion;
      if (gain == 0) continue;
      const float position = positions[i];
      const float x = left + position * (span - 4 * scale);
      const float amplitude = std::max(std::abs(tap.left), std::abs(tap.right)) / .275f;
      const float y = base - fullHeight * (1 - this->shape.balance) * gain * amplitude;
      const float light = this->activity.earlyLight *
        std::clamp((1.2f * this->activity.earlySweep - position) / .2f, 0.f, 1.f);
      const float radius = std::max(.75f, .8f * scale);
      builder.addRectangle({ x - 3 * radius, y }, { x + 3 * radius, base },
                           { 76, 216, 255, static_cast<Rml::byte>(24 + 110 * light) });
      builder.addRectangle({ x - radius, y }, { x + radius, base },
                           { 205, 246, 255, static_cast<Rml::byte>(165 + 90 * light) });
      builder.addRectangle({ x - radius, y }, { x + radius, std::min(y + 2 * pixel, base) },
                           { 245, 255, 255 });
    }
  }
  if (height <= 0) return;

  // Отдельные точки начала и вершины сохраняют вертикальный фронт при Attack = 0.
  std::vector<Rml::Vector2f> curve;
  curve.reserve(90);
  curve.push_back({ start, base });
  if (peak > start) {
    for (int i = 1; i < 16; ++i) {
      const float x = std::lerp(start, peak, i / 16.0f);
      curve.push_back({ x, base - height * envelope(x) });
    }
  }
  for (int i = 0; i <= 72; ++i) {
    const float t = i / 72.0f;
    curve.push_back({ std::lerp(peak, end, t), base - height * tail(t) });
  }
  const Rml::Colourb top(51, 206, 234, 84), bottom(25, 173, 220, 14);
  for (size_t i = 1; i < curve.size(); ++i) {
    const auto a = curve[i - 1], b = curve[i];
    if (a.x == b.x) continue;
    builder.addConvexPolygon(std::array{ a, b, Rml::Vector2f(b.x, base), Rml::Vector2f(a.x, base) },
                             std::array{ top, top, bottom, bottom });
  }

  const auto& live = this->activity;
  const float spacing = std::lerp(1.4f, 4.2f, this->shape.size) * scale;
  for (unsigned i = 0; i < 256; ++i) {
    const float x = start + (i + 0.5f) * spacing;
    if (x + pixel > end) break;
    if (i % 3 && variation(2 * i) > this->shape.diffusion) continue;
    const float age = std::max(0.0f, (x - peak) / (end - peak));
    const float brightness = std::exp(-age * std::lerp(5.0f, 0.3f, this->shape.damping));
    // Мягкий фронт подсветки. Сама огибающая остаётся неподвижной.
    const float position = (x - start) / (end - start);
    const float light = live.light * std::clamp((1.15f * live.sweep - position) / .15f, 0.f, 1.f);
    const float motion = i % 2 ? live.motionA : live.motionB;
    const float amplitude = std::lerp(0.25f, 0.98f, variation(2 * i + 1));
    const float level = envelope(x) * std::clamp(amplitude + light * motion * .13f, .05f, 1.f);
    const float y = base - height * level;
    builder.addRectangle({ x, y }, { x + pixel, base },
                         { 106, 234, 255, static_cast<Rml::byte>(215 * brightness) });
    if (light > 0) {
      const float intensity = light * std::sqrt(brightness);
      builder.addRectangle({ x - pixel, y }, { x + 2 * pixel, base },
                           { 46, 218, 255, static_cast<Rml::byte>(78 * intensity) });
      builder.addRectangle({ x, y }, { x + pixel, base },
                           { 218, 255, 255, static_cast<Rml::byte>(250 * intensity) });
    }
  }
  builder.addLine(curve, 4 * scale, { 56, 205, 255, 54 });
  builder.addLine(curve, 1.4f * scale, { 133, 244, 255, 255 });
}
