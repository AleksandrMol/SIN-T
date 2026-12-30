#include "./roomReflections.h"
#include "./roomTaps.h"

#include <algorithm>
#include <cmath>
#include <numbers>

#include "../moduleProcessor/moduleProcessor.h"

RoomReflections::RoomReflections(float sampleRate)
  : history((unsigned)std::ceil(.6f * sampleRate) + 1), rate(sampleRate),
    duration(std::max(1u, (unsigned)std::lround(.01f * sampleRate))),
    release(std::exp(-1.f / (.065f * sampleRate))) {}

void RoomReflections::reset() {
  cursor = valid = remaining = transition = 0;
  low = {};
  meters = {};
  first = true;
}

void RoomReflections::configure(const Hall::Settings& settings, float lateFraction) {
  // При непрерывной автоматизации берём последнюю цель после текущего перехода.
  if (!transition && (first || lastSize != settings.size || lastPreDelay != settings.preDelayMs)) {
    lastSize = settings.size;
    lastPreDelay = settings.preDelayMs;
    const auto pre = std::lround(lastPreDelay * rate / 1000);
    for (unsigned i = 0; i < target.size(); ++i) {
      target[i] = pre + std::max(1L, std::lround(RoomTaps::reflections[i].ms * lastSize * rate / 1000));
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
    const auto& tap = RoomTaps::reflections[i];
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

void RoomReflections::Meter::update(float level, float release, float step) {
  peak = std::max(level, peak * release);
  if (peak < 1e-5f) peak = sweep = 0;
  else sweep = std::min(1.f, sweep + step);
}

void RoomReflections::mix(const AudioBuffer& input, AudioBuffer& late, unsigned frames, bool measure) {
  if (!measure) meters = {};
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

    if (measure) {
      meters.early.update((1 - balance) * std::max(std::abs(early.left), std::abs(early.right)),
                          release, 1.f / (.12f * rate));
      meters.late.update(balance * std::max(std::abs(late.left[i]), std::abs(late.right[i])),
                         release, 1.f / (.45f * rate));
    }
    if (balance < 1) {
      late.left[i] = (1 - balance) * early.left + balance * late.left[i];
      late.right[i] = (1 - balance) * early.right + balance * late.right[i];
    }
    balance += std::clamp(targetBalance - balance, -step, step);
  }
}
