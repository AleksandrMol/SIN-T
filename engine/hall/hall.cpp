#include "hall.h"
#include "../moduleProcessor/moduleProcessor.h"

#include <algorithm>
#include <cmath>
#include <numbers>

namespace {
  constexpr float tau = 2 * std::numbers::pi_v<float>;

  /** Три слоя попарных вращений сохраняют энергию восьми каналов. */
  void mix(std::array<float, 8>& bus, float a, float b) {
    const auto rotate = [&](unsigned i, unsigned j) {
      const float x = bus[i], y = bus[j];
      bus[i] = a * x + b * y;
      bus[j] = b * x - a * y;
    };
    for (unsigned i = 0; i < 8; i += 2) rotate(i, i + 1);
    for (unsigned i : {0u, 1u, 4u, 5u}) rotate(i, i + 2);
    for (unsigned i = 0; i < 4; ++i) rotate(i, i + 4);
  }

  // Разные интервалы на каждой ступени размывают фронт импульса.
  constexpr float taps[4][8] = {
    {0.01f, .52f, .21f, .78f, .39f, .96f, .62f, .14f},
    {.67f, .03f, .94f, .32f, .13f, .48f, .81f, .55f},
    {.23f, .91f, .05f, .57f, .74f, .36f, .46f, .16f},
    {.88f, .43f, .66f, .02f, .29f, .59f, .11f, .77f}
  };
  constexpr std::array<float, 8> times{31.13f, 37.71f, 41.17f, 47.83f, 53.41f, 59.93f, 67.19f, 73.79f};
  constexpr unsigned interval = 32;
}

void Hall::Line::write(float value) {
  this->data[this->cursor] = value;
  if (++this->cursor == this->data.size()) this->cursor = 0;
  if (this->valid < this->data.size()) ++this->valid;
}

float Hall::Line::tap(unsigned offset, float current) const {
  if (!offset) return current;
  if (offset > this->valid) return 0;
  return this->data[(this->cursor < offset ? this->data.size() : 0) + this->cursor - offset];
}

float Hall::Line::push(float value, float blend) {
  float result = this->tap(this->delay, value);
  if (this->delay != this->target)
    result += blend * (this->tap(this->target, value) - result);
  this->write(value);
  return result;
}

float Hall::Line::read(float frames) const {
  const auto whole = static_cast<unsigned>(frames);
  const float recent = this->tap(whole, 0);
  return recent + (frames - whole) * (this->tap(whole + 1, 0) - recent);
}

Hall::Hall(float sampleRate, Settings s)
  : rate(sampleRate), duration(std::max(1u, unsigned(sampleRate * .01f))) {
  const float ms = sampleRate / 1000;
  for (auto& line : this->input) line.data.resize(std::ceil(ms * 500) + 1);
  // При автоматизации Attack доступна вся история. На каждой ступени
  // достаточно дождаться опустошения самой длинной из параллельных линий.
  for (unsigned j = 0; j < 4; ++j) {
    std::size_t longest = 0;
    for (unsigned i = 0; i < 8; ++i) {
      auto& line = this->scatter[j][i];
      const auto history = std::size_t(std::ceil(ms * 20 * (1 << j) * taps[j][i])) + 1;
      line.data.resize(history + MAX_CHUNK_FRAMES);
      longest = std::max(longest, history);
    }
    this->scatterHistory += longest;
  }
  for (unsigned i = 0; i < 8; ++i)
    this->tank[i].data.resize(std::ceil(ms * (times[i] * 2.f + 2)) + 2);
  this->reset();
  this->configure(s);
}

void Hall::reset() {
  // История становится недоступной сразу, обнуление больших буферов не требуется.
  for (auto& line : this->input) line.valid = 0;
  for (auto& stage : this->scatter)
    for (auto& line : stage) line.valid = 0;
  for (unsigned i = 0; i < 8; ++i) {
    this->tank[i].valid = 0;
    this->phase[i] = tau * i / 8;
  }
  this->inputRemaining = this->scatterRemaining = 0;
  this->low = {};
  this->remaining = this->position = this->modulationFrame = 0;
  this->initialized = false;
}

