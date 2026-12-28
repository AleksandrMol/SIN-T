#include <doctest/doctest.h>

#include <bit>
#include <cstdint>
#include <cmath>
#include <vector>

#include "../engine/delay/delayConvolution.h"
#include "../engine/delay/delayProcessor.h"
#include "../engine/preset/preset.h"
#include "../engine/moduleCatalog/moduleCatalog.h"
#include "../engine/moduleProcessor/moduleProcessor.h"

namespace {
  struct Stereo {
    float left;
    float right;
    bool operator==(const Stereo&) const = default;
  };

  struct DelayFixture {
    ModuleRegistry registry;
    const ModuleDescriptor* descriptor;
    std::unique_ptr<ModuleProcessor> delay;
    std::vector<ParameterRamp> parameters;
    VoiceContext context{};

    explicit DelayFixture(float rate = 44100.0f, bool poly = false) {
      REQUIRE(addAllModules(registry).has_value());
      descriptor = registry.find("delay");
      REQUIRE(descriptor);
      REQUIRE(descriptor->isAllowedInPoly);
      if (poly) {
        descriptor = &VOICE_DELAY_DESCRIPTOR;
      }
      delay = descriptor->createProcessor();
      delay->prepare(rate);
      delay->reset();
      for (const auto& parameter : descriptor->parameters) {
        parameters.push_back({ parameter.defaultValue, parameter.defaultValue });
      }
    }

    void set(std::string_view key, float value) {
      for (size_t i = 0; i < parameters.size(); ++i) {
        if (descriptor->parameters[i].key == key) {
          parameters[i] = { value, value };
          return;
        }
      }
      FAIL("Нет параметра " << key);
    }

    std::vector<Stereo> render(uint32_t frames, Stereo impulse, uint32_t block = 32) {
      AudioBuffer input{};
      AudioBuffer output{};
      const AudioBuffer* inputs[] = { &input };
      AudioBuffer* outputs[] = { &output };
      std::vector<Stereo> result;
      input.left[0] = impulse.left;
      input.right[0] = impulse.right;
      while (frames) {
        const auto count = std::min(frames, block);
        delay->process({ count, 0, count, 1, 1, inputs, outputs, parameters.data(), &context, nullptr });
        for (uint32_t i = 0; i < count; ++i) {
          result.push_back({ output.left[i], output.right[i] });
        }
        input = {};
        frames -= count;
      }
      return result;
    }
  };
}

TEST_CASE("Delay: Stereo по умолчанию, четверть при 120 BPM и общий Feedback") {
  DelayFixture fixture;
  const auto signal = fixture.render(44101, { 0.5f, -0.25f });
  CHECK(signal[0].left == 0.25f);
  CHECK(signal[22050].right == -0.125f);
  CHECK(signal[44100].left == doctest::Approx(0.0875f));
}

TEST_CASE("Delay: Ping-Pong начинает слева, на 100% новый вход добавляется") {
  DelayFixture fixture;
  fixture.set("pingPong", 1);
  fixture.set("mix", 100);
  fixture.set("feedback", 100);
  const auto signal = fixture.render(44100, { 0.25f, 0.25f });
  CHECK(signal[22050].left == 0.25f);
  CHECK(signal[22050].right == 0);
  const auto next = fixture.render(44101, { 0.25f, 0.25f });
  CHECK(next[0].right == 0.25f);
  CHECK(next[22050].left == 0.5f);
  CHECK(next[44100].right == 0.5f);
  fixture.delay->reset();
  CHECK(fixture.render(44101, {}) == std::vector<Stereo>(44101));
}

