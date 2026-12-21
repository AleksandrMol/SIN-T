#include <doctest/doctest.h>

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <memory>
#include <optional>
#include <string>
#include <thread>
#include <vector>

#include "../engine/engine/engine.h"
#include "../engine/env/envProcessor.h"
#include "../engine/lfo/lfoProcessor.h"
#include "../engine/moduleCatalog/moduleCatalog.h"
#include "../engine/readoutTable/readoutTable.h"
#include "../engine/synthModel/synthModel.h"
#include "./allocationCounter.h"
#include "./envTime.h"

namespace {
  constexpr float SAMPLE_RATE = 48000.0f;
  constexpr uint32_t BLOCK = 256;
  constexpr float IDLE = -1.0f;
  constexpr int16_t KEY_C4 = 60;
  constexpr int16_t KEY_E4 = 64;

  // Порядок показаний у придуманных модулей
  constexpr uint32_t READOUT_PITCH = 0;
  constexpr uint32_t READOUT_PEAK = 1;

  /**
   * Пишет в показание высоту голоса, который его считает: так видно, какой голос пишет. Звук проходит насквозь,
   * а его пик идёт в показание PEAK
   */
  class ProbeProcessor : public ModuleProcessor {
    public:
      void prepare(float) override {}
      void reset() override {}

      void process(const ProcessChunk& chunk) override {
        const AudioBuffer& input = *chunk.inputs[0];
        AudioBuffer& output = *chunk.outputs[0];
        float peak = 0.0f;

        for (uint32_t frame = 0; frame < chunk.frames; frame++) {
          output.left[frame] = input.left[frame];
          output.right[frame] = input.right[frame];
          peak = std::fmax(peak, std::fabs(input.left[frame]));
        }

        writeReadout(chunk.readouts, READOUT_PITCH, chunk.voice->pitch);
        raiseReadout(chunk.readouts, READOUT_PEAK, peak);
      }

      void modulate(const ModulationChunk& chunk) override {
        chunk.outputs[0] = 0.0f;
        writeReadout(chunk.readouts, READOUT_PITCH, chunk.voice->pitch);
      }
  };

  std::unique_ptr<ModuleProcessor> createProbe() {
    return std::make_unique<ProbeProcessor>();
  }

  const std::vector<ReadoutDescriptor> PROBE_READOUTS = {
    { .key = "pitch", .idleValue = IDLE },
    { .key = "peak", .kind = READOUT_KIND::PEAK },
  };

  // Модуль звука с показаниями, как будущий метр
  const ModuleDescriptor TEST_METER = {
    .type = "test.meter",
    .name = "Test meter",
    .inputs = { { "in", "In" } },
    .outputs = { { "out", "Out" } },
    .readouts = PROBE_READOUTS,
    .isAllowedInPoly = true,
    .createProcessor = createProbe,
  };

  // Голосовой модулятор с показаниями, как ENV
  const ModuleDescriptor TEST_PROBE = {
    .type = "test.probe",
    .name = "Test probe",
    .modOutputs = { { "out", "Out", MOD_POLARITY::UNIPOLAR } },
    .readouts = PROBE_READOUTS,
    .isAllowedInPoly = true,
    .isVoiceModulator = true,
    .createProcessor = createProbe,
  };

  NoteAddress note(int16_t key) {
    return { -1, 0, 0, key };
  }

  struct ReadoutFixture {
    ModuleRegistry registry;
    std::unique_ptr<SynthModel> model;
    Engine engine;
    std::vector<float> left = std::vector<float>(BLOCK); // Заранее: тест выделения памяти считает и сам тест
    std::vector<float> right = std::vector<float>(BLOCK);

    ReadoutFixture() {
      REQUIRE(addAllModules(this->registry).has_value());
      REQUIRE(this->registry.add(&TEST_METER).has_value());
      REQUIRE(this->registry.add(&TEST_PROBE).has_value());

      this->model = std::make_unique<SynthModel>(&this->registry);
      this->engine.prepare(SAMPLE_RATE);
    }

    ModuleId add(const std::string& type, std::optional<ModuleId> owner = std::nullopt) {
      const CommandResult result = this->model->apply(AddModule{ type, owner });

      REQUIRE(result.has_value());

      return **result;
    }

    void set(ModuleId id, const std::string& parameter, float value) {
      REQUIRE(this->model->apply(SetParameter{ id, parameter, value }).has_value());
    }

    void connect(ModuleId from, ModuleId to) {
      REQUIRE(this->model->apply(Connect{ { from, "out", to, "in" } }).has_value());
    }

