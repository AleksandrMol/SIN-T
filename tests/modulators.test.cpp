#include <doctest/doctest.h>

#include "./lfoTime.h"
#include "../engine/moduleCatalog/moduleCatalog.h"
#include "../engine/preset/preset.h"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <vector>

#include "../engine/builtinModules/builtinModules.h"
#include "../engine/env/envProcessor.h"
#include "./envTime.h"

namespace {
  constexpr float SAMPLE_RATE = 48000.0f;
  constexpr float TOLERANCE = 1e-3f;

  /**
   * ENV с заданными параметрами: продвигается напрямую, без движка
   */
  struct EnvFixture {
    EnvProcessor env;
    std::vector<ParameterRamp> parameters;
    VoiceContext context = { REFERENCE_PITCH, 1.0f, 0.0f, true, true };
    float tempo = 120.0f;

    EnvFixture() {
      this->env.prepare(SAMPLE_RATE);
      this->setParameters(0.01f, 0.02f, 0.5f, 0.04f);
      this->env.reset();
    }

    /**
     * Времена в секундах режима ms
     */
    void setParameters(float attack, float decay, float sustain, float release, float hold = 0.0f) {
      const auto ramp = [](float value) {
        return ParameterRamp{ value, value };
      };

      this->parameters = {
        ramp(envTime("attack", attack)),
        ramp(envTime("hold", hold)),
        ramp(envTime("decay", decay)),
        ramp(sustain),
        ramp(envTime("release", release)),
        {},
        {},
        {},
        {},
      };
    }

    void setCurves(float attack, float decay, float release) {
      this->parameters[5] = { attack, attack };
      this->parameters[6] = { decay, decay };
      this->parameters[7] = { release, release };
    }

    /**
     * Режим BPM: времена — положения ручек, ступени задаёт вызывающий
     */
    void setSynced(float attack, float hold, float decay, float release) {
      this->parameters[0] = { attack, attack };
      this->parameters[1] = { hold, hold };
      this->parameters[2] = { decay, decay };
      this->parameters[4] = { release, release };
      this->parameters[8] = { 1.0f, 1.0f };
    }

    float advance(uint32_t frames) {
      float output = -1.0f;

      this->env.modulate({
        .frames = frames,
        .parameters = this->parameters.data(),
        .voice = &this->context,
        .tempo = this->tempo,
        .outputs = &output,
      });

      return output;
    }

    void release() {
      this->context.gate = false;
    }
  };

  /**
   * LFO с заданными параметрами: продвигается напрямую, без движка
   */
  struct LfoFixture {
    LfoProcessor lfo;
    std::vector<ParameterRamp> parameters;
    VoiceContext context = { REFERENCE_PITCH, 1.0f, 0.0f, true, true };
    float tempo = 120.0f;

    LfoFixture() {
      this->lfo.prepare(SAMPLE_RATE);
      this->setParameters(0.0f, 1.0f);
    }

    void setParameters(float wave, float waveRate, bool synced = false) {
      const float rate = synced ? waveRate : lfoRate(waveRate);
      const float sync = synced ? 1.0f : 0.0f;

      this->parameters = { { wave, wave }, { rate, rate }, { sync, sync }, {}, {}, {}, {}, {}, {}, {} };
    }

    void random(LFO_MODE mode, float smooth) {
      const auto& scale = *findByKey(LFO_DESCRIPTOR.parameters, "rate")->timeScale;

      this->setParameters(2, parseTime(scale, "1/4", true).value(), true);
      this->parameters[5].end = 1;
      this->parameters[6].end = (float)mode;
      this->parameters[8].end = 1;
      this->parameters[9].end = smooth;
    }

    float advance(uint32_t frames, ReadoutCell* cells = nullptr) {
      float output = -2.0f;

      this->lfo.modulate({
        .frames = frames,
        .parameters = this->parameters.data(),
        .voice = &this->context,
        .tempo = this->tempo,
        .outputs = &output,
        .readouts = cells,
      });

      return output;
    }

    /**
     * Сколько раз пила прошла полный период за заданное время
     */
    int countCycles(uint32_t frames) {
      int cycles = 0;
      float previous = this->advance(0);

      for (uint32_t done = 0; done < frames; done += 32) {
        const float value = this->advance(32);

        cycles += value < previous ? 1 : 0;
        previous = value;
      }

      return cycles;
    }
  };
}

TEST_CASE("ENV проходит attack, decay и sustain за заданное время (D-049)") {
  EnvFixture fixture;

  // Attack 10 мс, decay 20 мс от 1 до 0,5
  CHECK(fixture.advance(0) == 0.0f);
  CHECK(fixture.advance(240) == doctest::Approx(0.5f).epsilon(TOLERANCE));
  CHECK(fixture.advance(240) == doctest::Approx(1.0f).epsilon(TOLERANCE));
  CHECK(fixture.advance(480) == doctest::Approx(0.75f).epsilon(TOLERANCE));
  CHECK(fixture.advance(480) == doctest::Approx(0.5f).epsilon(TOLERANCE));
  CHECK(fixture.advance(4800) == 0.5f);
  CHECK_FALSE(fixture.env.isFinished());
}