TEST_CASE("Delay: пересчёт частоты сохраняет интервалы и не зависит от разбиения") {
  for (const uint32_t rate : { 48000, 96000 }) {
    DelayFixture fixture(rate);
    fixture.set("mix", 100);
    fixture.set("feedback", 100);
    auto signal = fixture.render(rate + 100, { 1, 0 });
    fixture.delay->reset();
    CHECK(signal == fixture.render(rate + 100, { 1, 0 }, 7));
    for (const uint32_t index : { rate / 2, rate }) {
      CHECK(signal[index].left > 0.3f);
      CHECK(signal[index].left > signal[index - 1].left);
      CHECK(signal[index].left > signal[index + 1].left);
      CHECK(signal[index].right == 0);
    }
  }
}

TEST_CASE("Delay: голос выбирает ближайшее допустимое деление и возвращается к исходному") {
  DelayFixture fixture(44100, true);
  fixture.set("mix", 100);
  fixture.context.tempo = 20;
  // Четверть 3 с, ближайшая короткая доля 1/8T длится ровно секунду.
  CHECK(fixture.render(44101, { 0.5f, 0 })[44100].left == 0.5f);
  fixture.delay->reset();
  fixture.context.tempo = 120;
  CHECK(fixture.render(22051, { 0.5f, 0 })[22050].left == 0.5f);
}

TEST_CASE("Delay: D-171: Link применяет модуляцию Time L к обоим каналам Ping-Pong") {
  DelayFixture fixture;
  const auto& scale = *findByKey(fixture.descriptor->parameters, "timeL")->timeScale;
  CHECK(formatTime(scale, 0, true) == "1/128T");
  CHECK(formatTime(scale, 1, true) == "1 bar");
  fixture.set("mix", 100);
  fixture.set("sync", 0);
  fixture.set("feedback", 100);
  fixture.set("pingPong", 1);
  fixture.set("timeL", fromSeconds(scale, 0.01f));
  fixture.set("timeR", fromSeconds(scale, 0.02f));
  const auto linked = fixture.render(1324, { 0.5f, 0.5f });
  CHECK(linked[441].left == 0.5f);
  CHECK(linked[882].right == 0.5f);
  CHECK(linked[1323].left == 0.5f);

  fixture.delay->reset();
  fixture.set("link", 0);
  const auto signal = fixture.render(1765, { 0.5f, 0.5f });
  CHECK(signal[441].left == 0.5f);
  CHECK(signal[1323].right == 0.5f);
  CHECK(signal[1764].left == 0.5f);
}

TEST_CASE("Delay: Crossfade доигрывает начатый переход при новой цели") {
  DelayFixture fixture;
  const auto& scale = *findByKey(fixture.descriptor->parameters, "timeL")->timeScale;
  fixture.set("mix", 100);
  fixture.set("feedback", 0);
  fixture.set("sync", 0);
  fixture.set("crossfade", 1);
  fixture.set("timeL", fromSeconds(scale, 0.01f));
  fixture.render(300, { 1, 0 });
  fixture.set("timeL", fromSeconds(scale, 0.02f));
  fixture.render(32, {});
  fixture.set("timeL", fromSeconds(scale, 0.03f));
  const auto signal = fixture.render(1000, {});
  CHECK(signal[441 - 332].left == doctest::Approx(1.0 - 141.0 / 441));
  CHECK(signal[882 - 332].left == doctest::Approx(1.0 - 141.0 / 441));
  CHECK(signal[1323 - 332].left == 1);
}

TEST_CASE("Delay: связь ручек, пресет и шкала времени по месту установки") {
  ModuleRegistry registry;
  REQUIRE(addAllModules(registry).has_value());
  SynthModel model(&registry);
  const auto generator = **model.apply(AddModule{ "generator" });
  for (const bool poly : { false, true }) {
    const auto id = **model.apply(AddModule{ "delay", poly ? std::optional(generator) : std::nullopt });
    const auto& module = *model.findModule(id);
    const auto& scale = *findByKey(module.descriptor->parameters, "timeL")->timeScale;
    CHECK(scale.maxSeconds == (poly ? 1 : 4));
    REQUIRE(model.apply(SetParameter{ id, "timeR", 0.25f }).has_value());
    CHECK(module.parameters.at("timeL") == 0.25f);
    REQUIRE(model.apply(SetParameter{ id, "link", 0 }).has_value());
    REQUIRE(model.apply(SetParameter{ id, "timeR", 0.75f }).has_value());
    const auto restored = loadModel(&registry, saveModel(model));
    REQUIRE(restored.has_value());
    CHECK(restored->findModule(id)->parameters == module.parameters);
    REQUIRE(model.apply(SetParameter{ id, "link", 1 }).has_value());
    CHECK(module.parameters.at("timeR") == 0.25f);
  }
}