    void route(ModuleId source, ModuleId target, const std::string& parameter, float depth = 0.1f) {
      REQUIRE(this->model->apply(AddRoute{ { { source, "out" }, { target, parameter }, depth } }).has_value());
    }

    ModuleId getVoiceOutput(ModuleId generator) const {
      for (const auto& [id, module] : this->model->getModules()) {
        if (module.owner == generator && module.descriptor->role == MODULE_ROLE::OUTPUT) {
          return id;
        }
      }

      FAIL("У генератора нет выхода голоса");
      return 0;
    }

    /**
     * Генератор с осциллятором, подключённый к выходу. Возвращает ID генератора и осциллятора
     */
    std::pair<ModuleId, ModuleId> addGenerator() {
      const ModuleId generator = this->add("generator");
      const ModuleId osc = this->add("oscillator", generator);

      this->connect(osc, this->getVoiceOutput(generator));
      this->connect(generator, this->model->getOutputId());

      return { generator, osc };
    }

    void apply() {
      this->engine.applyModel(*this->model);
    }

    void run(uint32_t frames) {
      for (uint32_t done = 0; done < frames; done += BLOCK) {
        this->engine.process(this->left.data(), this->right.data(), std::min(BLOCK, frames - done));
      }
    }

    /**
     * Звук идёт параллельно с главным потоком: главный поток доделывает переходы, как в плагине
     */
    void runLive(uint32_t frames) {
      for (uint32_t done = 0; done < frames; done += BLOCK) {
        this->run(BLOCK);

        if (this->engine.takeUpdateRequest()) {
          this->engine.update();
        }
      }
    }

    float read(ModuleId module, const char* key) {
      const std::optional<float> value = this->engine.readReadout(module, key);

      REQUIRE(value.has_value());

      return *value;
    }
  };

  /**
   * ENV с ячейками показаний: продвигается напрямую, без движка
   */
  struct EnvReadouts {
    EnvProcessor env;
    std::vector<ParameterRamp> parameters;
    VoiceContext context = { REFERENCE_PITCH, 1.0f, 0.0f, true, true };
    ReadoutCell cells[2];

    EnvReadouts() {
      const auto ramp = [](float value) {
        return ParameterRamp{ value, value };
      };

      // Attack 10 мс, Hold 10 мс, Decay 20 мс, Sustain 0,5, Release 40 мс: 480, 480, 960 и 1920 кадров
      this->parameters = {
        ramp(envTime("attack", 0.01f)),
        ramp(envTime("hold", 0.01f)),
        ramp(envTime("decay", 0.02f)),
        ramp(0.5f),
        ramp(envTime("release", 0.04f)),
        {},
        {},
        {},
        {},
      };

      this->env.prepare(SAMPLE_RATE);
      this->env.reset();
    }

    float advance(uint32_t frames, float tempo = 120.0f) {
      float output = -1.0f;

      this->env.modulate({
        .frames = frames,
        .parameters = this->parameters.data(),
        .voice = &this->context,
        .tempo = tempo,
        .outputs = &output,
        .readouts = this->cells,
      });

      return output;
    }

    float position() const {
      return this->cells[0].value.load();
    }

    float value() const {
      return this->cells[1].value.load();
    }
  };
}

TEST_CASE("ENV показывает стадию с пройденной долей и своё значение (D-136)") {
  EnvReadouts env;

  env.advance(0);
  CHECK(env.position() == doctest::Approx(0.0f));
  CHECK(env.value() == doctest::Approx(0.0f));

  // Половина атаки
  const float output = env.advance(240);

  CHECK(env.value() == output);
  CHECK(env.position() == doctest::Approx(0.5f).epsilon(1e-3));
  CHECK(env.value() == doctest::Approx(0.5f).epsilon(1e-3));

  // Атака кончилась, половина Hold
  env.advance(480);
  CHECK(env.position() == doctest::Approx(1.5f).epsilon(1e-3));
  CHECK(env.value() == doctest::Approx(1.0f));

  // Hold кончился, половина спада: уровень 0,75
  env.advance(720);
  CHECK(env.position() == doctest::Approx(2.5f).epsilon(1e-3));
  CHECK(env.value() == doctest::Approx(0.75f).epsilon(1e-3));

  env.advance(960);
  CHECK(env.position() == doctest::Approx(3.0f));
  CHECK(env.value() == doctest::Approx(0.5f));

  // Половина отпускания
  env.context.gate = false;
  env.advance(960);
  CHECK(env.position() == doctest::Approx(4.5f).epsilon(1e-3));
  CHECK(env.value() == doctest::Approx(0.25f).epsilon(1e-3));

  env.advance(2000);
  CHECK(env.position() == ENV_POSITION_IDLE);
  CHECK(env.value() == 0.0f);
}

