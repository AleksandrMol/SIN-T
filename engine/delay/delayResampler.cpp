#include "./delayResampler.h"

#include <algorithm>
#include <cmath>
#include <numbers>

// Нормированные фазы оконного sinc. Таблица зависит только от отношения частот.
// Все экземпляры одного графа готовятся на главном потоке и делят таблицу.
struct DelayResampler::Kernel {
  static constexpr size_t PHASES = 512;
  double step;
  size_t taps;
  std::vector<float> coefficients;

  Kernel(double spacing, bool input)
    : step(spacing), taps((size_t)std::ceil((LATENCY + 1) / spacing) + 1), coefficients((PHASES + 1) * taps) {
    constexpr double cutoff = 0.90;
    for (size_t phase = 0; phase <= PHASES; ++phase) {
      const double fraction = (double)phase / PHASES;
      const double center = input ? RADIUS + fraction : RADIUS - fraction;
      float* weights = coefficients.data() + phase * taps;
      double sum = 0;
      for (size_t i = 0; i < taps; ++i) {
        const double x = std::numbers::pi * (i * step - center);
        const double angle = x / RADIUS;
        if (std::abs(angle) > std::numbers::pi) {
          continue;
        }
        const double window = 0.42 + 0.5 * std::cos(angle) + 0.08 * std::cos(2 * angle);
        weights[i] = (float)(window * (x == 0 ? cutoff : std::sin(cutoff * x) / x));
        sum += weights[i];
      }
      for (size_t i = 0; i < taps; ++i) {
        weights[i] /= (float)sum;
      }
    }
  }
};

void DelayResampler::prepare(double hostRate, double internalRate) {
  host = hostRate;
  rate = internalRate;
  static thread_local std::weak_ptr<const Kernel> lastInput;
  static const auto outputKernel = std::make_shared<Kernel>(1, false);
  auto inputKernel = lastInput.lock();
  if (!inputKernel || inputKernel->step != rate / host) {
    inputKernel = std::make_shared<Kernel>(rate / host, true);
    lastInput = inputKernel;
  }
  input.kernel = inputKernel;
  output.kernel = outputKernel;
  // Две копии кольца дают непрерывное окно при любом положении записи.
  input.frames.resize(2 * input.kernel->taps);
  output.frames.resize(2 * output.kernel->taps);
  reset();
}

void DelayResampler::reset() {
  phase = host - rate;
  for (auto history : { &input, &output }) {
    history->next = history->remaining = 0;
    std::ranges::fill(history->frames, DelayFrame{});
  }
}

void DelayResampler::History::push(DelayFrame frame) {
  // Отсчитываем полное окно от последнего ненулевого кадра. Фаза идёт
  // и при пустой истории, поэтому первый новый импульс остаётся на месте.
  if (frame.left != 0 || frame.right != 0) {
    remaining = kernel->taps;
  } else {
    if (!remaining) return;
    --remaining;
  }
  if (next == 0) {
    next = kernel->taps;
  }
  --next;
  frames[next] = frames[next + kernel->taps] = frame;
}

namespace {
  inline DelayFrame convolve(const DelayFrame* samples, const float* weights, size_t count) {
    // Четыре независимые суммы в прежнем порядке. Явные индексы позволяют
    // держать их в регистрах и умножать сразу несколько стереопар.
    DelayFrame partial[4]{};
    const auto accumulate = [](DelayFrame& pair, DelayFrame sample, float weight) {
      pair.left += sample.left * weight;
      pair.right += sample.right * weight;
    };
    size_t i = 0;
    for (; i + 4 <= count; i += 4) {
      accumulate(partial[0], samples[i], weights[i]);
      accumulate(partial[1], samples[i + 1], weights[i + 1]);
      accumulate(partial[2], samples[i + 2], weights[i + 2]);
      accumulate(partial[3], samples[i + 3], weights[i + 3]);
    }
    DelayFrame sum;
    for (const auto& pair : partial) {
      sum.left += pair.left;
      sum.right += pair.right;
    }
    for (; i < count; ++i) {
      accumulate(sum, samples[i], weights[i]);
    }
    return sum;
  }
}

DelayFrame DelayResampler::History::interpolate(double fraction) const {
  if (!remaining) return {};
  const unsigned phaseIndex = (unsigned)(fraction * Kernel::PHASES + 0.5);
  const float* weights = kernel->coefficients.data() + phaseIndex * kernel->taps;
  const DelayFrame* samples = frames.data() + next;
  // У выходного ядра шаг равен единице, длина известна при компиляции.
  constexpr size_t outputTaps = LATENCY + 2;
  if (kernel->taps == outputTaps) return convolve(samples, weights, outputTaps);
  return convolve(samples, weights, kernel->taps);
}

bool DelayResampler::pushInput(DelayFrame frame) {
  input.push(frame);
  phase += rate;
  if (phase < host) {
    return false;
  }
  phase -= host;
  return true;
}

DelayFrame DelayResampler::readInput() const {
  return input.interpolate(phase / host);
}

void DelayResampler::pushOutput(DelayFrame frame) {
  output.push(frame);
}

DelayFrame DelayResampler::readOutput(double fraction) const {
  return output.interpolate(fraction);
}
