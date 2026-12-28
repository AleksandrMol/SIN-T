#include "hall.h"
#include "../moduleProcessor/moduleProcessor.h"

#include <algorithm>
#include <cmath>
#include <cstring>

namespace {
  static_assert(MAX_CHUNK_FRAMES % 4 == 0);
  using Channels = std::array<std::array<float, MAX_CHUNK_FRAMES>, 8>;

  /** Для 8–16 кадров две копии постоянной длины покрывают весь отрезок.
   * В перекрытии повторно записываются те же значения. */
  void copyBlock(float* destination, const float* source, unsigned frames) {
    std::memcpy(destination, source, 8 * sizeof(float));
    std::memcpy(destination + (frames - 8), source + (frames - 8), 8 * sizeof(float));
  }

  /** Вращения в том же порядке, что у mix. Соседние кадры независимы. */
  void mixBlock(Channels& channels, float a, float b, unsigned frames) {
    for (unsigned base = 0; base < frames; base += 4) {
      const auto rotate = [&](unsigned i, unsigned j) {
        for (unsigned k = base; k < base + 4; ++k) {
          const float x = channels[i][k], y = channels[j][k];
          channels[i][k] = a * x + b * y;
          channels[j][k] = b * x - a * y;
        }
      };
      for (unsigned i = 0; i < 8; i += 2) rotate(i, i + 1);
      for (unsigned i : {0u, 1u, 4u, 5u}) rotate(i, i + 2);
      for (unsigned i = 0; i < 4; ++i) rotate(i, i + 4);
    }
  }
}

/** Запас в конце кольца позволяет сначала записать весь кусок даже при нулевой задержке. */
void Hall::Line::delayBlock(float* samples, unsigned frames) {
  const auto capacity = this->data.size();
  const auto start = this->cursor;
  if (frames <= 16 && this->valid >= this->delay && start + frames < capacity) {
    const auto offset = (start < this->delay ? capacity : 0) + start - this->delay;
    if (offset + frames <= capacity) {
      copyBlock(this->data.data() + start, samples, frames);
      copyBlock(samples, this->data.data() + offset, frames);
      this->cursor += frames;
      this->valid = std::min(capacity, this->valid + frames);
      return;
    }
  }

  const auto first = std::min<std::size_t>(frames, capacity - start);
  std::memcpy(this->data.data() + start, samples, first * sizeof(float));
  if (first < frames)
    std::memcpy(this->data.data(), samples + first, (frames - first) * sizeof(float));
  this->cursor = start + frames;
  if (this->cursor >= capacity) this->cursor -= capacity;

  const auto missing = this->delay > this->valid ? this->delay - this->valid : 0;
  this->valid = std::min(capacity, this->valid + frames);
  if (missing) {
    std::fill_n(samples, std::min<std::size_t>(frames, missing), 0.f);
    if (missing >= frames) return;
  }
  auto read = start + missing;
  if (read < this->delay) read += capacity;
  read -= this->delay;
  const auto available = frames - missing;
  const auto contiguous = std::min(available, capacity - read);
  std::memcpy(samples + missing, this->data.data() + read, contiguous * sizeof(float));
  if (contiguous < available)
    std::memcpy(samples + missing + contiguous, this->data.data(), (available - contiguous) * sizeof(float));
}

/** Читаем относительно курсора начала блока. Дробную часть задержки
 * вычисляем до вычитания номера кадра, как в посэмпловом Line::read. */
void Hall::filterTankLine(unsigned channel, float* filtered, unsigned begin, unsigned end) {
  const auto& line = this->tank[channel];
  const auto capacity = line.data.size();
  float offset = this->modulation[channel];
  float low = this->low[channel];
  const auto filter = [&](unsigned i, float recent, float older, float fraction) {
    const float tap = recent + fraction * (older - recent);
    low = tap + (low - tap) * this->pole;
    filtered[i] = low;
  };

  // Пока целая часть задержки постоянна, обе точки интерполяции идут
  // подряд. Проверяем историю и границы кольца сразу для всего участка.
  const auto initial = static_cast<unsigned>(this->lengths[channel] + offset);
  const auto firstDistance = initial - begin;
  const auto start = (line.cursor < firstDistance ? capacity : 0) + line.cursor - firstDistance;
  if (firstDistance < line.valid && start > 0 && start + (end - begin) <= capacity) {
    const auto* samples = line.data.data() + start;
    const float whole = static_cast<float>(initial);
    for (; begin < end; ++begin) {
      const float delay = this->lengths[channel] + offset;
      if (static_cast<unsigned>(delay) != initial) break;
      const float fraction = delay - whole;
      offset += this->step[channel];
      filter(begin, samples[0], samples[-1], fraction);
      ++samples;
    }
  }
  // При смене целой части продолжаем с того же кадра и той же фазы.
  for (unsigned i = begin; i < end; ++i) {
    const float delay = this->lengths[channel] + offset;
    offset += this->step[channel];
    const auto whole = static_cast<unsigned>(delay);
    const auto distance = whole - i;
    const auto index = (line.cursor < distance ? capacity : 0) + line.cursor - distance;
    const float recent = distance <= line.valid ? line.data[index] : 0;
    const float older = distance < line.valid ? line.data[index ? index - 1 : capacity - 1] : 0;
    filter(i, recent, older, delay - whole);
  }
  this->modulation[channel] = offset;
  this->low[channel] = low;
}