TEST_CASE("Отпускание посреди атаки: положение в отпускании, значение от текущего уровня") {
  EnvReadouts env;

  env.advance(240);
  env.context.gate = false;
  env.advance(960);

  CHECK(env.position() == doctest::Approx(4.5f).epsilon(1e-3));
  CHECK(env.value() == doctest::Approx(0.25f).epsilon(1e-3));
}

TEST_CASE("ENV без ячеек показаний звучит так же") {
  EnvReadouts withCells;
  EnvProcessor plain;

  plain.prepare(SAMPLE_RATE);
  plain.reset();

  for (int step = 0; step < 200; step++) {
    if (step == 120) {
      withCells.context.gate = false;
    }

    float output = -1.0f;

    plain.modulate({
      .frames = 32,
      .parameters = withCells.parameters.data(),
      .voice = &withCells.context,
      .tempo = 120.0f,
      .outputs = &output,
    });

    CHECK(withCells.advance(32) == output);
  }
}

TEST_CASE_FIXTURE(ReadoutFixture, "Показание голосового модулятора идёт от последней нажатой ноты (D-137)") {
  const auto [generator, osc] = this->addGenerator();
  const ModuleId probe = this->add("test.probe", generator);

  this->route(probe, osc, "level");
  this->apply();

  CHECK(this->read(probe, "pitch") == IDLE);

  this->engine.noteOn(note(KEY_C4), 1.0f);
  this->run(1024);
  CHECK(this->read(probe, "pitch") == KEY_C4);

  this->engine.noteOn(note(KEY_E4), 1.0f);
  this->run(1024);
  CHECK(this->read(probe, "pitch") == KEY_E4);

  // Поздняя нота отзвучала до конца, а ранняя ещё звучит: указатель переходит к ней
  this->engine.noteOff(note(KEY_E4));
  this->run(4096);
  CHECK(this->read(probe, "pitch") == KEY_C4);

  this->engine.noteOff(note(KEY_C4));
  this->run(4096);
  CHECK(this->read(probe, "pitch") == IDLE);
}

TEST_CASE_FIXTURE(ReadoutFixture, "Показание модуля звука в голосе тоже идёт от последней ноты, PEAK забирается чтением") {
  const ModuleId generator = this->add("generator");
  const ModuleId osc = this->add("oscillator", generator);
  const ModuleId meter = this->add("test.meter", generator);

  this->connect(osc, meter);
  this->connect(meter, this->getVoiceOutput(generator));
  this->connect(generator, this->model->getOutputId());
  this->apply();

  this->engine.noteOn(note(KEY_C4), 1.0f);
  this->engine.noteOn(note(KEY_E4), 1.0f);
  this->run(1024);

  CHECK(this->read(meter, "pitch") == KEY_E4);
  CHECK(this->read(meter, "peak") > 0.1f);
  CHECK(this->read(meter, "peak") == 0.0f);

  this->engine.noteOff(note(KEY_E4));
  this->run(4096);
  CHECK(this->read(meter, "pitch") == KEY_C4);

  this->engine.noteOff(note(KEY_C4));
  this->run(4096);
  CHECK(this->read(meter, "pitch") == IDLE);
}

TEST_CASE_FIXTURE(ReadoutFixture, "Общий модулятор: показания пишет главный граф, если он его считает, иначе генератор (D-145)") {
  const auto [generator, osc] = this->addGenerator();
  const ModuleId probe = this->add("test.probe");

  this->route(probe, osc, "level");
  this->apply();

  this->engine.noteOn(note(KEY_E4), 1.0f);
  this->run(1024);
  CHECK(this->read(probe, "pitch") == KEY_E4);

  // Модулятор влияет и на главный граф: его экземпляр там живёт последней нотой, но высоты ноты не знает
  const ModuleId amp = this->add("amp");

  REQUIRE(this->model->apply(Disconnect{ { generator, "out", this->model->getOutputId(), "in" } }).has_value());
  this->connect(generator, amp);
  this->connect(amp, this->model->getOutputId());
  this->route(probe, amp, "gain");
  this->apply();
  this->run(1024);

  CHECK(this->read(probe, "pitch") == REFERENCE_PITCH);
}

