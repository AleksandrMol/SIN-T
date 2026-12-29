#include <doctest/doctest.h>

#include <array>
#include <bit>
#include <cstdint>

#include "../engine/effect/effect.h"

namespace {
  using Settings = std::array<ParameterRamp, EFFECT_PARAMETER_COUNT>;

  void mixChunk(const Settings& settings, const AudioBuffer& dry, AudioBuffer& wet, uint32_t frames) {
    ProcessChunk chunk{};
    chunk.frames = frames;
    chunk.rampFrames = MAX_CHUNK_FRAMES;
    chunk.parameters = settings.data();
    mixEffectOutput(chunk, 0, dry, wet);
  }
}

TEST_CASE("Постоянные Mix, Pan и Level совпадают до бита с началом модуляции (D-109)") {
  AudioBuffer dry{};
  AudioBuffer input{};
  for (uint32_t i = 0; i < MAX_CHUNK_FRAMES; i++) {
    dry.left[i] = 0.83f - 0.03f * i;
    dry.right[i] = -0.75f + 0.07f * i;
    input.left[i] = -0.11f * i;
    input.right[i] = 0.13f * i;
  }

  dry.right[1] = -0.0f;

  for (float mix : { 0.0f, -0.0f, 37.0f, 100.0f }) {
    for (float pan : { -100.0f, -23.0f, 0.0f, 62.0f, 100.0f }) {
      for (float level : { 0.0f, 81.0f, 100.0f, 200.0f }) {
        CAPTURE(mix);
        CAPTURE(pan);
        CAPTURE(level);
        const Settings fixed = {{ { mix, mix }, { pan, pan }, { level, level } }};
        const Settings moving = {{ { mix, 67 }, { pan, 12 }, { level, 118 } }};
        AudioBuffer actual = input;
        mixChunk(fixed, dry, actual, MAX_CHUNK_FRAMES - 1);

        // На первом кадре любого перехода звучат его начальные значения.
        for (uint32_t i = 0; i < MAX_CHUNK_FRAMES; i++) {
          AudioBuffer source{};
          AudioBuffer expected{};
          source.left[0] = dry.left[i];
          source.right[0] = dry.right[i];
          expected.left[0] = input.left[i];
          expected.right[0] = input.right[i];
          if (i < MAX_CHUNK_FRAMES - 1) {
            mixChunk(moving, source, expected, 1);
          }

          CHECK(std::bit_cast<uint32_t>(actual.left[i]) == std::bit_cast<uint32_t>(expected.left[0]));
          CHECK(std::bit_cast<uint32_t>(actual.right[i]) == std::bit_cast<uint32_t>(expected.right[0]));
        }
      }
    }
  }
}

TEST_CASE("Изменения одной ручки эффекта достаточно для интерполяции с учётом позиции в сетке") {
  AudioBuffer dry{};
  dry.left[0] = 0.25f;
  dry.right[0] = -0.25f;
  AudioBuffer wet{};
  wet.left[0] = 0.75f;
  wet.right[0] = 0.25f;

  Settings settings = {{ { 100, 100 }, { 0, 0 }, { 100, 100 } }};
  ProcessChunk chunk{};
  chunk.frames = 1;
  chunk.rampOffset = MAX_CHUNK_FRAMES / 2;
  chunk.rampFrames = MAX_CHUNK_FRAMES;
  chunk.parameters = settings.data();

  SUBCASE("Mix") {
    settings[0].end = 0;
    mixEffectOutput(chunk, 0, dry, wet);
    CHECK(wet.left[0] == 0.5f);
    CHECK(wet.right[0] == 0.0f);
  }

  SUBCASE("Pan") {
    settings[1].end = 100;
    mixEffectOutput(chunk, 0, dry, wet);
    CHECK(wet.left[0] == 0.375f);
    CHECK(wet.right[0] == 0.25f);
  }

  SUBCASE("Level") {
    settings[2].end = 0;
    mixEffectOutput(chunk, 0, dry, wet);
    CHECK(wet.left[0] == 0.375f);
    CHECK(wet.right[0] == 0.125f);
  }
}
