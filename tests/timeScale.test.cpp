#include <doctest/doctest.h>

#include <string>

#include <nlohmann/json.hpp>

#include "../engine/moduleCatalog/moduleCatalog.h"
#include "../engine/env/envProcessor.h"
#include "../engine/parameterDescriptor/parameterDescriptor.h"
#include "../engine/preset/preset.h"
#include "../engine/synthModel/synthModel.h"
#include "../engine/timeScale/timeScale.h"
#include "./envTime.h"

namespace {
  const TimeScale PLAIN = { .syncKey = "sync", .minSeconds = 0.001f, .maxSeconds = 10.0f };
  const TimeScale WITH_ZERO = { .syncKey = "sync", .minSeconds = 0.001f, .maxSeconds = 10.0f, .hasZeroStep = true };
  const TimeScale HOLD = { .syncKey = "sync", .minSeconds = 0.001f, .maxSeconds = 10.0f, .isZeroAtMinimum = true, .hasZeroStep = true };

  /**
   * Положение ступени по её подписи в режиме BPM
   */
  float findStep(const TimeScale& scale, const char* label) {
    const auto position = parseTime(scale, label, true);

    REQUIRE(position.has_value());

    return *position;
  }

  /**
   * Модель с одним ENV в главном графе
   */
  struct EnvModelFixture {
    ModuleRegistry registry;
    std::optional<SynthModel> model;
    ModuleId env = 0;

    EnvModelFixture() {
      REQUIRE(addAllModules(this->registry).has_value());
      this->model.emplace(&this->registry);
      this->env = **this->model->apply(AddModule{ "env" });
    }

    float get(const char* key) const {
      return this->model->findModule(this->env)->parameters.at(key);
    }

    void set(const char* key, float value) {
      REQUIRE(this->model->apply(SetParameter{ this->env, key, value }).has_value());
    }
  };
}

TEST_CASE("Ступени BPM: 39 долей от 1/128T до 32 тактов с точкой по возрастанию, у ENV ещё «0» (D-142)") {
  CHECK(countTimeSteps(PLAIN) == 39);
  CHECK(countTimeSteps(WITH_ZERO) == 40);

  CHECK(formatTime(PLAIN, 0.0f, true) == "1/128T");
  CHECK(formatTime(PLAIN, 1.0f, true) == "32 bars D");
  CHECK(formatTime(WITH_ZERO, 0.0f, true) == "0");
  CHECK(formatTime(WITH_ZERO, getTimeStepPosition(WITH_ZERO, 1), true) == "1/128T");

  float previous = 0.0f;

  for (size_t step = 0; step < countTimeSteps(PLAIN); step++) {
    const float seconds = toSeconds(PLAIN, getTimeStepPosition(PLAIN, step), true, 120.0f);

    CHECK(seconds > previous);
    previous = seconds;
  }
}

TEST_CASE("Ступень следует темпу: такт — 4 четверти, триоль и точка от ровной доли (D-138)") {
  CHECK(toSeconds(PLAIN, findStep(PLAIN, "1/4"), true, 120.0f) == doctest::Approx(0.5f));
  CHECK(toSeconds(PLAIN, findStep(PLAIN, "1/4"), true, 60.0f) == doctest::Approx(1.0f));
  CHECK(toSeconds(PLAIN, findStep(PLAIN, "1/4T"), true, 120.0f) == doctest::Approx(1.0f / 3.0f));
  CHECK(toSeconds(PLAIN, findStep(PLAIN, "1/4D"), true, 120.0f) == doctest::Approx(0.75f));
  CHECK(toSeconds(PLAIN, findStep(PLAIN, "1 bar"), true, 120.0f) == doctest::Approx(2.0f));
  CHECK(toSeconds(PLAIN, findStep(PLAIN, "2 bars T"), true, 120.0f) == doctest::Approx(8.0f / 3.0f));
  CHECK(toSeconds(PLAIN, findStep(PLAIN, "32 bars"), true, 120.0f) == doctest::Approx(64.0f));
  CHECK(toSeconds(PLAIN, findStep(PLAIN, "1/128"), true, 120.0f) == doctest::Approx(2.0f / 128.0f));

  // Хост без темпа: 120 BPM, как у LFO (D-050)
  CHECK(toSeconds(PLAIN, findStep(PLAIN, "1/4"), true, 0.0f) == doctest::Approx(0.5f));
}

TEST_CASE("Ступень «0» — кратчайшее время, у Hold ровно 0 (D-142, D-143)") {
  CHECK(toSeconds(WITH_ZERO, 0.0f, true, 120.0f) == 0.001f);
  CHECK(toSeconds(HOLD, 0.0f, true, 120.0f) == 0.0f);
}