TEST_CASE_FIXTURE(ReadoutFixture, "Модуль, который план не исполняет, показывает покой") {
  const auto [generator, osc] = this->addGenerator();
  const ModuleId env = this->add("env", generator);

  // ENV ни на что не влияет, поэтому не считается
  this->apply();
  this->engine.noteOn(note(KEY_C4), 1.0f);
  this->run(1024);
  CHECK(this->read(env, ENV_POSITION_READOUT) == ENV_POSITION_IDLE);

  this->route(env, osc, "level");
  this->apply();
  this->run(1024);
  CHECK(this->read(env, ENV_POSITION_READOUT) >= 0.0f);
  CHECK(this->read(env, ENV_VALUE_READOUT) > 0.0f);

  // Маршрут убрали посреди ноты: указатель не замирает там, где ENV перестал считаться
  REQUIRE(this->model->apply(RemoveRoute{ { env, "out" }, { osc, "level" } }).has_value());
  this->apply();
  this->run(1024);
  CHECK(this->read(env, ENV_POSITION_READOUT) == ENV_POSITION_IDLE);
  CHECK(this->read(env, ENV_VALUE_READOUT) == 0.0f);
}

TEST_CASE_FIXTURE(ReadoutFixture, "Живой режим: модуль, переставший считаться, встаёт в покой после перехода") {
  const auto [generator, osc] = this->addGenerator();
  const ModuleId env = this->add("env", generator);

  this->route(env, osc, "level");
  this->engine.setLive(true);
  this->apply();
  this->engine.noteOn(note(KEY_C4), 1.0f);
  this->runLive(2048);
  REQUIRE(this->read(env, ENV_POSITION_READOUT) >= 0.0f);

  REQUIRE(this->model->apply(RemoveRoute{ { env, "out" }, { osc, "level" } }).has_value());
  this->apply();
  this->runLive(4096);
  CHECK(this->read(env, ENV_POSITION_READOUT) == ENV_POSITION_IDLE);

  this->engine.setLive(false);
}

TEST_CASE_FIXTURE(ReadoutFixture, "Отключённый модуль звука показывает покой") {
  const ModuleId generator = this->add("generator");
  const ModuleId osc = this->add("oscillator", generator);
  const ModuleId meter = this->add("test.meter", generator);

  this->connect(osc, meter);
  this->connect(meter, this->getVoiceOutput(generator));
  this->connect(generator, this->model->getOutputId());
  this->apply();
  this->engine.noteOn(note(KEY_C4), 1.0f);
  this->run(1024);
  REQUIRE(this->read(meter, "pitch") == KEY_C4);

  REQUIRE(this->model->apply(SetModuleEnabled{ meter, false }).has_value());
  this->apply();
  this->run(1024);
  CHECK(this->read(meter, "pitch") == IDLE);
}

TEST_CASE_FIXTURE(ReadoutFixture, "Остановка звука посреди ноты ставит показания в покой") {
  const auto [generator, osc] = this->addGenerator();
  const ModuleId env = this->add("env", generator);

  this->route(env, osc, "level");
  this->engine.setLive(true);
  this->apply();
  this->engine.noteOn(note(KEY_C4), 1.0f);
  this->runLive(2048);
  REQUIRE(this->read(env, ENV_POSITION_READOUT) >= 0.0f);

  this->engine.setLive(false);
  CHECK(this->read(env, ENV_POSITION_READOUT) == ENV_POSITION_IDLE);
}

TEST_CASE_FIXTURE(ReadoutFixture, "Нет модуля или показания — пусто") {
  const auto [generator, osc] = this->addGenerator();
  const ModuleId env = this->add("env", generator);

  this->apply();

  CHECK_FALSE(this->engine.readReadout(env, "missing").has_value());
  CHECK_FALSE(this->engine.readReadout(osc, "position").has_value());
  CHECK_FALSE(this->engine.readReadout(9999, "position").has_value());
}

TEST_CASE_FIXTURE(ReadoutFixture, "Показания не выделяют память в аудиопотоке (D-023)") {
  const auto [generator, osc] = this->addGenerator();
  const ModuleId env = this->add("env", generator);
  const ModuleId meter = this->add("test.meter");

  const ModuleId lfo = this->add("lfo", generator);
  this->set(lfo, "type", 1);
  this->route(lfo, osc, "fine");
  this->route(env, osc, "level");
  REQUIRE(this->model->apply(Disconnect{ { generator, "out", this->model->getOutputId(), "in" } }).has_value());
  this->connect(generator, meter);
  this->connect(meter, this->model->getOutputId());
  this->apply();
  this->run(BLOCK);

  const size_t before = getAllocationCount();

  for (int round = 0; round < 20; round++) {
    this->engine.noteOn(note((int16_t)(KEY_C4 + round % 12)), 1.0f);
    this->run(1024);
    this->engine.noteOff(note((int16_t)(KEY_C4 + round % 12)));
    this->run(1024);
  }

  CHECK(getAllocationCount() == before);
}

