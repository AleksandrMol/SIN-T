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
    history->next = 0;
    std::ranges::fill(history->frames, DelayFrame{});
  }
}

void DelayResampler::History::push(DelayFrame frame) {
  if (next == 0) {
    next = kernel->taps;
  }
  --next;
  frames[next] = frames[next + kernel->taps] = frame;
}

DelayFrame DelayResampler::History::interpolate(double fraction) const {
  const size_t phaseIndex = (size_t)(fraction * Kernel::PHASES + 0.5);
  const float* weights = kernel->coefficients.data() + phaseIndex * kernel->taps;
  const DelayFrame* samples = frames.data() + next;
  // Независимые суммы дают компилятору возможность сворачивать несколько
  // стереопар параллельно без ослабления правил арифметики для всего DSP.
  DelayFrame partial[4]{};
  size_t i = 0;
  for (; i + 4 <= kernel->taps; i += 4) {
    for (size_t channel = 0; channel < 4; ++channel) {
      partial[channel].left += samples[i + channel].left * weights[i + channel];
      partial[channel].right += samples[i + channel].right * weights[i + channel];
    }
  }
  DelayFrame sum;
  for (const auto& pair : partial) {
    sum.left += pair.left;
    sum.right += pair.right;
  }
  for (; i < kernel->taps; ++i) {
    sum.left += samples[i].left * weights[i];
    sum.right += samples[i].right * weights[i];
  }
  return sum;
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