TEST_CASE("ENV за один шаг проходит несколько стадий и не теряет остаток кадров") {
  EnvFixture fixture;

  // 480 кадров attack, остальные 480 — половина decay
  CHECK(fixture.advance(960) == doctest::Approx(0.75f).epsilon(TOLERANCE));
  CHECK(fixture.advance(480) == doctest::Approx(0.5f).epsilon(TOLERANCE));
}

TEST_CASE("Release линейно спадает до нуля за заданное время и завершает ENV (D-049)") {
  EnvFixture fixture;

  fixture.advance(2000);
  fixture.release();

  CHECK_FALSE(fixture.env.isFinished());
  CHECK(fixture.advance(960) == doctest::Approx(0.25f).epsilon(TOLERANCE));
  CHECK_FALSE(fixture.env.isFinished());
  CHECK(fixture.advance(900) > 0.0f);
  CHECK_FALSE(fixture.env.isFinished());
  CHECK(fixture.advance(100) == 0.0f);
  CHECK(fixture.env.isFinished());
  CHECK(fixture.advance(100) == 0.0f);
}

TEST_CASE("Release из attack идёт от текущего уровня, а его время не зависит от уровня") {
  EnvFixture fixture;

  fixture.advance(120);
  fixture.release();

  CHECK(fixture.advance(960) == doctest::Approx(0.125f).epsilon(TOLERANCE));
  CHECK_FALSE(fixture.env.isFinished());
  CHECK(fixture.advance(960) == 0.0f);
  CHECK(fixture.env.isFinished());
}

TEST_CASE("Отпускание с нулевого уровня сразу завершает ENV") {
  EnvFixture fixture;

  fixture.release();

  CHECK(fixture.advance(1) == 0.0f);
  CHECK(fixture.env.isFinished());
}

TEST_CASE("Нулевой шаг выдаёт уровень и не двигает ENV") {
  EnvFixture fixture;

  const float level = fixture.advance(100);

  CHECK(fixture.advance(0) == level);
  CHECK(fixture.advance(0) == level);
}

TEST_CASE("Новый ENV ещё не запущен и считается завершённым") {
  EnvProcessor env;

  CHECK(env.isFinished());
}

TEST_CASE("Сброс перезапускает ENV с нуля") {
  EnvFixture fixture;

  fixture.advance(2000);
  fixture.release();
  fixture.advance(4800);

  REQUIRE(fixture.env.isFinished());

  fixture.context.gate = true;
  fixture.env.reset();

  CHECK_FALSE(fixture.env.isFinished());
  CHECK(fixture.advance(0) == 0.0f);
  CHECK(fixture.advance(240) == doctest::Approx(0.5f).epsilon(TOLERANCE));
}

TEST_CASE("Sustain равный единице: decay сразу переходит к удержанию") {
  EnvFixture fixture;

  fixture.setParameters(0.01f, 0.02f, 1.0f, 0.04f);

  CHECK(fixture.advance(4800) == 1.0f);
}

TEST_CASE("Sustain следует за модуляцией, в том числе вверх") {
  EnvFixture fixture;

  fixture.advance(4800);
  fixture.setParameters(0.01f, 0.02f, 0.8f, 0.04f);

  CHECK(fixture.advance(32) == 0.8f);

  fixture.setParameters(0.01f, 0.02f, 0.3f, 0.04f);

  CHECK(fixture.advance(32) == 0.3f);
}

TEST_CASE("Sustain, поднятый во время decay выше уровня, останавливает спад") {
  EnvFixture fixture;

  fixture.advance(720);
  fixture.setParameters(0.01f, 0.02f, 0.95f, 0.04f);

  CHECK(fixture.advance(32) == 0.95f);
}

TEST_CASE("Выход ENV не зависит от длины шага") {
  EnvFixture coarse;
  EnvFixture fine;

  coarse.advance(3200);

  float level = 0.0f;

  for (int chunk = 0; chunk < 100; chunk++) {
    level = fine.advance(32);
  }

  CHECK(level == doctest::Approx(coarse.advance(0)).epsilon(TOLERANCE));
}

TEST_CASE("Время ENV не зависит от частоты дискретизации") {
  EnvFixture fixture;

  fixture.env.prepare(SAMPLE_RATE * 2.0f);

  CHECK(fixture.advance(480) == doctest::Approx(0.5f).epsilon(TOLERANCE));
}

