#include <doctest/doctest.h>

#include <cmath>

#include "../engine/effect/effect.h"
#include "../engine/moduleCatalog/moduleCatalog.h"
#include "../engine/moduleProcessor/moduleProcessor.h"
#include "../engine/preset/preset.h"
#include "../engine/reverb/reverbProcessor.h"
#include "./allocationCounter.h"

namespace {
  struct Render {
    std::unique_ptr<ModuleProcessor> effect = REVERB_DESCRIPTOR.createProcessor();
    std::vector<ParameterRamp> params;
    unsigned offset = 0;

    explicit Render(float rate) {
      effect->prepare(rate);
      for (const auto& p : REVERB_DESCRIPTOR.parameters) {
        const float value = p.key == "mix" ? 100 :
          p.key == "attack" || p.key == "preDelay" ? 0 : p.defaultValue;
        params.push_back({ value, value });
      }
    }

    std::vector<float> run(float type, unsigned count, unsigned block, bool excite) {
      const auto* key = findByKey(REVERB_DESCRIPTOR.parameters, "type");
      REQUIRE(key);
      params[key - REVERB_DESCRIPTOR.parameters.data()] = {type, type};
      std::vector<float> result(count);
      AudioBuffer input{}, output{};
      const AudioBuffer* inputs[]{&input};
      AudioBuffer* outputs[]{&output};
      const auto before = getThreadMemoryOperations();
      for (unsigned pos = 0; pos < count;) {
        const unsigned n = std::min({block, count - pos, MAX_CHUNK_FRAMES - offset});
        for (unsigned i = 0; i < n; ++i)
          input.left[i] = excite ? .4f * std::cos(.12f * (pos + i)) : 0;
        effect->process({n, offset, MAX_CHUNK_FRAMES, 1, 1, inputs, outputs, params.data(), nullptr, nullptr});
        std::copy_n(output.left.begin(), n, result.begin() + pos);
        offset = (offset + n) % MAX_CHUNK_FRAMES;
        pos += n;
      }
      const auto after = getThreadMemoryOperations();
      CHECK(after == before);
      return result;
    }
  };
}

TEST_CASE("Reverb: старая версия открывается как Hall, Room сохраняется с общими ручками") {
  ModuleRegistry registry;
  REQUIRE(addAllModules(registry));
  auto model = loadModel(&registry, R"({"version":1,"nextModuleId":3,"modules":[
    {"id":0,"type":"macros","typeVersion":1},{"id":1,"type":"output","typeVersion":1},
    {"id":2,"type":"reverb","typeVersion":1,"parameters":{"size":73,"decay":9}}],
    "connections":[],"routes":[]})");
  REQUIRE(model);
  const auto& original = model->findModule(2)->parameters;
  REQUIRE(original.contains("type"));
  CHECK(original.at("type") == 0);
  CHECK(original.at("size") == 73);
  CHECK(original.at("decay") == 9);
  auto expected = original;
  expected["type"] = 1;
  REQUIRE(model->apply(SetParameter{2, "type", 1}));
  auto copy = loadModel(&registry, saveModel(*model));
  REQUIRE(copy);
  CHECK(copy->findModule(2)->parameters == expected);
}

TEST_CASE("Reverb: на переходе старый хвост гаснет, новая ветка сразу получает вход с чистого старта") {
  for (int rate : {44100, 48000, 96000}) {
    for (float type : {0.f, 1.f}) {
      Render switched(rate), reference(rate), fresh(rate);
      switched.run(type, 8192, 32, true);
      reference.run(type, 8192, 32, true);
      const auto old = reference.run(type, 8192, 32, false);
      const auto next = fresh.run(1 - type, 8192, 32, true);
      const auto actual = switched.run(1 - type, 8192, 7, true);
      const unsigned fade = rate / 100;
      CHECK(actual.front() == old.front());
      CHECK(std::ranges::equal(actual.begin() + fade, actual.end(), next.begin() + fade, next.end()));
      CHECK(std::ranges::any_of(old, [](float v) { return std::abs(v) > .001f; }));
      CHECK(std::ranges::any_of(next, [](float v) { return std::abs(v) > .001f; }));
      for (unsigned i = 1; i < fade; ++i) {
        const float t = float(i) / fade;
        REQUIRE(actual[i] == doctest::Approx((1 - t) * old[i] + t * next[i]).epsilon(1e-6));
      }
    }
  }
}

TEST_CASE("Reverb: быстрые смены Type независимы от блока хоста, reset прерывает переход") {
  const auto run = [](unsigned block) {
    Render r(48000);
    r.run(0, 4096, block, true);
    r.run(1, 64, block, true);
    // Возврат запрошен через 64 кадра. Первый переход при 48 кГц длится 480.
    r.run(0, 480 - 64, block, true);
    auto tail = r.run(0, 4096, block, true);
    Render hall(48000), room(48000);
    const auto fresh = hall.run(0, 4096, 32, true);
    CHECK(fresh != room.run(1, 4096, 32, true));
    CHECK(std::ranges::equal(tail.begin() + 480, tail.end(), fresh.begin() + 480, fresh.end()));
    r.run(1, 32, block, true);
    r.effect->reset();
    CHECK_FALSE(dynamic_cast<EffectProcessor&>(*r.effect).hasTail());
    CHECK(r.run(0, 4096, block, false) == std::vector<float>(4096));
    return tail;
  };
  CHECK(run(1) == run(32));
}