TEST_CASE("Таблица показаний: ячейка на показание, PEAK забирается чтением, смена типа даёт новые ячейки") {
  ModuleRegistry registry;

  REQUIRE(addAllModules(registry).has_value());
  REQUIRE(registry.add(&TEST_METER).has_value());

  SynthModel model(&registry);
  const CommandResult added = model.apply(AddModule{ "test.meter", std::nullopt });

  REQUIRE(added.has_value());

  const ModuleId meter = **added;
  ReadoutTable table;

  table.sync(model, nullptr);

  ReadoutCell* cells = table.find(meter);

  REQUIRE(cells != nullptr);
  CHECK(table.read(meter, "pitch") == IDLE);

  raiseReadout(cells, READOUT_PEAK, 0.5f);
  raiseReadout(cells, READOUT_PEAK, 0.25f);
  CHECK(table.read(meter, "peak") == 0.5f);
  CHECK(table.read(meter, "peak") == 0.0f);

  writeReadout(cells, READOUT_PITCH, 60.0f);
  CHECK(table.read(meter, "pitch") == 60.0f);
  CHECK(table.read(meter, "pitch") == 60.0f);

  // Модули без показаний ячеек не получают
  const CommandResult amp = model.apply(AddModule{ "amp", std::nullopt });

  REQUIRE(amp.has_value());
  table.sync(model, nullptr);
  CHECK(table.find(**amp) == nullptr);

  REQUIRE(model.apply(RemoveModule{ meter }).has_value());
  table.sync(model, nullptr);
  CHECK(table.find(meter) == nullptr);
}

TEST_CASE("Описание с повтором ключа показания или с лишними показаниями не проходит проверку") {
  ModuleDescriptor repeated = TEST_METER;

  repeated.readouts.push_back({ .key = "pitch" });
  CHECK_FALSE(validateModule(repeated).has_value());

  ModuleDescriptor tooMany = TEST_METER;

  tooMany.readouts.clear();

  for (uint32_t index = 0; index <= MAX_MODULE_READOUTS; index++) {
    tooMany.readouts.push_back({ .key = "r" + std::to_string(index) });
  }

  CHECK_FALSE(validateModule(tooMany).has_value());

  tooMany.readouts.pop_back();
  CHECK(validateModule(tooMany).has_value());
}

TEST_CASE_FIXTURE(ReadoutFixture, "Затухающий пресет не меняет показания нового ENV с тем же ID") {
  const auto [generator, osc] = this->addGenerator();
  const ModuleId env = this->add("env", generator);

  this->route(env, osc, "level");
  this->apply();
  this->engine.setLive(true);
  this->engine.noteOn(note(KEY_C4), 1.0f);
  this->runLive(2048);
  REQUIRE(this->read(env, ENV_POSITION_READOUT) >= 0.0f);

  REQUIRE(this->model->apply(RemoveRoute{ { env, "out" }, { osc, "level" } }).has_value());
  this->engine.replaceModel(*this->model);
  this->run(32);
  CHECK(this->read(env, ENV_POSITION_READOUT) == ENV_POSITION_IDLE);
  this->runLive(2048);
  CHECK(this->read(env, ENV_POSITION_READOUT) == ENV_POSITION_IDLE);
  this->engine.setLive(false);
}

TEST_CASE_FIXTURE(ReadoutFixture, "Classic FREE показывает фазу без нот и сбрасывает её при reset") {
  const ModuleId lfo = this->add("lfo");
  const auto [generator, osc] = this->addGenerator();

  this->route(lfo, osc, "level");
  this->set(lfo, "phase", 270);
  this->apply();
  this->run(9600);
  CHECK(this->read(lfo, LFO_PHASE_READOUT) == doctest::Approx(0.15f));
  this->engine.reset();
  CHECK(this->read(lfo, LFO_PHASE_READOUT) == 0.75f);
  this->run(2400);
  CHECK(this->read(lfo, LFO_PHASE_READOUT) == doctest::Approx(0.85f));

  REQUIRE(this->model->apply(RemoveRoute{ { lfo, "out" }, { osc, "level" } }).has_value());
  this->apply();
  this->run(256);
  CHECK(this->read(lfo, LFO_PHASE_READOUT) == IDLE);
}