TEST_CASE("Режим ms: логарифмическая шкала, у Hold крайнее левое положение ровно 0 (D-143)") {
  CHECK(toSeconds(PLAIN, 0.0f, false, 120.0f) == 0.001f);
  CHECK(toSeconds(PLAIN, 1.0f, false, 120.0f) == 10.0f);
  CHECK(toSeconds(PLAIN, 0.5f, false, 120.0f) == doctest::Approx(0.1f));
  CHECK(toSeconds(PLAIN, fromSeconds(PLAIN, 0.3f), false, 120.0f) == doctest::Approx(0.3f));

  CHECK(toSeconds(HOLD, 0.0f, false, 120.0f) == 0.0f);
  CHECK(toSeconds(HOLD, 0.01f, false, 120.0f) > 0.001f);
}

TEST_CASE("Смена режима переводит время в ближайшую ступень и обратно (D-141)") {
  // 300 мс при 120 BPM: ближе всех 1/4T (333 мс), а не 1/8 (250 мс)
  CHECK(formatTime(WITH_ZERO, convertTimeMode(WITH_ZERO, fromSeconds(WITH_ZERO, 0.3f), true, 120.0f), true) == "1/4T");

  // 290 мс: по разности ближе 1/8 (40 мс против 43), по отношению длительностей — 1/4T
  CHECK(formatTime(WITH_ZERO, convertTimeMode(WITH_ZERO, fromSeconds(WITH_ZERO, 0.29f), true, 120.0f), true) == "1/4T");

  // 260 мс: 1/8 ближе по отношению длительностей, чем 1/4T и 1/16D (187,5 мс)
  const float synced = convertTimeMode(WITH_ZERO, fromSeconds(WITH_ZERO, 0.26f), true, 120.0f);

  CHECK(formatTime(WITH_ZERO, synced, true) == "1/8");
  CHECK(toSeconds(WITH_ZERO, convertTimeMode(WITH_ZERO, synced, false, 120.0f), false, 120.0f) == doctest::Approx(0.25f));

  // Темп меняет и ступень
  CHECK(formatTime(WITH_ZERO, convertTimeMode(WITH_ZERO, fromSeconds(WITH_ZERO, 0.3f), true, 60.0f), true) == "1/8T");

  // Кратчайшее время попадает на «0», а Hold без задержки остаётся без задержки
  CHECK(convertTimeMode(WITH_ZERO, 0.0f, true, 120.0f) == 0.0f);
  CHECK(convertTimeMode(HOLD, 0.0f, true, 120.0f) == 0.0f);
  CHECK(convertTimeMode(HOLD, 0.0f, false, 120.0f) == 0.0f);

  // Длиннее 10 секунд режим ms не умеет
  CHECK(toSeconds(PLAIN, convertTimeMode(PLAIN, 1.0f, false, 120.0f), false, 120.0f) == 10.0f);
}

TEST_CASE("Время под мышью в положение ручки: в режиме ms по шкале, в режиме BPM ближайшая ступень (D-144)") {
  CHECK(findTimePosition(PLAIN, 0.25f, false, 120.0f) == doctest::Approx(fromSeconds(PLAIN, 0.25f)));
  CHECK(findTimePosition(PLAIN, 0.0f, false, 120.0f) == 0.0f);
  CHECK(findTimePosition(PLAIN, 60.0f, false, 120.0f) == 1.0f);

  // У Hold время короче кратчайшего — ровно 0, иначе узел нельзя вернуть на вершину атаки
  CHECK(findTimePosition(HOLD, 0.0005f, false, 120.0f) == 0.0f);
  CHECK(findTimePosition(HOLD, 0.002f, false, 120.0f) > 0.0f);

  CHECK(formatTime(WITH_ZERO, findTimePosition(WITH_ZERO, 0.29f, true, 120.0f), true) == "1/4T");
  CHECK(formatTime(WITH_ZERO, findTimePosition(WITH_ZERO, 0.5f, true, 120.0f), true) == "1/4");
  CHECK(formatTime(WITH_ZERO, findTimePosition(WITH_ZERO, 0.5f, true, 60.0f), true) == "1/8");
  CHECK(formatTime(WITH_ZERO, findTimePosition(WITH_ZERO, 0.0f, true, 120.0f), true) == "0");
  CHECK(formatTime(WITH_ZERO, findTimePosition(WITH_ZERO, 0.0012f, true, 120.0f), true) == "0");
  CHECK(formatTime(WITH_ZERO, findTimePosition(WITH_ZERO, 1000.0f, true, 120.0f), true) == "32 bars D");
}