TEST_CASE("Delay: при копировании из голоса в главный граф сохраняются миллисекунды") {
  ModuleRegistry registry;
  REQUIRE(addAllModules(registry).has_value());
  SynthModel model(&registry);
  const auto generator = **model.apply(AddModule{ "generator" });
  const auto id = **model.apply(AddModule{ "delay", generator });
  REQUIRE(model.apply(SetTimeSync{ id, "sync", 0, 120 }).has_value());
  const auto fragment = loadFragment(&registry, saveFragment(copyFragment(model, { id })));
  REQUIRE(fragment.has_value());
  const auto pasted = model.apply(PasteModules{ *fragment });
  REQUIRE(pasted.has_value());
  const auto& module = *model.findModule(**pasted);
  const auto& scale = *findByKey(module.descriptor->parameters, "timeL")->timeScale;
  CHECK(toSeconds(scale, module.parameters.at("timeL"), false, 120) == doctest::Approx(0.5f));
}

TEST_CASE("Ресэмплер: тишина сохраняет фазу и не скрывает тихий импульс после паузы") {
  for (const int rate : {48000, 88200, 96000, 192000}) {
    CAPTURE(rate);
    DelayResampler converter;
    converter.prepare(rate, 44100);
    const auto render = [&](float amplitude) {
      std::vector<Stereo> samples;
      converter.reset();
      for (int i = 0; i < 2048; ++i) {
        const float pulse = i == 317 || i == 1193 ? amplitude : 0;
        const bool advance = converter.pushInput({pulse, -pulse});
        const bool expected = i == 0 || i * 44100 / rate != (i - 1) * 44100 / rate;
        REQUIRE(advance == expected);
        if (advance) converter.pushOutput(converter.readInput());
        const auto frame = converter.readOutput();
        samples.push_back({frame.left, frame.right});
      }
      return samples;
    };
    const auto loud = render(1);
    const auto quiet = render(0x1p-30f);
    float peak = 0;
    for (size_t i = 0; i < loud.size(); ++i) {
      peak = std::max(peak, std::abs(loud[i].left));
      REQUIRE(quiet[i].left == loud[i].left * 0x1p-30f);
      REQUIRE(quiet[i].right == loud[i].right * 0x1p-30f);
    }
    CHECK(peak > .1f);
    CHECK(quiet.back() == Stereo{});
  }
}

TEST_CASE("Ресэмплер: свёртка побитово сохраняет порядок суммирования обоих каналов") {
  // Разные смещения окна и фазы, все варианты остатка, включая 42 выходных отвода.
  for (size_t count = 40; count <= 180; ++count) {
    CAPTURE(count);
    std::vector<DelayFrame> frames(count + count % 2);
    std::vector<float> weights(count + count % 4);
    auto* samples = frames.data() + count % 2;
    auto* phase = weights.data() + count % 4;
    for (size_t i = 0; i < count; ++i) {
      samples[i] = {(float)std::sin(i * .71), (float)std::cos(i * .23)};
      phase[i] = (float)std::cos(i * .39) / (i + 1);
    }
    const auto expected = delay_detail::convolve<false>(samples, phase, count);
    const auto actual = delay_detail::convolve(samples, phase, count);
    CHECK(std::bit_cast<uint32_t>(actual.left) == std::bit_cast<uint32_t>(expected.left));
    CHECK(std::bit_cast<uint32_t>(actual.right) == std::bit_cast<uint32_t>(expected.right));
  }
}
