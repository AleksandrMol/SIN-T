#include "hall.h"

#include <algorithm>
#include <cmath>
#include <numbers>

namespace {
  constexpr float tau = 2 * std::numbers::pi_v<float>;

  /** Три слоя попарных вращений сохраняют энергию восьми каналов. */
  void mix(std::array<float, 8>& bus, float a, float b) {
    for (unsigned bit : {1u, 2u, 4u}) {
      for (unsigned i = 0; i < 8; ++i) {
        if (i & bit) continue;
        const float x = bus[i], y = bus[i + bit];
        bus[i] = a * x + b * y;
        bus[i + bit] = b * x - a * y;
      }
    }
  }
}

float Hall::Line::push(float value) {
  if (this->data.empty()) return value;
  const float previous = this->data[this->cursor];
  this->data[this->cursor] = value;
  if (++this->cursor == this->data.size()) this->cursor = 0;
  return previous;
}

float Hall::Line::read(float frames) const {
  const auto whole = static_cast<std::size_t>(frames);
  auto index = this->cursor + this->data.size() - whole;
  if (index >= this->data.size()) index -= this->data.size();
  const auto older = index ? index - 1 : this->data.size() - 1;
  return std::lerp(this->data[index], this->data[older], frames - whole);
}

Hall::Hall(float sampleRate, Settings s) {
  const float ms = sampleRate / 1000;
  for (auto& line : this->input)
    line.data.resize(std::lround(ms * std::clamp(s.preDelayMs, 0.f, 500.f)));

  // Разные интервалы на каждой ступени размывают фронт импульса.
  constexpr float taps[4][8] = {
    {0.01f, .52f, .21f, .78f, .39f, .96f, .62f, .14f},
    {.67f, .03f, .94f, .32f, .13f, .48f, .81f, .55f},
    {.23f, .91f, .05f, .57f, .74f, .36f, .46f, .16f},
    {.88f, .43f, .66f, .02f, .29f, .59f, .11f, .77f}
  };
  const float spread = ms * std::clamp(s.attackMs, 0.f, 300.f) / 15;
  for (unsigned j = 0; j < 4; ++j)
    for (unsigned i = 0; i < 8; ++i)
      this->scatter[j][i].data.resize(std::lround(spread * (1 << j) * taps[j][i]));

  const float angle = std::clamp(s.diffusion, 0.f, 1.f) * tau / 8;
  this->direct = std::cos(angle);
  this->cross = std::sin(angle);
  this->pole = std::exp(-tau * std::clamp(s.dampingHz, 500.f, 20000.f) / sampleRate);
  this->depth = ms * std::clamp(s.modDepthMs, 0.f, 2.f);
  constexpr Bus times{31.13f, 37.71f, 41.17f, 47.83f, 53.41f, 59.93f, 67.19f, 73.79f};
  for (unsigned i = 0; i < 8; ++i) {
    const float frames = ms * times[i] * std::clamp(s.size, .4f, 1.5f);
    this->lengths[i] = frames;
    this->tank[i].data.resize(std::ceil(frames + this->depth) + 2);
    // За Decay каждая линия теряет 60 дБ на низких частотах.
    this->gain[i] = std::pow(.001f, frames / (sampleRate * std::clamp(s.decaySeconds, .2f, 30.f)));
    this->phase[i] = tau * i / 8;
    this->speed[i] = tau * s.modRateHz * (.71f + .083f * i) / sampleRate;
  }
}

std::array<float, 2> Hall::process(float left, float right) {
  const float l = this->input[0].push(left);
  const float r = this->input[1].push(right);
  Bus send{l, r, -r, l, -l, r, l, -r};
  for (auto& stage : this->scatter) {
    for (unsigned i = 0; i < 8; ++i) send[i] = stage[i].push(send[i]);
    mix(send, this->direct, this->cross);
  }

  Bus feedback;
  for (unsigned i = 0; i < 8; ++i) {
    const float delay = this->lengths[i] + this->depth * std::sin(this->phase[i]);
    this->phase[i] += this->speed[i];
    if (this->phase[i] >= tau) this->phase[i] -= tau;
    const float tap = this->tank[i].read(delay);
    this->low[i] = std::lerp(tap, this->low[i], this->pole);
    feedback[i] = this->low[i] * this->gain[i];
  }
  mix(feedback, .70710678f, .70710678f);
  for (unsigned i = 0; i < 8; ++i)
    this->tank[i].push(send[i] + feedback[i]);

  const auto& y = this->low;
  return {.18f * (y[0] - y[2] + y[5] + y[7]), .18f * (y[1] + y[3] - y[4] + y[6])};
}