TEST_CASE("Текст времени: миллисекунды и секунды в режиме ms, подписи ступеней в режиме BPM") {
  CHECK(formatTime(PLAIN, fromSeconds(PLAIN, 0.25f), false) == "250 ms");
  CHECK(formatTime(PLAIN, fromSeconds(PLAIN, 0.25f), false, true) == "250ms");
  CHECK(formatTime(HOLD, 0.0f, false) == "0.0 ms");
  CHECK(formatTime(PLAIN, fromSeconds(PLAIN, 0.005f), false) == "5.0 ms");
  CHECK(formatTime(PLAIN, fromSeconds(PLAIN, 0.0099f), false) == "9.9 ms");
  CHECK(formatTime(PLAIN, fromSeconds(PLAIN, 0.0123f), false) == "12 ms");
  CHECK(formatTime(PLAIN, fromSeconds(PLAIN, 0.9997f), false) == "1.00 s");
  CHECK(formatTime(PLAIN, fromSeconds(PLAIN, 1.5f), false) == "1.50 s");
  CHECK(formatTime(PLAIN, 1.0f, false) == "10.0 s");

  CHECK(parseTime(PLAIN, " 0.25 s", false) == doctest::Approx(fromSeconds(PLAIN, 0.25f)));
  CHECK(parseTime(PLAIN, "250 ms", false) == doctest::Approx(fromSeconds(PLAIN, 0.25f)));
  CHECK(parseTime(PLAIN, "250MS", false) == doctest::Approx(fromSeconds(PLAIN, 0.25f)));
  CHECK(parseTime(PLAIN, "0.25", false) == doctest::Approx(fromSeconds(PLAIN, 0.25f)));
  CHECK_FALSE(parseTime(PLAIN, "250 min", false).has_value());
  CHECK(parseTime(HOLD, "0.4 ms", false) == 0.0f);
  CHECK(parseTime(HOLD, "0", false) == 0.0f);
  CHECK_FALSE(parseTime(PLAIN, "abc", false).has_value());

  CHECK(parseTime(PLAIN, "1/4t", true) == doctest::Approx(findStep(PLAIN, "1/4T")));
  CHECK(parseTime(PLAIN, "2 BARS d ", true) == doctest::Approx(findStep(PLAIN, "2 bars D")));
  CHECK_FALSE(parseTime(PLAIN, "0.25", true).has_value());
  CHECK(parseTime(WITH_ZERO, "0", true) == 0.0f);

  // Положение между ступенями показывается ближайшей
  const float quarter = findStep(PLAIN, "1/4");

  CHECK(formatTime(PLAIN, quarter + 0.3f / 38.0f, true) == "1/4");
}

TEST_CASE("Описание: время с режимами — линейное положение 0..1 со ссылкой на ступенчатый переключатель") {
  const ParameterDescriptor valid = { .key = "time", .name = "Time", .minValue = 0.0f, .maxValue = 1.0f, .defaultValue = 0.0f, .timeScale = PLAIN };

  CHECK(validateParameter(valid).has_value());

  ParameterDescriptor wrongRange = valid;
  wrongRange.maxValue = 10.0f;
  CHECK_FALSE(validateParameter(wrongRange).has_value());

  ParameterDescriptor noSwitch = valid;
  noSwitch.timeScale->syncKey.clear();
  CHECK_FALSE(validateParameter(noSwitch).has_value());

  const ParameterDescriptor sync = { .key = "sync", .name = "Sync", .minValue = 0.0f, .maxValue = 1.0f, .defaultValue = 0.0f, .isStepped = true };
  const ModuleDescriptor module = { .type = "test.time", .name = "Time", .parameters = { valid, sync } };
  const ModuleDescriptor missing = { .type = "test.time", .name = "Time", .parameters = { valid } };

  CHECK(validateModule(module).has_value());
  CHECK_FALSE(validateModule(missing).has_value());
  CHECK(isTimeSyncSwitch(module, "sync"));
  CHECK_FALSE(isTimeSyncSwitch(module, "time"));
}