TEST_CASE_FIXTURE(ReadoutFixture, "Classic ENV скрывает фазу в Delay последней ноты и удерживает правый край") {
  const auto [generator, osc] = this->addGenerator();
  const ModuleId lfo = this->add("lfo", generator);

  this->route(lfo, osc, "level");
  this->set(lfo, "mode", (float)LFO_MODE::ENV);
  this->set(lfo, "delay", 0.25f);
  this->apply();
  this->engine.noteOn(note(KEY_C4), 1.0f);
  this->run(48000);
  CHECK(this->read(lfo, LFO_PHASE_READOUT) == 1);
  this->engine.noteOn(note(KEY_E4), 1.0f);
  this->run(32);
  CHECK(this->read(lfo, LFO_PHASE_READOUT) == IDLE);
  this->run(9600);
  const float phase = this->read(lfo, LFO_PHASE_READOUT);
  CHECK(phase > 0);
  CHECK(phase < 0.41f);
  this->run(48000);
  CHECK(this->read(lfo, LFO_PHASE_READOUT) == 1);
  this->engine.reset();
  CHECK(this->read(lfo, LFO_PHASE_READOUT) == IDLE);
}

TEST_CASE("История сохраняет порядок после оборота кольца и не склеивает разные голоса") {
  ReadoutHistory history;
  for (int i = 0; i <= 700; i++) {
    history.push(1, i ? 1.0 / ReadoutHistory::INTERVALS : 0, (float)i);
  }

  const auto values = history.snapshot();
  REQUIRE(values);
  REQUIRE(values->size() == ReadoutHistory::INTERVALS + 1);
  for (size_t i = 0; i < values->size(); i++) {
    CHECK((*values)[i] == 700 - ReadoutHistory::INTERVALS + i);
  }

  history.push(2, 0, 0.5f);
  CHECK(history.snapshot().value() == std::vector<float>{ 0.5f });
  history.clear();
  CHECK(history.snapshot()->empty());
}

TEST_CASE_FIXTURE(ReadoutFixture, "Random: смена ноты, reset и замена плана очищают историю") {
  const auto [generator, osc] = this->addGenerator();
  const ModuleId lfo = this->add("lfo", generator);
  const auto size = [&] { return this->engine.readHistory(lfo, LFO_HISTORY_READOUT).value().size(); };

  this->set(lfo, "type", 1);
  this->route(lfo, osc, "level");
  this->apply();
  this->engine.setLive(true);
  this->engine.noteOn(note(KEY_C4), 1.0f);
  this->runLive(9600);
  CHECK(size() > 20);
  this->engine.noteOn(note(KEY_E4), 1.0f);
  this->run(32);
  CHECK(size() == 1);
  this->runLive(9600);
  this->engine.reset();
  CHECK(size() == 0);
  this->engine.noteOn(note(KEY_C4), 1.0f);
  this->runLive(9600);
  CHECK(size() > 20);
  REQUIRE(this->model->apply(RemoveRoute{ { lfo, "out" }, { osc, "level" } }).has_value());
  this->engine.replaceModel(*this->model);
  this->run(32);
  CHECK(size() == 0);
  this->runLive(2048);
  CHECK(size() == 0);
  this->engine.setLive(false);
}

TEST_CASE("История: параллельное чтение при оборотах кольца и сбросах (стресс-тест)") {
  ReadoutHistory history;
  std::atomic<bool> running = true;
  std::thread writer([&] {
    for (int i = 0; i < 500000; i++) {
      if (i % 1024 == 0) {
        history.clear();
      }

      history.push(1, i % 1024 ? 1.0 / ReadoutHistory::INTERVALS : 0, (float)i);
    }
    running = false;
  });

  bool valid = true;
  do {
    if (const auto snapshot = history.snapshot()) {
      for (size_t i = 1; i < snapshot->size(); i++) {
        valid = valid && (*snapshot)[i] == (*snapshot)[i - 1] + 1;
      }
    }
  } while (running);

  writer.join();
  CHECK(valid);
  CHECK(history.snapshot()->back() == 499999);
}

TEST_CASE("A-035: смена темпа сохраняет пройденную долю Hold и остаток шага для Decay") {
  for (const int bpm : { 60, 120, 240 }) {
    CAPTURE(bpm);
    EnvReadouts env;
    const float quarter = envStep("hold", "1/4");
    env.parameters[0] = {};
    env.parameters[1] = { quarter, quarter };
    env.parameters[2] = {};
    env.parameters[8] = { 1.0f, 1.0f };

    // Минимальная атака и половина четверти при 120 BPM.
    env.advance(48 + 12000);
    CHECK(env.position() == doctest::Approx(1.5f));

    const int remaining = 48000 * 30 / bpm;
    CHECK(env.advance(32, bpm) == 1.0f);
    CHECK(env.position() == doctest::Approx(1.5f + 16.0f / remaining));
    CHECK(env.advance(remaining - 40, bpm) == 1.0f);
    // Восемь кадров Hold и половина миллисекундного Decay.
    CHECK(env.advance(32, bpm) == doctest::Approx(0.75f));
    CHECK(env.position() == doctest::Approx(2.5f));
  }
}