TEST_CASE("Кривая стадии меняет форму, но не время (D-049)") {
  EnvFixture linear;
  EnvFixture fast;
  EnvFixture slow;

  fast.setCurves(1.0f, 0.0f, 0.0f);
  slow.setCurves(-1.0f, 0.0f, 0.0f);

  const float linearHalf = linear.advance(240);
  const float fastHalf = fast.advance(240);
  const float slowHalf = slow.advance(240);

  CHECK(fastHalf > linearHalf);
  CHECK(slowHalf < linearHalf);
  CHECK(fastHalf == doctest::Approx(std::pow(0.5f, 0.25f)));
  CHECK(slowHalf == doctest::Approx(std::pow(0.5f, 4.0f)));

  // Конец стадии в то же время: 10 мс при любой кривой
  CHECK(fast.advance(240) == doctest::Approx(1.0f));
  CHECK(slow.advance(240) == doctest::Approx(1.0f));
}

TEST_CASE("Кривая decay: быстрая проходит путь раньше, время и sustain те же (D-049)") {
  EnvFixture linear;
  EnvFixture fast;

  fast.setCurves(0.0f, 1.0f, 0.0f);

  linear.advance(480);
  fast.advance(480);

  const float linearMiddle = linear.advance(480);
  const float fastMiddle = fast.advance(480);

  CHECK(fastMiddle < linearMiddle);
  CHECK(fastMiddle > 0.5f);

  CHECK(linear.advance(480) == doctest::Approx(0.5f));
  CHECK(fast.advance(480) == doctest::Approx(0.5f));
}

TEST_CASE("Кривая release: спад с тем же концом и временем (D-049)") {
  EnvFixture linear;
  EnvFixture fast;

  fast.setCurves(0.0f, 0.0f, 1.0f);

  linear.advance(4800);
  fast.advance(4800);
  linear.release();
  fast.release();

  const float linearMiddle = linear.advance(960);
  const float fastMiddle = fast.advance(960);

  CHECK(fastMiddle < linearMiddle);
  CHECK(fastMiddle > 0.0f);

  CHECK(linear.advance(960) == 0.0f);
  CHECK(fast.advance(960) == 0.0f);
  CHECK(fast.env.isFinished());
}

TEST_CASE("Отпускание на изогнутой стадии не даёт скачка (D-049)") {
  EnvFixture fixture;

  fixture.setCurves(1.0f, 0.0f, 0.0f);

  const float heard = fixture.advance(120);

  CHECK(heard > 0.5f);

  fixture.release();

  // Первый сэмпл спада продолжается с услышанного уровня, а не с линейного
  CHECK(fixture.advance(1) == doctest::Approx(heard).epsilon(0.01));
}

TEST_CASE("Изогнутые стадии стыкуются: на границах нет скачка (D-049)") {
  EnvFixture fixture;

  fixture.setCurves(0.7f, -0.6f, 0.4f);

  float previous = fixture.advance(1);

  for (uint32_t frame = 1; frame < 2400; frame++) {
    const float current = fixture.advance(1);

    CHECK(std::fabs(current - previous) < 0.25f);
    previous = current;
  }
}

TEST_CASE("Кривая при sustain 1: decay некуда спадать, деления на ноль нет") {
  EnvFixture fixture;

  fixture.setParameters(0.01f, 0.02f, 1.0f, 0.04f);
  fixture.setCurves(0.0f, 1.0f, 0.0f);

  CHECK(fixture.advance(4800) == 1.0f);
}

TEST_CASE("Attack заканчивается ровно на конце шага при sustain 1: decay с кривой не даёт NaN") {
  EnvFixture fixture;

  // 1024 кадра: шаг уровня точно представим, поэтому кадров после attack не остаётся
  fixture.setParameters(1024.0f / SAMPLE_RATE, 0.02f, 1.0f, 0.04f);
  fixture.setCurves(0.0f, 1.0f, 0.0f);

  CHECK(fixture.advance(1024) == 1.0f);
}

TEST_CASE("Параметры кривых ENV линейны по умолчанию: старые пресеты звучат как раньше (D-049)") {
  const auto findParameter = [](const char* key) {
    for (const ParameterDescriptor& parameter : ENV_DESCRIPTOR.parameters) {
      if (parameter.key == key) {
        return parameter.defaultValue;
      }
    }

    return -100.0f;
  };

  CHECK(findParameter("attackCurve") == 0.0f);
  CHECK(findParameter("decayCurve") == 0.0f);
  CHECK(findParameter("releaseCurve") == 0.0f);
}

TEST_CASE("Hold держит вершину заданное время, потом идёт decay (D-132)") {
  EnvFixture fixture;

  // Attack 10 мс, hold 20 мс, decay 20 мс от 1 до 0,5
  fixture.setParameters(0.01f, 0.02f, 0.5f, 0.04f, 0.02f);

  CHECK(fixture.advance(480) == doctest::Approx(1.0f).epsilon(TOLERANCE));
  CHECK(fixture.advance(470) == 1.0f);
  CHECK(fixture.advance(470) == 1.0f);
  CHECK(fixture.advance(20 + 480) == doctest::Approx(0.75f).epsilon(TOLERANCE));
  CHECK(fixture.advance(480) == doctest::Approx(0.5f).epsilon(TOLERANCE));
}

