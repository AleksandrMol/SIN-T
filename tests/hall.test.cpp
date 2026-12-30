#include <doctest/doctest.h>

#include <cmath>
#include "../engine/hall/hall.h"
#include "../engine/reverb/reverbProcessor.h"
#include "../engine/moduleProcessor/moduleProcessor.h"

TEST_CASE("Hall: Pre-Delay сдвигает импульс ровно на заданное время") {
  for (int rate : {44100, 48000, 96000}) {
    Hall immediate(rate, {.preDelayMs = 0, .modDepthMs = 0});
    Hall delayed(rate, {.preDelayMs = 10, .modDepthMs = 0});
    for (int i = 0; i < rate / 100; ++i) {
      const auto [l, r] = delayed.process(i == 0, 0);
      REQUIRE(l == 0);
      REQUIRE(r == 0);
    }
    bool audible = false;
    for (int i = 0; i < rate / 4; ++i) {
      const auto frame = immediate.process(i == 0, 0);
      audible |= frame[0] != 0;
      REQUIRE(frame == delayed.process(0, 0));
    }
    CHECK(audible);
  }
}

TEST_CASE("Hall: стереохвост моноимпульса нарастает и затихает") {
  constexpr int rate = 48000;
  Hall hall(rate, {});
  double left = 0, right = 0, product = 0;
  double start = 0, early = 0, middle = 0, late = 0;
  for (int i = 0; i < rate * 6; ++i) {
    const auto [l, r] = hall.process(i == 0, i == 0);
    left += l*l;
    right += r*r;
    product += l*r;
    const double energy = l*l + r*r;
    if (i < rate / 16) start += energy;
    if (i < rate / 2) early += energy;
    if (i >= rate && i < rate * 1.5) middle += energy;
    if (i >= rate * 5 && i < rate * 5.5) late += energy;
  }
  CHECK(std::abs(product) < .5 * std::sqrt(left * right));
  CHECK(start < early * .05);
  CHECK(middle > early * .001);
  CHECK(late < middle * .001);
  CHECK(late > middle * 1e-7);
}


TEST_CASE("Reverb: Pre-Delay в миллисекундах, ноль и точная настройка в начале шкалы") {
  const auto& pre = REVERB_DESCRIPTOR.parameters.front();
  CHECK(pre.key == "preDelay");
  CHECK(toReal(pre, 0) == 0);
  CHECK(toReal(pre, 1) == 500);
  CHECK(toNormalized(pre, 100) > .4f);
  CHECK(toReal(pre, toNormalized(pre, 18)) == doctest::Approx(18));
}

TEST_CASE("Reverb: reset очищает историю при крайних настройках и сбрасывает фазу") {
  for (const int rate : {44100, 96000}) {
    auto effect = REVERB_DESCRIPTOR.createProcessor();
    effect->prepare(rate);
    AudioBuffer input{}, output{};
    const AudioBuffer* inputs[]{&input};
    AudioBuffer* outputs[]{&output};
    std::vector<ParameterRamp> params;
    for (const auto& p : REVERB_DESCRIPTOR.parameters)
      params.push_back({p.defaultValue, p.defaultValue});
    const auto render = [&](bool impulse, ReadoutCell* cells = nullptr) {
      std::vector<float> result;
      for (int frame = 0; frame < rate; frame += 32) {
        input.left[0] = impulse && frame == 0 ? 1.f : 0.f;
        for (size_t i = 0; i < 8; ++i) {
          const auto& p = REVERB_DESCRIPTOR.parameters[i];
          const float value = frame < rate / 4 ? p.minValue : p.maxValue;
          params[i] = {value, value};
        }
        effect->process({32, 0, 32, 1, 1, inputs, outputs, params.data(), nullptr, nullptr, cells});
        result.insert(result.end(), output.right.begin(), output.right.end());
      }
      return result;
    };
    const auto first = render(true);
    CHECK(std::ranges::any_of(first, [](float v) { return std::abs(v) > 1e-5f; }));
    effect->reset();
    CHECK(std::ranges::all_of(render(false), [](float v) { return v == 0; }));
    effect->reset();
    ReadoutCell cells[MAX_MODULE_READOUTS];
    CHECK(first == render(true, cells));
  }
}

TEST_CASE("Hall: Size 20–200 % меняет длину линий до обоих краёв шкалы") {
  const auto& size = REVERB_DESCRIPTOR.parameters.at(2);
  CHECK(size.key == "size");
  CHECK(toReal(size, 0) == 20);
  CHECK(toReal(size, 1) == 200);
  CHECK(size.defaultValue == 100);

  for (float scale : {.2f, 1.f, 2.f}) {
    Hall hall(44100, {.preDelayMs = 0, .size = scale, .attackMs = 0, .modDepthMs = 0});
    // Дробное чтение первой линии даёт начало на целом кадре перед точкой задержки.
    const int onset = static_cast<int>(44.1f * 31.13f * scale);
    for (int i = 0; i < onset; ++i) {
      const auto [l, r] = hall.process(i == 0, i == 0);
      REQUIRE(l == 0);
      REQUIRE(r == 0);
    }
    CHECK(std::abs(hall.process(0, 0)[0]) > 0);
  }
}