TEST_CASE("A-035: в режиме ms Hold учитывает уже сыгранные кадры при правке времени") {
  EnvReadouts env;
  env.advance(480 + 240);
  const float longer = envTime("hold", 0.02f);
  env.parameters[1] = { longer, longer };
  env.advance(240, 60.0f);
  CHECK(env.position() == doctest::Approx(1.5f));
}

TEST_CASE("A-035: Engine завершает Hold на нужном шаге сетки при разных блоках хоста") {
  for (const int bpm : { 60, 120, 240 }) {
    for (const uint32_t block : { 7u, 128u }) {
      CAPTURE(bpm);
      CAPTURE(block);
      ReadoutFixture fixture;
      const auto [generator, osc] = fixture.addGenerator();
      const ModuleId env = fixture.add("env", generator);
      fixture.route(env, osc, "level");
      fixture.set(env, "sync", 1.0f);
      fixture.set(env, "attack", 0.0f);
      fixture.set(env, "hold", envStep("hold", "1/4"));
      fixture.set(env, "decay", 0.0f);
      fixture.apply();

      const auto render = [&](uint32_t frames) {
        for (uint32_t done = 0; done < frames; done += block) {
          fixture.run(std::min(block, frames - done));
        }
      };

      fixture.engine.noteOn(note(KEY_C4), 1.0f);
      render(12064);
      fixture.engine.setTempo(bpm);

      // После атаки прошло 12016 из 24000 кадров четверти при 120 BPM.
      const uint32_t remaining = (24000 - 12016) * 120 / bpm;
      render(remaining / 32 * 32);
      CHECK(fixture.read(env, ENV_VALUE_READOUT) == 1.0f);
      render(32);
      CHECK(fixture.read(env, ENV_VALUE_READOUT) < 1.0f);
    }
  }
}

TEST_CASE("A-037: первая нота после Sync получает переведённый Attack сразу") {
  for (const bool host : { false, true }) {
    for (const bool synced : { false, true }) {
      CAPTURE(host);
      CAPTURE(synced);
      ReadoutFixture fixture;
      const auto [generator, osc] = fixture.addGenerator();
      const ModuleId env = fixture.add("env", generator);
      fixture.route(env, osc, "level");
      fixture.set(env, "sync", synced ? 0.0f : 1.0f);
      fixture.set(env, "attack", synced ? envTime("attack", 1.0f / 96) : envStep("attack", "1/128T"));
      fixture.set(env, "sustain", 1.0f);
      if (host) {
        fixture.engine.setSlotTargets({ { env, 8 } });
      }

      fixture.apply();
      fixture.engine.setLive(true);
      fixture.run(1024);

      const float mode = synced ? 1.0f : 0.0f;
      if (host) {
        fixture.engine.setSlot(0, mode);
      } else {
        REQUIRE(fixture.model->apply(SetTimeSync{ env, "sync", mode, 120.0f }).has_value());
        fixture.apply();
      }

      fixture.engine.noteOn(note(KEY_C4), 1.0f);
      // 1/128T при 120 BPM занимает 500 кадров.
      fixture.run(32);
      CHECK(fixture.read(env, ENV_VALUE_READOUT) == doctest::Approx(32.0f / 500));
      fixture.run(448);
      CHECK(fixture.read(env, ENV_VALUE_READOUT) == doctest::Approx(480.0f / 500));
      fixture.run(32);
      CHECK(fixture.read(env, ENV_VALUE_READOUT) == 1.0f);
    }
  }
}