TEST_CASE("Hold не зависит от длины шага: остаток кадров переходит в decay") {
  const auto render = [](uint32_t step) {
    EnvFixture fixture;
    std::vector<float> result;

    fixture.setParameters(0.01f, 0.02f, 0.5f, 0.04f, 0.015f);

    for (uint32_t done = 0; done < 4800; done += step) {
      result.push_back(fixture.advance(step));
    }

    return result;
  };

  const std::vector<float> small = render(32);
  const std::vector<float> large = render(960);

  for (size_t index = 0; index < large.size(); index++) {
    CHECK(large[index] == doctest::Approx(small[(index + 1) * 30 - 1]).epsilon(1e-4));
  }
}

TEST_CASE("Отпускание во время Hold спадает от вершины за время release") {
  EnvFixture fixture;

  fixture.setParameters(0.01f, 0.02f, 0.5f, 0.04f, 1.0f);
  fixture.advance(480 + 4800);
  fixture.release();

  CHECK(fixture.advance(960) == doctest::Approx(0.5f).epsilon(TOLERANCE));
  CHECK(fixture.advance(960) == 0.0f);
  CHECK(fixture.env.isFinished());
}

TEST_CASE("Режим BPM: время стадий — доли такта, следует темпу (D-138)") {
  EnvFixture fixture;

  // Attack 1/16 при 120 BPM — 125 мс, 6000 кадров
  fixture.setSynced(envStep("attack", "1/16"), envStep("hold", "0"), envStep("decay", "1/8"), envStep("release", "1/4"));

  CHECK(fixture.advance(3000) == doctest::Approx(0.5f).epsilon(TOLERANCE));
  CHECK(fixture.advance(3000) == doctest::Approx(1.0f).epsilon(TOLERANCE));

  // Decay 1/8 — 250 мс: половина пути за 6000 кадров
  CHECK(fixture.advance(6000) == doctest::Approx(0.75f).epsilon(TOLERANCE));

  // Темп вдвое ниже — стадии вдвое длиннее
  EnvFixture slow;

  slow.tempo = 60.0f;
  slow.setSynced(envStep("attack", "1/16"), envStep("hold", "0"), envStep("decay", "1/8"), envStep("release", "1/4"));

  CHECK(slow.advance(3000) == doctest::Approx(0.25f).epsilon(TOLERANCE));
}

TEST_CASE("Режим BPM: Hold в долях такта, ступень «0» — без задержки (D-142)") {
  EnvFixture fixture;

  // Hold 1/32 при 120 BPM — 62,5 мс, 3000 кадров. Attack «0» — 1 мс, 48 кадров
  fixture.setSynced(envStep("attack", "0"), envStep("hold", "1/32"), envStep("decay", "1/8"), envStep("release", "1/4"));

  CHECK(fixture.advance(48) == doctest::Approx(1.0f).epsilon(TOLERANCE));
  CHECK(fixture.advance(2990) == 1.0f);
  CHECK(fixture.advance(10 + 6000) == doctest::Approx(0.75f).epsilon(TOLERANCE));
}

TEST_CASE("Формы волны LFO (D-050)") {
  const uint32_t quarter = (uint32_t)(SAMPLE_RATE / 4.0f);
  LfoFixture fixture;

  SUBCASE("Синус") {
    CHECK(fixture.advance(0) == 0.0f);
    CHECK(fixture.advance(quarter) == doctest::Approx(1.0f));
    CHECK(fixture.advance(quarter) == doctest::Approx(0.0f).epsilon(TOLERANCE));
    CHECK(fixture.advance(quarter) == doctest::Approx(-1.0f));
  }

  SUBCASE("Треугольник") {
    fixture.setParameters(1.0f, 1.0f);

    CHECK(fixture.advance(0) == 0.0f);
    CHECK(fixture.advance(quarter / 2) == doctest::Approx(0.5f));
    CHECK(fixture.advance(quarter / 2) == doctest::Approx(1.0f));
    CHECK(fixture.advance(quarter) == doctest::Approx(0.0f));
    CHECK(fixture.advance(quarter) == doctest::Approx(-1.0f));
    CHECK(fixture.advance(quarter / 2) == doctest::Approx(-0.5f));
  }

  SUBCASE("Пила") {
    fixture.setParameters(2.0f, 1.0f);

    CHECK(fixture.advance(0) == -1.0f);
    CHECK(fixture.advance(quarter) == doctest::Approx(-0.5f));
    CHECK(fixture.advance(quarter) == doctest::Approx(0.0f));
    CHECK(fixture.advance(quarter) == doctest::Approx(0.5f));
  }

  SUBCASE("Меандр") {
    fixture.setParameters(3.0f, 1.0f);

    CHECK(fixture.advance(0) == 1.0f);
    CHECK(fixture.advance(quarter) == 1.0f);
    CHECK(fixture.advance(quarter + 1) == -1.0f);
    CHECK(fixture.advance(quarter) == -1.0f);
  }
}