void Hall::processBlock(AudioBuffer& audio, unsigned frames) {
  if (frames < 8 || this->position) {
    for (unsigned i = 0; i < frames; ++i) {
      const auto [l, r] = this->process(audio.left[i], audio.right[i]);
      audio.left[i] = l;
      audio.right[i] = r;
    }
    return;
  }

  alignas(16) Channels channels{};
  bool active = false;
  for (unsigned i = 0; i < frames; ++i) {
    const auto send = this->prepareSend(audio.left[i], audio.right[i], 0);
    if (this->scatterRemaining) {
      active = true;
      --this->scatterRemaining;
      for (unsigned j = 0; j < 8; ++j) channels[j][i] = send[j];
    }
  }
#if defined(__GNUC__) || defined(__clang__)
  // Окно может пересекать границу кэш-линии и конец кольца.
  const auto prefetch = [frames](const Line& line, unsigned distance) {
    const auto capacity = line.data.size();
    const auto read = (line.cursor < distance ? capacity : 0) + line.cursor - distance;
    const auto address = [&](std::size_t index) {
      return line.data.data() + (index < capacity ? index : index - capacity);
    };
    __builtin_prefetch(address(read));
    __builtin_prefetch(address(read + frames - 1));
    __builtin_prefetch(address(line.cursor), 1);
    __builtin_prefetch(address(line.cursor + frames - 1), 1);
    // Между краями длинного окна может лежать ещё одна линия (64 байта).
    if (frames > 16) {
      __builtin_prefetch(address(read + 16));
      __builtin_prefetch(address(line.cursor + 16), 1);
    }
  };
#endif
  if (active) {
#if defined(__GNUC__) || defined(__clang__)
    for (const auto& stage : this->scatter)
      for (const auto& line : stage) prefetch(line, line.delay);
#endif
    for (auto& stage : this->scatter) {
      for (unsigned j = 0; j < 8; ++j) stage[j].delayBlock(channels[j].data(), frames);
      mixBlock(channels, this->direct, this->cross, frames);
    }
  }
  // При Size 20 % и глубине 2 мс кратчайшая задержка равна 4,226 мс.
  // Все чтения должны обращаться к истории до начала блока.
  if (this->rate < 8000) {
    for (unsigned i = 0; i < frames; ++i) {
      Bus send;
      for (unsigned j = 0; j < 8; ++j) send[j] = channels[j][i];
      const auto [l, r] = this->processTank(audio.left[i], audio.right[i], send, 0);
      audio.left[i] = l;
      audio.right[i] = r;
    }
    return;
  }

#if defined(__GNUC__) || defined(__clang__)
  // Позиция первого отвода даёт ориентир, даже если модуляция сдвинет окно.
  for (unsigned j = 0; j < 8; ++j) {
    prefetch(this->tank[j], static_cast<unsigned>(this->lengths[j] + this->modulation[j]));
  }
#endif
  // Обновление модуляции делит блок на участки с постоянным шагом.
  // Сначала читаем все восемь линий, затем смешиваем и записываем обратную связь.
  alignas(16) Channels filtered{};
  for (unsigned begin = 0; begin < frames;) {
    if (!this->modulationFrame) this->updateModulation();
    const unsigned count = std::min(frames - begin, this->modulationFrame);
    for (unsigned j = 0; j < 8; ++j) {
      this->filterTankLine(j, filtered[j].data(), begin, begin + count);
    }
    this->modulationFrame -= count;
    begin += count;
  }

  for (unsigned i = 0; i < frames; ++i) {
    float peak = 0;
    for (const auto& line : filtered) peak = std::max(peak, std::abs(line[i]));
    this->updateTail(audio.left[i], audio.right[i], peak);
    audio.left[i] = .18f * (filtered[0][i] - filtered[2][i] + filtered[5][i] + filtered[7][i]);
    audio.right[i] = .18f * (filtered[1][i] + filtered[3][i] - filtered[4][i] + filtered[6][i]);
  }
  for (unsigned j = 0; j < 8; ++j)
    for (unsigned i = 0; i < frames; ++i) filtered[j][i] *= this->gain[j];
  mixBlock(filtered, .70710678f, .70710678f, frames);
  for (unsigned j = 0; j < 8; ++j) {
    auto& line = this->tank[j];
    auto cursor = line.cursor;
    for (unsigned i = 0; i < frames; ++i) {
      line.data[cursor] = channels[j][i] + filtered[j][i];
      if (++cursor == line.data.size()) cursor = 0;
    }
    line.cursor = cursor;
    line.valid = std::min(line.data.size(), line.valid + frames);
  }
}
