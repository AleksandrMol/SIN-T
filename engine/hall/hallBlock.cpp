#include "hall.h"
#include "../moduleProcessor/moduleProcessor.h"

#include <algorithm>
#include <cstring>

namespace {
  static_assert(MAX_CHUNK_FRAMES % 4 == 0);
  using Channels = std::array<std::array<float, MAX_CHUNK_FRAMES>, 8>;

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
  if (active) {
    for (auto& stage : this->scatter) {
      for (unsigned j = 0; j < 8; ++j) stage[j].delayBlock(channels[j].data(), frames);
      mixBlock(channels, this->direct, this->cross, frames);
    }
  }
  for (unsigned i = 0; i < frames; ++i) {
    Bus send;
    for (unsigned j = 0; j < 8; ++j) send[j] = channels[j][i];
    const auto [l, r] = this->processTank(audio.left[i], audio.right[i], send, 0);
    audio.left[i] = l;
    audio.right[i] = r;
  }
}