TEST_CASE("Rate задаёт частоту LFO, а без Sync темп не влияет") {
  LfoFixture fixture;

  fixture.setParameters(2.0f, 10.0f);
  fixture.tempo = 60.0f;

  CHECK(std::abs(fixture.countCycles((uint32_t)SAMPLE_RATE) - 10) <= 1);
}

TEST_CASE("Rate в BPM следует за сменой темпа без сброса фазы (D-150)") {
  LfoFixture fixture;
  const auto& scale = *findByKey(LFO_DESCRIPTOR.parameters, "rate")->timeScale;

  fixture.setParameters(2.0f, parseTime(scale, "1/4", true).value(), true);
  fixture.tempo = 0.0f;
  CHECK(fixture.advance(6000) == doctest::Approx(-0.5f));
  fixture.tempo = 240.0f;
  CHECK(fixture.advance(6000) == doctest::Approx(0.5f));
}

TEST_CASE("Сброс возвращает LFO к началу волны, нулевой шаг фазу не двигает") {
  LfoFixture fixture;

  const float value = fixture.advance(1000);

  CHECK(value != 0.0f);
  CHECK(fixture.advance(0) == value);

  fixture.lfo.reset();

  CHECK(fixture.advance(0) == 0.0f);
}

TEST_CASE("Частота LFO не зависит от частоты дискретизации") {
  LfoFixture fixture;

  fixture.lfo.prepare(SAMPLE_RATE * 2.0f);
  fixture.setParameters(2.0f, 10.0f);

  CHECK(std::abs(fixture.countCycles((uint32_t)(SAMPLE_RATE * 2.0f)) - 10) <= 1);
}

TEST_CASE("Самая низкая частота LFO не теряет фазу") {
  LfoFixture fixture;

  fixture.setParameters(2.0f, 0.01f);

  float value = 0.0f;

  // 25 секунд из 100: четверть периода пилы
  for (uint32_t chunk = 0; chunk < 37500; chunk++) {
    value = fixture.advance(32);
  }

  CHECK(value == doctest::Approx(-0.5f).epsilon(TOLERANCE));
}

TEST_CASE("Описания ENV и LFO задают вид модулятора (D-048)") {
  CHECK(ENV_DESCRIPTOR.isVoiceModulator);
  CHECK_FALSE(LFO_DESCRIPTOR.isVoiceModulator);
  CHECK(ENV_DESCRIPTOR.isAllowedInPoly);
  CHECK(LFO_DESCRIPTOR.isAllowedInPoly);
  CHECK(ENV_DESCRIPTOR.modOutputs[0].polarity == MOD_POLARITY::UNIPOLAR);
  CHECK(LFO_DESCRIPTOR.modOutputs[0].polarity == MOD_POLARITY::BIPOLAR);
  CHECK(GENERATOR_DESCRIPTOR.modOutputs[0].key == "velocity");
  CHECK(GENERATOR_DESCRIPTOR.modOutputs[0].polarity == MOD_POLARITY::UNIPOLAR);
}

TEST_CASE("Rate растёт от длинного периода к короткому, без нулевой ступени (D-150)") {
  const auto& rate = *findByKey(LFO_DESCRIPTOR.parameters, "rate")->timeScale;
  const auto& delay = *findByKey(LFO_DESCRIPTOR.parameters, "delay")->timeScale;

  CHECK(countTimeSteps(rate) == 39);
  CHECK(countTimeSteps(delay) == 40);
  CHECK(formatTime(rate, 0.0f, true) == "32 bars D");
  CHECK(formatTime(rate, 1.0f, true) == "1/128T");
  CHECK_FALSE(parseTime(rate, "0", true));
  CHECK_FALSE(parseTime(rate, "2 ms", false));
  CHECK(parseTime(rate, "2 Hz", false) == lfoRate(2.0f));
  CHECK(formatTime(rate, 0.0f, false) == "0.01 Hz");
  CHECK(formatTime(rate, 1.0f, false) == "50.00 Hz");
  CHECK(convertTimeMode(rate, 1.0f, false, 120.0f) == 1.0f);
  CHECK(convertTimeMode(rate, 0.0f, false, 60.0f) == 0.0f);
  CHECK(convertTimeMode(delay, 1.0f, false, 120.0f) == 1.0f);
  CHECK(toSeconds(delay, 1.0f, false, 120.0f) == doctest::Approx(30.0f));

  for (size_t step = 0; step < 39; step++) {
    const float position = getTimeStepPosition(rate, step);
    const float period = toSeconds(rate, position, true, 120.0f);

    CHECK(period == toSeconds(delay, getTimeStepPosition(delay, 39 - step), true, 120.0f));
    CHECK(parseTime(rate, formatTime(rate, position, true), true) == position);
    CHECK(findTimePosition(rate, period, true, 120.0f) == position);
  }
}

