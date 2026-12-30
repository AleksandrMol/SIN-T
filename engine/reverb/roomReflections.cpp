#include "./roomReflections.h"

#include <algorithm>
#include <cmath>
#include <numbers>

#include "../moduleProcessor/moduleProcessor.h"

namespace {
  struct Reflection {
    float ms, left, right;
  };

  // Времена при Size 100 %. Первая четвёрка слышна и при Diffusion 0.
  constexpr std::array<Reflection, 16> reflections{{
    { 4.3f,  .275f,  .075f }, { 6.7f,  .085f,  .245f },
    { 9.1f, -.195f, -.140f }, {13.6f,  .110f,  .192f },
    { 7.8f, -.151f, -.054f }, {11.3f,  .038f,  .159f },
    {15.9f,  .132f,  .067f }, {18.2f, -.074f, -.121f },
    {21.7f,  .100f,  .058f }, {23.1f, -.030f, -.107f },
    {26.4f, -.094f, -.039f }, {29.9f,  .053f,  .085f },
    {33.7f,  .074f,  .031f }, {38.3f, -.042f, -.065f },
    {43.1f, -.057f, -.024f }, {48.7f,  .017f,  .051f }
  }};
}

RoomReflections::RoomReflections(float sampleRate)
  : history((unsigned)std::ceil(.6f * sampleRate) + 1), rate(sampleRate),
    duration(std::max(1u, (unsigned)std::lround(.01f * sampleRate))) {}

void RoomReflections::reset() {
  cursor = valid = remaining = transition = 0;
  low = {};
  first = true;
}

void RoomReflections::configure(const Hall::Settings& settings, float lateFraction) {
  // При непрерывной автоматизации берём последнюю цель после текущего перехода.
  if (!transition && (first || lastSize != settings.size || lastPreDelay != settings.preDelayMs)) {
    lastSize = settings.size;
    lastPreDelay = settings.preDelayMs;
    const auto pre = std::lround(lastPreDelay * rate / 1000);
    for (unsigned i = 0; i < target.size(); ++i) {
      target[i] = pre + std::max(1L, std::lround(reflections[i].ms * lastSize * rate / 1000));
    }
    if (first) current = target;
    if (current != target) transition = duration;
  }
  if (first || lastDamping != settings.dampingHz) {
    lastDamping = settings.dampingHz;
    pole = std::exp(-2 * std::numbers::pi_v<float> * lastDamping / rate);
  }
  diffusion = settings.diffusion;
  targetBalance = lateFraction;
  if (first) balance = lateFraction;
  first = false;
}

RoomReflections::Frame RoomReflections::read(const Offsets& taps) const {
  Frame result;
  for (unsigned i = 0; i < taps.size(); ++i) {
    const unsigned delay = taps[i];
    if (delay > valid) continue;
    const auto& sample = history[(cursor < delay ? history.size() : 0) + cursor - delay];
    const auto& tap = reflections[i];
    // Дальняя стена отражает часть сигнала противоположного канала.
    const float gain = i < 4 ? 1.f : diffusion;
    result.left += gain * tap.left * (.75f * sample.left + .25f * sample.right);
    result.right += gain * tap.right * (.75f * sample.right + .25f * sample.left);
  }
  return result;
}

bool RoomReflections::hasTail(bool lateTail) const {
  return ((balance < 1 || targetBalance < 1) && remaining) ||
    ((balance > 0 || targetBalance > 0) && lateTail);
}

void RoomReflections::mix(const AudioBuffer& input, AudioBuffer& late, unsigned frames) {
  const float step = 1.f / duration;
  for (unsigned i = 0; i < frames; ++i) {
    Frame early;
    if (remaining && balance < 1) {
      early = read(current);
      if (transition) {
        const auto next = read(target);
        const float t = float(duration - transition) / duration;
        early.left += t * (next.left - early.left);
        early.right += t * (next.right - early.right);
      }
    }
    if (transition && !--transition) current = target;

    low.left = input.left[i] + pole * (low.left - input.left[i]);
    low.right = input.right[i] + pole * (low.right - input.right[i]);
    if (std::max(std::abs(low.left), std::abs(low.right)) < 1e-20f) low = {};
    history[cursor] = low;
    if (++cursor == history.size()) cursor = 0;
    if (valid < history.size()) ++valid;
    // Запас на максимальный Pre-Delay, Size и выходной ресэмплер.
    if (remaining) --remaining;
    if (std::max(std::abs(low.left), std::abs(low.right)) > 1e-6f)
      remaining = history.size() + 64;

    if (balance < 1) {
      late.left[i] = (1 - balance) * early.left + balance * late.left[i];
      late.right[i] = (1 - balance) * early.right + balance * late.right[i];
    }
    balance += std::clamp(targetBalance - balance, -step, step);
  }
}