TEST_CASE("Hall: после тишины даже тихий импульс проходит через новые Pre-Delay и Attack") {
  constexpr int rate = 44100;
  Hall hall(rate, {.preDelayMs = 0, .decaySeconds = .2f, .attackMs = 0, .modDepthMs = 0});
  Hall::Settings target{.preDelayMs = 500, .decaySeconds = .2f, .attackMs = 300, .modDepthMs = 0};
  Hall fresh(rate, target);
  for (int i = 0; i < 2 * rate; ++i) {
    if (i == rate) hall.configure(target);
    hall.process(i == 0, 0);
  }

  float difference = 0, peak = 0;
  for (int i = 0; i < rate; ++i) {
    const float pulse = i == 0 ? 1e-8f : 0;
    const auto actual = hall.process(0, pulse);
    const auto expected = fresh.process(0, pulse);
    for (unsigned ch = 0; ch < 2; ++ch) {
      difference = std::max(difference, std::abs(actual[ch] - expected[ch]));
      peak = std::max(peak, std::abs(expected[ch]));
    }
  }
  CHECK(peak > 1e-12f);
  CHECK(difference < peak * 1e-5f);
}

TEST_CASE("Hall: блоки рассеивания совпадают с посэмпловым путём при смене задержек") {
  for (float attack : {0.f, 1.f, 85.f, 300.f}) {
    Hall::Settings settings{.preDelayMs = 0, .attackMs = attack};
    Hall reference(44100, settings), batched(44100, settings);
    AudioBuffer audio{};
    unsigned state = 23;
    for (unsigned block = 0; block < 4800; ++block) {
      const unsigned frames = 1 + block % MAX_CHUNK_FRAMES;
      if (block == 1000 || block == 3500) {
        settings.attackMs = 300 - settings.attackMs;
        settings.preDelayMs = block == 1000 ? 20 : 0;
        reference.configure(settings);
        batched.configure(settings);
      }
      if (block == 3800) {
        reference.reset();
        batched.reset();
        reference.configure(settings);
        batched.configure(settings);
      }
      AudioBuffer expected{};
      for (unsigned i = 0; i < frames; ++i) {
        state = state * 1664525u + 1013904223u;
        const float x = block < 1300 || block > 3300 ? float(state >> 16) / 65536 - .5f : 0;
        audio.left[i] = x;
        audio.right[i] = x * -.6f;
        const auto frame = reference.process(audio.left[i], audio.right[i]);
        expected.left[i] = frame[0];
        expected.right[i] = frame[1];
      }
      batched.processBlock(audio, frames);
      REQUIRE(std::equal(audio.left.begin(), audio.left.begin() + frames, expected.left.begin()));
      REQUIRE(std::equal(audio.right.begin(), audio.right.begin() + frames, expected.right.begin()));
    }
  }
}

TEST_CASE("Hall: петля совпадает по звуку и времени хвоста при крайних Size и модуляции") {
  for (float rate : {4000.f, 8000.f, 44100.f}) {
    Hall::Settings settings{.preDelayMs = 0, .decaySeconds = .2f, .size = .2f,
                            .attackMs = 0, .modRateHz = 5, .modDepthMs = 2};
    Hall reference(rate, settings), batched(rate, settings);
    for (unsigned block = 0; block < 4800; ++block) {
      // При скачке глубины позиция чтения может пройти несколько целых
      // отсчётов внутри одного блока, в том числе на затухающем хвосте.
      if (block == 271 || block == 297 || block == 951 || block == 987) {
        settings.modDepthMs = 2.f - settings.modDepthMs;
        reference.configure(settings);
        batched.configure(settings);
      }
      if (block == 350 || block == 800) {
        settings.size = block == 350 ? 2.f : .2f;
        reference.configure(settings);
        batched.configure(settings);
      }
      const unsigned frames = block % 2 ? MAX_CHUNK_FRAMES : 8 + block % 23;
      AudioBuffer audio{}, expected{};
      for (unsigned i = 0; i < frames; ++i) {
        audio.left[i] = block < 900 && i == 0 ? .3f : 0;
        audio.right[i] = block < 900 && i == 3 ? -.6f : 0;
        const auto frame = reference.process(audio.left[i], audio.right[i]);
        expected.left[i] = frame[0];
        expected.right[i] = frame[1];
      }
      batched.processBlock(audio, frames);
      REQUIRE(std::equal(audio.left.begin(), audio.left.begin() + frames, expected.left.begin()));
      REQUIRE(std::equal(audio.right.begin(), audio.right.begin() + frames, expected.right.begin()));
      REQUIRE(batched.hasTail() == reference.hasTail());
    }
    CHECK_FALSE(batched.hasTail());
  }
}