TEST_CASE("Classic: шесть редактируемых шаблонов и независимые края (D-153)") {
  for (int wave = 0; wave < (int)LFO_WAVE::CUSTOM; wave++) {
    CHECK(isValidLfoShape(getLfoTemplate((LFO_WAVE)wave)));
  }

  const auto& sine = getLfoTemplate(LFO_WAVE::SINE);
  const auto& square = getLfoTemplate(LFO_WAVE::SQUARE);
  const auto& down = getLfoTemplate(LFO_WAVE::SAW_DOWN);

  CHECK(sampleLfoShape(sine, 0.125) == doctest::Approx(0.5 + std::sqrt(0.125)));
  CHECK(sampleLfoShape(square, 0.499999) == 1);
  CHECK(sampleLfoShape(square, 0.5) == 0);
  CHECK(sampleLfoShape(down, 0) == 1);
  CHECK(sampleLfoShape(down, 1) == 0);
  CHECK(sampleLfoShape(getLfoTemplate(LFO_WAVE::FLAT), 0.7) == 0.5);

  const LfoShape jumps = { { 0, 0 }, { 0, 1 }, { 0.5f, 0 }, { 0.5f, 1 }, { 0.5f, 0.25f }, { 1, 0 }, { 1, 1 } };

  CHECK(isValidLfoShape(jumps));
  CHECK(sampleLfoShape(jumps, 0) == 1);
  CHECK(sampleLfoShape(jumps, 0.5) == 0.25);
  CHECK(sampleLfoShape(jumps, 1) == 1);
}

TEST_CASE("Classic: скачок меандра и начало нового цикла без сглаживания формы") {
  LfoFixture fixture;

  fixture.setParameters((float)LFO_WAVE::SQUARE, 1);
  fixture.parameters[5] = { 1, 1 };
  CHECK(fixture.advance(0) == 1);
  CHECK(fixture.advance(24001) == 0);
  CHECK(fixture.advance(24000) == 1);
}

TEST_CASE("Classic: 64 узла сохраняются в пресете и буфере, неверная правка отклоняется") {
  ModuleRegistry registry;
  REQUIRE(addAllModules(registry).has_value());
  SynthModel model(&registry);
  const ModuleId id = **model.apply(AddModule{ "lfo" });
  LfoShape shape;

  for (size_t i = 0; i < MAX_LFO_NODES; i++) {
    shape.push_back({ (float)i / (MAX_LFO_NODES - 1), (float)(i % 2), i % 2 ? -2.0f : 2.0f });
  }

  REQUIRE(model.apply(SetLfoShape{ id, shape }));
  REQUIRE(model.apply(SetParameter{ id, "polarity", 1 }));
  REQUIRE(model.apply(SetParameter{ id, "type", 1 }));
  REQUIRE(model.apply(SetParameter{ id, "smooth", 37.5f }));
  const auto loaded = loadModel(&registry, saveModel(model));

  REQUIRE(loaded);
  CHECK(loaded->findModule(id)->lfoShape == shape);
  CHECK(loaded->findModule(id)->parameters.at("type") == 1);
  CHECK(loaded->findModule(id)->parameters.at("smooth") == 37.5f);
  CHECK(loaded->findModule(id)->parameters.at("wave") == (float)LFO_WAVE::CUSTOM);
  CHECK(loaded->findModule(id)->parameters.at("polarity") == 1);
  const auto fragment = copyFragment(model, { id });
  const auto copied = loadFragment(&registry, saveFragment(fragment));

  REQUIRE(copied);
  CHECK(*copied == fragment);

  auto large = shape;
  large.push_back({ 1, 0 });
  CHECK_FALSE(model.apply(SetLfoShape{ id, large }));
  CHECK_FALSE(model.apply(SetLfoShape{ id, {} }));
  CHECK_FALSE(model.apply(SetLfoShape{ id, { { 0, 0 }, { 0.7f, 1 }, { 0.3f, 0 }, { 1, 1 } } }));
  CHECK_FALSE(model.apply(SetLfoShape{ id, { { 0, 0, 2.01f }, { 1, 1 } } }));
  CHECK_FALSE(model.apply(SetLfoShape{ id, { { 0, NAN }, { 1, 1 } } }));
  CHECK_FALSE(model.apply(SetLfoShape{ model.getOutputId(), shape }));
  CHECK(model.findModule(id)->lfoShape == shape);

  auto invalid = fragment;
  invalid.modules.front().lfoShape.front().x = 0.1f;
  CHECK_FALSE(loadFragment(&registry, saveFragment(invalid)));
  CHECK_FALSE(model.apply(PasteModules{ invalid }));
}