void Hall::configure(Settings s) {
  if (this->initialized && s == this->settings) return;
  const float ms = this->rate / 1000;
  const float size = std::clamp(s.size, .2f, 2.f);
  // Пока звучат две позиции, последняя цель ждёт завершения перехода.
  if (!this->position) {
    const bool move = this->initialized && (s.attackMs != this->settings.attackMs ||
      s.preDelayMs != this->settings.preDelayMs || s.size != this->settings.size);
    for (auto& line : this->input) {
      line.target = std::lround(ms * std::clamp(s.preDelayMs, 0.f, 500.f));
      if (!move) line.delay = line.target;
    }
    const float spread = ms * std::clamp(s.attackMs, 0.f, 300.f) / 15;
    for (unsigned j = 0; j < 4; ++j) {
      for (unsigned i = 0; i < 8; ++i) {
        auto& line = this->scatter[j][i];
        line.target = std::lround(spread * (1 << j) * taps[j][i]);
        if (!move) line.delay = line.target;
      }
    }
    for (unsigned i = 0; i < 8; ++i)
      this->targetLengths[i] = ms * times[i] * size;
    if (move) this->position = 1;
    else this->lengths = this->targetLengths;
  } else {
    s.attackMs = this->settings.attackMs;
    s.preDelayMs = this->settings.preDelayMs;
    s.size = this->settings.size;
  }
  const float angle = std::clamp(s.diffusion, 0.f, 1.f) * tau / 8;
  this->direct = std::cos(angle);
  this->cross = std::sin(angle);
  this->pole = std::exp(-tau * std::clamp(s.dampingHz, 500.f, 20000.f) / this->rate);
  this->depth = ms * std::clamp(s.modDepthMs, 0.f, 2.f);
  for (unsigned i = 0; i < 8; ++i) {
    this->gain[i] = std::pow(.001f, this->targetLengths[i] /
      (this->rate * std::clamp(s.decaySeconds, .2f, 30.f)));
    this->speed[i] = tau * s.modRateHz * (.71f + .083f * i) / this->rate;
    if (!this->initialized) this->modulation[i] = this->depth * std::sin(this->phase[i]);
  }
  this->settings = s;
  this->initialized = true;
}

void Hall::updateModulation() {
  for (unsigned i = 0; i < 8; ++i) {
    this->phase[i] += interval * this->speed[i];
    if (this->phase[i] >= tau) this->phase[i] -= tau;
    const float target = this->depth * std::sin(this->phase[i]);
    this->step[i] = (target - this->modulation[i]) / interval;
  }
  this->modulationFrame = interval;
}

/** Пропускаем только пустые линии. Петля, модуляция и переходы продолжают идти. */
Hall::Bus Hall::prepareSend(float left, float right, float blend) {
  if (left != 0 || right != 0) this->inputRemaining = this->input[0].data.size() + 1;
  float l = 0, r = 0;
  if (this->inputRemaining) {
    --this->inputRemaining;
    l = this->input[0].push(left, blend);
    r = this->input[1].push(right, blend);
  }

  if (l != 0 || r != 0) this->scatterRemaining = this->scatterHistory + 1;
  return {l, r, -r, l, -l, r, l, -r};
}

std::array<float, 2> Hall::process(float left, float right) {
  const float blend = float(this->position) / this->duration;
  Bus send = this->prepareSend(left, right, blend);
  if (!this->scatterRemaining) return this->processTank(left, right, {}, blend);
  --this->scatterRemaining;
  for (auto& stage : this->scatter) {
    for (unsigned i = 0; i < 8; ++i) send[i] = stage[i].push(send[i], blend);
    mix(send, this->direct, this->cross);
  }
  return this->processTank(left, right, send, blend);
}

std::array<float, 2> Hall::processTank(float left, float right, const Bus& send, float blend) {
  if (!this->modulationFrame) this->updateModulation();
  --this->modulationFrame;

  Bus feedback;
  float peak = 0;
  for (unsigned i = 0; i < 8; ++i) {
    const float offset = this->modulation[i];
    this->modulation[i] += this->step[i];
    float tap = this->tank[i].read(this->lengths[i] + offset);
    if (this->lengths[i] != this->targetLengths[i])
      tap += blend * (this->tank[i].read(this->targetLengths[i] + offset) - tap);
    this->low[i] = tap + (this->low[i] - tap) * this->pole;
    peak = std::max(peak, std::abs(this->low[i]));
    feedback[i] = this->low[i] * this->gain[i];
  }
  mix(feedback, .70710678f, .70710678f);
  for (unsigned i = 0; i < 8; ++i)
    this->tank[i].write(send[i] + feedback[i]);

  if (this->position && ++this->position > this->duration) {
    this->position = 0;
    for (auto& line : this->input) line.delay = line.target;
    for (auto& stage : this->scatter)
      for (auto& line : stage) line.delay = line.target;
    this->lengths = this->targetLengths;
  }
  this->updateTail(left, right, peak);
  const auto& y = this->low;
  return {.18f * (y[0] - y[2] + y[5] + y[7]), .18f * (y[1] + y[3] - y[4] + y[6])};
}

void Hall::updateTail(float left, float right, float peak) {
  // Максимум до первого отражения: 500 + 300 + 150 мс. Потом ждём полный оборот петли.
  if (this->remaining) --this->remaining;
  if (std::max(std::abs(left), std::abs(right)) > 1e-6f)
    this->remaining = unsigned(this->rate);
  else if (peak > 1e-5f)
    this->remaining = std::max(this->remaining, unsigned(.16f * this->rate));
}