TEST_CASE("A-037: при смене Sync работающий LFO сохраняет частоту 2 Гц") {
  ReadoutFixture fixture;
  const auto [generator, osc] = fixture.addGenerator();
  const ModuleId lfo = fixture.add("lfo");
  fixture.route(lfo, osc, "level");
  fixture.engine.setSlotTargets({ { lfo, 2 }, { lfo, 1 } });
  fixture.apply();
  fixture.engine.setLive(true);
  fixture.run(960);
  CHECK(fixture.read(lfo, LFO_PHASE_READOUT) == doctest::Approx(0.04f));
  fixture.engine.setSlot(0, 1.0f);
  fixture.run(480);
  CHECK(fixture.read(lfo, LFO_PHASE_READOUT) == doctest::Approx(0.06f));
  REQUIRE(fixture.model->apply(SetTimeSync{ lfo, "sync", 1.0f, 120.0f }).has_value());
  fixture.apply();
  REQUIRE(fixture.model->apply(SetTimeSync{ lfo, "sync", 0.0f, 120.0f }).has_value());
  fixture.apply();
  fixture.run(480);
  CHECK(fixture.read(lfo, LFO_PHASE_READOUT) == doctest::Approx(0.08f));
}

TEST_CASE_FIXTURE(ReadoutFixture, "A-037: после Sync вклад Velocity в Attack применяется к новой базе") {
  const auto [generator, osc] = this->addGenerator();
  const ModuleId env = this->add("env", generator);
  this->route(env, osc, "level");
  REQUIRE(this->model->apply(AddRoute{ { { generator, "velocity" }, { env, "attack" }, 0.25f } }).has_value());
  this->set(env, "sync", 1.0f);
  this->set(env, "attack", envStep("attack", "1/128T"));
  this->apply();
  this->engine.setLive(true);
  this->run(1024);
  REQUIRE(this->model->apply(SetTimeSync{ env, "sync", 0.0f, 120.0f }).has_value());
  this->apply();
  this->engine.noteOn(note(KEY_C4), 1.0f);
  this->run(32);

  // На логарифмической шкале 1 мс…10 с четверть диапазона увеличивает время в 10 раз.
  CHECK(this->read(env, ENV_VALUE_READOUT) == doctest::Approx(32.0f / 5000));
}

TEST_CASE_FIXTURE(ReadoutFixture, "A-037: частые переключения Sync не меняют фазу LFO (стресс-тест)") {
  const auto [generator, osc] = this->addGenerator();
  const ModuleId lfo = this->add("lfo");
  this->route(lfo, osc, "level");
  this->apply();
  this->engine.setLive(true);
  SynthModel synced = *this->model;
  REQUIRE(synced.apply(SetTimeSync{ lfo, "sync", 1.0f, 120.0f }).has_value());

  std::thread audio([&] {
    this->run(320000);
  });

  for (int repeat = 0; repeat < 1000; repeat++) {
    this->engine.applyModel(synced);
    this->apply();
  }

  audio.join();
  // Обе шкалы задают 2 Гц, за 320000 кадров проходят 13 и 1/3 периода.
  CHECK(this->read(lfo, LFO_PHASE_READOUT) == doctest::Approx(1.0f / 3).epsilon(1e-5));
}

TEST_CASE("A-024: reset перематывает Rand и FREE даже без генератора в звуковом графе") {
  for (const bool disconnect : { false, true }) {
    for (const float random : { 0.0f, 100.0f }) {
      CAPTURE(disconnect);
      CAPTURE(random);
      ReadoutFixture fixture;
      const auto [generator, osc] = fixture.addGenerator();
      const ModuleId lfo = fixture.add("lfo", generator);
      const ModuleId output = fixture.model->getOutputId();
      fixture.set(osc, "wave", 1.0f);
      fixture.set(osc, "rand", random);
      fixture.set(lfo, "mode", (float)LFO_MODE::FREE);
      fixture.route(lfo, osc, "level", random == 0.0f ? 0.4f : 0.0f);
      fixture.apply();

      const auto render = [&] {
        fixture.engine.noteOn(note(KEY_C4), 1.0f);
        std::vector<float> samples(4800);
        std::vector<float> right(samples.size());
        fixture.engine.process(samples.data(), right.data(), samples.size());
        CHECK(fixture.read(lfo, LFO_PHASE_READOUT) == doctest::Approx(0.2f));
        return samples;
      };

      const auto first = render();
      if (disconnect) {
        REQUIRE(fixture.model->apply(Disconnect{ { generator, "out", output, "in" } }).has_value());
      } else {
        REQUIRE(fixture.model->apply(SetModuleEnabled{ generator, false }).has_value());
      }
      fixture.apply();

      const size_t before = getThreadMemoryOperations();
      fixture.engine.reset();
      const size_t after = getThreadMemoryOperations();
      CHECK(after == before);

      if (disconnect) {
        fixture.connect(generator, output);
      } else {
        REQUIRE(fixture.model->apply(SetModuleEnabled{ generator, true }).has_value());
      }
      fixture.apply();
      const auto second = render();
      CHECK((first == second));
    }
  }
}