TEST_CASE("LFO: Delay и Fade In делят участок с фазой, FREE игнорирует оба времени") {
  LfoFixture fixture;
  fixture.setParameters((float)LFO_WAVE::SQUARE, 1);
  const auto& delay = *findByKey(LFO_DESCRIPTOR.parameters, "delay")->timeScale;
  const float time = fromSeconds(delay, 0.01f);
  fixture.parameters[3].end = time;
  fixture.parameters[4].end = time;

  SUBCASE("FREE") {
    CHECK(fixture.advance(0) == 1);
  }

  SUBCASE("RETRIG") {
    fixture.parameters[6].end = (float)LFO_MODE::RETRIG;
    CHECK(fixture.advance(320) == 0);
    CHECK(fixture.advance(400) == doctest::Approx(0.5f));
    CHECK(fixture.advance(300) == 1);
  }

  SUBCASE("ENV, четверть задержки и четверть нарастания при смене темпа") {
    fixture.parameters[2].end = 1;
    fixture.parameters[3].end = fixture.parameters[4].end = parseTime(delay, "1/4", true).value();
    fixture.parameters[6].end = (float)LFO_MODE::ENV;
    CHECK(fixture.advance(12000) == 0);
    fixture.tempo = 60;
    CHECK(fixture.advance(48000) == doctest::Approx(0.5f));
  }
}

TEST_CASE("Classic ENV проходит остаток формы один раз и удерживает правый край (D-151)") {
  LfoFixture fixture;
  fixture.setParameters((float)LFO_WAVE::SAW_UP, 1);
  fixture.parameters[6].end = (float)LFO_MODE::ENV;
  fixture.parameters[7].end = 90;
  CHECK(fixture.advance(0) == doctest::Approx(-0.5));
  CHECK(fixture.advance(12000) == doctest::Approx(0));
  CHECK(fixture.advance(25000) == 1);
  fixture.parameters[7].end = 0;
  CHECK(fixture.advance(48000) == 1);
  fixture.lfo.reset();
  fixture.parameters[7].end = 360;
  CHECK(fixture.advance(0) == 1);
  CHECK(fixture.advance(100) == 1);
  fixture.parameters[6].end = (float)LFO_MODE::RETRIG;
  CHECK(fixture.advance(0) == -1);
}

TEST_CASE("FREE сохраняет разницу фаз после выравнивания скоростей") {
  LfoFixture first;
  LfoFixture second;
  first.setParameters(2, 1);
  second.setParameters(2, 2);
  first.advance(6000);
  second.advance(6000);
  second.setParameters(2, 1);

  for (int i = 0; i < 4; i++) {
    CHECK(second.advance(4800) - first.advance(4800) == doctest::Approx(0.25));
  }
}

TEST_CASE("Random: Smooth задаёт длительность S-образного перехода внутри периода") {
  LfoFixture steps;
  steps.random(LFO_MODE::FREE, 0);
  const float first = steps.advance(0);

  CHECK(first >= 0);
  CHECK(first < 1);
  CHECK(steps.advance(23999) == first);
  const float second = steps.advance(2);
  REQUIRE(second != first);

  for (const float smooth : { 25.0f, 37.5f, 100.0f }) {
    LfoFixture fixture;
    fixture.random(LFO_MODE::FREE, smooth);
    const uint32_t quarter = (uint32_t)(60 * smooth);

    CHECK(fixture.advance(24000) == doctest::Approx(first));
    CHECK(fixture.advance(quarter) == doctest::Approx(first + (second - first) * 0.15625f));
    CHECK(fixture.advance(quarter) == doctest::Approx((first + second) / 2));
    CHECK(fixture.advance(quarter * 2) == doctest::Approx(second));
    CHECK(fixture.advance(24000 - quarter * 4) == doctest::Approx(second));
  }
}

TEST_CASE("Random ENV: один выбор до следующей ноты, Rate, Phase и Smooth не влияют") {
  LfoFixture fixture;
  fixture.random(LFO_MODE::ENV, 100);
  fixture.context.isVoice = false;
  CHECK(fixture.advance(100) == 0);
  fixture.lfo.trigger(0);
  const float first = fixture.advance(0);

  REQUIRE(first > 0);
  fixture.parameters[1].end = 1;
  fixture.parameters[7].end = 360;
  fixture.parameters[9].end = 0;
  CHECK(fixture.advance(480000) == first);
  fixture.lfo.trigger(12);
  CHECK(fixture.advance(32) != first);
  fixture.lfo.reset();
  fixture.lfo.rewind();
  fixture.lfo.trigger(0);
  CHECK(fixture.advance(32) == first);
}

