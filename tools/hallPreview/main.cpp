#include "engine/hall/hall.h"
#include "../offlineHost/offlineHost.h"

#include <cstdio>

int main() {
  constexpr unsigned rate = 48000;
  auto dry = renderOffline({
    {60, 0, rate / 8},
    {48, 6 * rate, 7 * rate}, {55, 6 * rate, 7 * rate},
    {63, 6 * rate, 7 * rate}, {70, 6 * rate, 7 * rate}
  }, {.frameCount = 13 * rate, .sampleRate = rate});
  if (dry.left.empty()) return 1;
  // Одинаковый запас по уровню для всех трёх файлов.
  for (auto& sample : dry.left) sample *= .5f;
  for (auto& sample : dry.right) sample *= .5f;

  Hall hall(rate, {});
  auto wet = dry;
  auto mix = dry;
  for (std::size_t i = 0; i < dry.left.size(); ++i) {
    const auto [l, r] = hall.process(dry.left[i], dry.right[i]);
    wet.left[i] = l;
    wet.right[i] = r;
    mix.left[i] = .65f * dry.left[i] + .35f * l;
    mix.right[i] = .65f * dry.right[i] + .35f * r;
  }
  if (!writeWav("hall-dry.wav", dry, rate) || !writeWav("hall-wet.wav", wet, rate)
      || !writeWav("hall-mix.wav", mix, rate)) {
    std::fprintf(stderr, "Ошибка записи WAV\n");
    return 1;
  }
}
