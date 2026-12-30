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

    void set(const char* name, float value) {
      const auto* key = findByKey(REVERB_DESCRIPTOR.parameters, name);
      REQUIRE(key);
      params[key - REVERB_DESCRIPTOR.parameters.data()] = {value, value};
    }

    std::vector<float> run(float type, unsigned count, unsigned block, bool excite) {
      set("type", type);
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

TEST_CASE("Room: ранние отражения независимы от Attack, Pre-Delay сдвигает весь сигнал") {
  const auto render = [](float balance, float attack, float pre, float size, float diffusion, unsigned block) {
    Render r(44100);
    r.set("erBalance", balance);
    r.set("attack", attack);
    r.set("preDelay", pre);
    r.set("size", size);
    r.set("diffusion", diffusion);
    r.run(1, 1, block, true);
    return r.run(1, 16000, block, false);
  };
  const auto early = render(0, 0, 0, 100, 80, 32);
  CHECK(early == render(0, 300, 0, 100, 80, 7));
  const auto delayed = render(0, 0, 10, 100, 80, 1);
  CHECK(std::ranges::equal(early.begin(), early.end() - 441, delayed.begin() + 441, delayed.end()));
  CHECK(std::ranges::any_of(early, [](float x) { return std::abs(x) > .01f; }));
  CHECK(std::ranges::all_of(early.begin() + 4000, early.end(), [](float x) { return x == 0; }));
  CHECK(early != render(0, 0, 0, 100, 0, 32));
  const auto small = render(0, 0, 0, 20, 80, 32);
  const auto onset = [](const auto& v) { return std::ranges::find_if(v, [](float x) { return x != 0; }) - v.begin(); };
  CHECK(onset(small) < onset(early));
  const auto late = render(100, 0, 0, 100, 80, 32);
  CHECK(late != render(100, 300, 0, 100, 80, 32));
  const auto both = render(50, 0, 0, 100, 80, 32);
  for (size_t i = 0; i < both.size(); ++i)
    REQUIRE(both[i] == doctest::Approx(.5f * (early[i] + late[i])).epsilon(1e-6));
}

TEST_CASE("Room: модуляция времени и баланса, очистка линий и независимость от размера блока") {
  const auto render = [](unsigned block) {
    Render r(96000);
    r.set("erBalance", 0);
    r.run(1, 4096, block, true);
    r.set("preDelay", 500);
    r.set("size", 200);
    r.set("erBalance", 70);
    auto result = r.run(1, 320, block, true);
    r.set("size", 20);
    const auto tail = r.run(1, 65000, block, false);
    result.insert(result.end(), tail.begin(), tail.end());
    r.effect->reset();
    r.set("erBalance", 0);
    CHECK(r.run(1, 60000, block, false) == std::vector<float>(60000));
    return result;
  };
  CHECK(render(7) == render(32));
}

TEST_CASE("Room: пресет v2 сохраняет поздний хвост, новое значение баланса переживает сохранение") {
  ModuleRegistry registry;
  REQUIRE(addAllModules(registry));
  auto model = loadModel(&registry, R"({"version":1,"nextModuleId":3,"modules":[
    {"id":0,"type":"macros","typeVersion":1},{"id":1,"type":"output","typeVersion":1},
    {"id":2,"type":"reverb","typeVersion":2,"parameters":{"type":1}}],
    "connections":[],"routes":[]})");
  REQUIRE(model);
  CHECK(model->findModule(2)->parameters.at("erBalance") == 100);
  REQUIRE(model->apply(SetParameter{2, "erBalance", 27}));
  REQUIRE(model->apply(SetParameter{2, "type", 0}));
  auto copy = loadModel(&registry, saveModel(*model));
  REQUIRE(copy);
  REQUIRE(copy->apply(SetParameter{2, "type", 1}));
  CHECK(copy->findModule(2)->parameters.at("erBalance") == 27);
}