TEST_CASE("Random RETRIG: новая последовательность с начала периода, полный сброс повторяет рендер") {
  LfoFixture fixture;
  fixture.random(LFO_MODE::RETRIG, 0);
  const float first = fixture.advance(17000);
  fixture.lfo.reset();
  const float second = fixture.advance(0);

  CHECK(first != second);
  CHECK(fixture.advance(23000) == second);
  CHECK(fixture.advance(1100) != second);
  fixture.lfo.reset();
  fixture.lfo.rewind();
  CHECK(fixture.advance(0) == first);
}

TEST_CASE("Classic: усиленный изгиб симметричен и сохраняет монотонность") {
  const LfoShape up = { { 0, 0, 2 }, { 1, 1 } };
  const LfoShape down = { { 0, 0, -2 }, { 1, 1 } };
  CHECK(sampleLfoShape(up, 0.5) > 0.94);
  CHECK(sampleLfoShape(down, 0.5) < 0.06);
  double previous = 0;

  for (int i = 0; i <= 100; i++) {
    const double phase = i / 100.0;
    const double y = sampleLfoShape(up, phase);
    CHECK(y >= previous);
    CHECK(y <= 1);
    CHECK(y + sampleLfoShape(down, 1 - phase) == doctest::Approx(1));
    previous = y;
  }
}

TEST_CASE("Random: окно истории охватывает восемь периодов на крайних Rate и пять секунд в ENV") {
  for (const float rate : { 0.01f, 50.0f, 0.0f }) {
    CAPTURE(rate);
    LfoFixture fixture;
    ReadoutCell cells[2];
    cells[1].history = std::make_unique<ReadoutHistory>();
    auto& history = *cells[1].history;
    fixture.random(rate == 0 ? LFO_MODE::ENV : LFO_MODE::FREE, 75);
    fixture.parameters[2].end = 0;
    fixture.parameters[1].end = lfoRate(rate == 0 ? 2 : rate);
    const uint32_t frames = (uint32_t)std::round(SAMPLE_RATE * (rate == 0 ? 5 : 8 / rate));

    fixture.advance(0, cells);
    for (int part = 1; part <= 3; part++) {
      float output = 0;
      for (uint32_t i = 0; i < frames / 2; i += 32) {
        output = fixture.advance(32, cells);
      }

      const auto values = history.snapshot();
      REQUIRE(values);
      const size_t expected = part == 1 ? 257 : 513;
      CHECK(values->size() >= expected - 1);
      CHECK(values->size() <= expected);
      CHECK(values->back() == output);
      if (rate == 0) {
        CHECK(std::ranges::all_of(*values, [output](float value) { return value == output; }));
      }
    }
  }
}

TEST_CASE("A-036: длинный Decay достигает высокого Sustain вовремя") {
  for (const uint32_t rate : { 48000u, 96000u, 192000u }) {
    CAPTURE(rate);
    EnvFixture fixture;
    fixture.env.prepare(rate);
    fixture.setParameters(0.001f, 10.0f, 0.999f, 0.05f);
    fixture.advance(rate / 1000);

    for (uint32_t frames = 0; frames < rate * 10; frames += 32) {
      const float level = fixture.advance(32);
      if (frames + 32 == rate * 5) {
        CHECK(level == doctest::Approx(0.9995f).epsilon(1e-7));
      }
    }

    CHECK(fixture.advance(1) == 0.999f);
    // В Sustain изменение цели сразу меняет уровень.
    fixture.setParameters(0.001f, 10.0f, 0.5f, 0.05f);
    CHECK(fixture.advance(1) == 0.5f);
    fixture.release();
    CHECK(fixture.advance(rate / 20 + 1) == 0.0f);
    CHECK(fixture.env.isFinished());
  }
}

TEST_CASE("A-036: смена Sustain в Decay сохраняет уровень и меняет скорость") {
  EnvFixture fixture;
  fixture.setParameters(0.001f, 10.0f, 0.999f, 0.05f);
  for (int step = 0; step < 7501; step++) {
    fixture.advance(32);
  }

  fixture.setParameters(0.001f, 10.0f, 0.5f, 0.05f);
  CHECK(fixture.advance(48000) == doctest::Approx(0.9495f).epsilon(1e-7));
  fixture.setParameters(0.001f, 10.0f, 0.98f, 0.05f);
  CHECK(fixture.advance(32) == 0.98f);
}

TEST_CASE("A-036: максимальный Decay в BPM длится 96 секунд при 120 BPM") {
  EnvFixture fixture;
  fixture.env.prepare(192000.0f);
  fixture.setParameters(0.001f, 10.0f, 0.99f, 0.05f);
  fixture.setSynced(0.0f, 0.0f, 1.0f, 0.0f);
  fixture.advance(192);

  for (int step = 0; step < 96 * 192000 / 32; step++) {
    fixture.advance(32);
  }

  CHECK(fixture.advance(1) == 0.99f);
}