TEST_CASE("ENV: Hold по умолчанию 0, время по умолчанию прежнее, режим ms (D-132, D-143)") {
  const ParameterValues defaults = [] {
    ParameterValues values;

    for (const ParameterDescriptor& parameter : ENV_DESCRIPTOR.parameters) {
      values[parameter.key] = parameter.defaultValue;
    }

    return values;
  }();

  const auto seconds = [&defaults](const char* key) {
    const ParameterDescriptor* parameter = findByKey(ENV_DESCRIPTOR.parameters, key);

    return toSeconds(*parameter->timeScale, defaults.at(key), false, 120.0f);
  };

  CHECK(validateModule(ENV_DESCRIPTOR).has_value());
  CHECK(seconds("attack") == doctest::Approx(0.005f));
  CHECK(seconds("hold") == 0.0f);
  CHECK(seconds("decay") == doctest::Approx(0.3f));
  CHECK(seconds("release") == doctest::Approx(0.2f));
  CHECK(defaults.at("sync") == 0.0f);
}

TEST_CASE_FIXTURE(EnvModelFixture, "SetTimeSync переводит все времена ENV по темпу, а повтор режима их не трогает (D-141)") {
  this->set("attack", envTime("attack", 0.26f));
  this->set("hold", 0.0f);
  this->set("decay", envTime("decay", 1.0f));
  this->set("release", envTime("release", 0.001f));

  REQUIRE(this->model->apply(SetTimeSync{ this->env, "sync", 1.0f, 120.0f }).has_value());

  const ParameterDescriptor& attack = *findByKey(ENV_DESCRIPTOR.parameters, "attack");
  const auto text = [this](const char* key) {
    const ParameterDescriptor& parameter = *findByKey(ENV_DESCRIPTOR.parameters, key);

    return formatParameter(parameter, this->get(key), isTimeSynced(parameter, this->model->findModule(this->env)->parameters));
  };

  CHECK(this->get("sync") == 1.0f);
  CHECK(text("attack") == "1/8");
  CHECK(text("hold") == "0");
  CHECK(text("decay") == "1/2");
  CHECK(text("release") == "0");

  // Режим тот же: значения не переводятся второй раз
  const float synced = this->get("attack");

  REQUIRE(this->model->apply(SetTimeSync{ this->env, "sync", 1.0f, 60.0f }).has_value());
  CHECK(this->get("attack") == synced);

  REQUIRE(this->model->apply(SetTimeSync{ this->env, "sync", 0.0f, 120.0f }).has_value());
  CHECK(text("attack") == "250 ms");
  CHECK(toSeconds(*attack.timeScale, this->get("attack"), false, 120.0f) == doctest::Approx(0.25f));
  CHECK(text("release") == "1.0 ms");

  // Обычная правка переключателя ничего не переводит
  const float before = this->get("attack");

  this->set("sync", 1.0f);
  CHECK(this->get("attack") == before);
}

TEST_CASE_FIXTURE(EnvModelFixture, "SetTimeSync только для переключателя BPM/ms") {
  CHECK_FALSE(this->model->apply(SetTimeSync{ this->env, "attack", 1.0f, 120.0f }).has_value());
  CHECK_FALSE(this->model->apply(SetTimeSync{ this->env, "nothing", 1.0f, 120.0f }).has_value());
  CHECK_FALSE(this->model->apply(SetTimeSync{ 999, "sync", 1.0f, 120.0f }).has_value());
}

TEST_CASE("ENV версии 1: время в секундах переводится в положения, Hold и режим получают умолчания (D-140)") {
  ModuleRegistry registry;

  REQUIRE(addAllModules(registry).has_value());

  const std::string file = R"({
    "version": 1,
    "nextModuleId": 3,
    "modules": [
      { "id": 1, "type": "output", "typeVersion": 1 },
      { "id": 2, "type": "env", "typeVersion": 1, "parameters": { "attack": 0.01, "decay": 0.4, "sustain": 0.6, "release": 12 } }
    ],
    "connections": [],
    "routes": []
  })";

  const auto model = loadModel(&registry, file);

  REQUIRE(model.has_value());

  const ParameterValues& values = model->findModule(2)->parameters;
  const auto seconds = [&values](const char* key) {
    return toSeconds(*findByKey(ENV_DESCRIPTOR.parameters, key)->timeScale, values.at(key), false, 120.0f);
  };

  CHECK(seconds("attack") == doctest::Approx(0.01f));
  CHECK(seconds("decay") == doctest::Approx(0.4f));
  CHECK(values.at("sustain") == 0.6f);
  CHECK(seconds("release") == 10.0f);
  CHECK(values.at("hold") == 0.0f);
  CHECK(values.at("sync") == 0.0f);

  // Пересохранение пишет новую версию: второй раз миграция не пойдёт
  const nlohmann::json saved = nlohmann::json::parse(saveModel(*model));

  CHECK(saved.at("modules").at(1).at("typeVersion") == 2);
}
