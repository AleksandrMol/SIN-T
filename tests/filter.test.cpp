#include <doctest/doctest.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <numbers>
#include <vector>

#include "../engine/effect/effect.h"
#include "../engine/filter/filter.h"
#include "../engine/filter/filterProcessor.h"
#include "./allocationCounter.h"

namespace {
  constexpr float SAMPLE_RATE = 48000.0f;
}

TEST_CASE("Фильтр пропускает постоянный сигнал") {
  Filter filter;
  filter.setSampleRate(SAMPLE_RATE);

  float out = 0.0f;
  for (int i = 0; i < (int)SAMPLE_RATE; i++) {
    out = filter.calculateOut(1.0f);
  }

  CHECK(out == doctest::Approx(1.0f));
}

TEST_CASE("Фильтр подавляет высокие частоты") {
  Filter filter;
  filter.setSampleRate(SAMPLE_RATE);

  // Чередование +1 и -1 — самая высокая частота, которую можно записать
  float peak = 0.0f;
  for (int i = 0; i < (int)SAMPLE_RATE; i++) {
    const float out = filter.calculateOut(i % 2 == 0 ? 1.0f : -1.0f);

    if (i > (int)SAMPLE_RATE / 2) {
      peak = std::fmax(peak, std::fabs(out));
    }
  }

  CHECK(peak < 0.05f);
}

namespace {
  // Индексы в порядке parameters из описания фильтра
  constexpr uint32_t CUTOFF = 0;
  constexpr uint32_t RES = 1;
  constexpr uint32_t TYPE = 2;
  constexpr uint32_t SLOPE = 3;
  constexpr uint32_t KEYTRACK = 4;
  constexpr uint32_t MIX = 5;
  constexpr uint32_t PAN = 6;
  constexpr uint32_t LEVEL = 7;

  constexpr float CUTOFF_HZ = 1000.0f;

  /**
   * Значения параметров фильтра: по умолчанию из описания, остальные задаёт тест
   */
  struct FilterSettings {
    std::vector<float> values;
    float pitch = REFERENCE_PITCH;
    bool isVoice = true;

    FilterSettings() {
      for (const ParameterDescriptor& parameter : FILTER_DESCRIPTOR.parameters) {
        this->values.push_back(parameter.defaultValue);
      }
    }

    FilterSettings& set(uint32_t index, float value) {
      this->values[index] = value;
      return *this;
    }
  };

  struct StereoLevels {
    float left;
    float right;
  };

  /**
   * Пропускает синус через фильтр, в левом канале синус, в правом он же.
   * Возвращает амплитуду второй половины по каналам: RMS·√2. Пик по сэмплам на высоких частотах
   * занижен, сэмплы не попадают на вершину
   */
  StereoLevels measureSine(const FilterSettings& settings, float frequency) {
    FilterProcessor processor;
    processor.prepare(SAMPLE_RATE);
    processor.reset();

    std::vector<ParameterRamp> ramps;
    for (const float value : settings.values) {
      ramps.push_back({ value, value });
    }

    const VoiceContext voice = { settings.pitch, 1.0f, 0.0f, true, settings.isVoice };
    AudioBuffer input{};
    AudioBuffer output{};
    const AudioBuffer* inputs[] = { &input };
    AudioBuffer* outputs[] = { &output };

    const uint32_t total = (uint32_t)SAMPLE_RATE;
    double sumLeft = 0.0;
    double sumRight = 0.0;

    for (uint32_t start = 0; start < total; start += MAX_CHUNK_FRAMES) {
      for (uint32_t frame = 0; frame < MAX_CHUNK_FRAMES; frame++) {
        const double time = (double)(start + frame) / SAMPLE_RATE;
        input.left[frame] = input.right[frame] = (float)std::sin(2.0 * std::numbers::pi * frequency * time);
      }

      const ProcessChunk chunk = {
        .frames = MAX_CHUNK_FRAMES,
        .rampOffset = 0,
        .rampFrames = MAX_CHUNK_FRAMES,
        .inputCount = 1,
        .outputCount = 1,
        .inputs = inputs,
        .outputs = outputs,
        .parameters = ramps.data(),
        .voice = &voice,
        .subgraph = nullptr,
      };
      processor.process(chunk);

      if (start >= total / 2) {
        for (uint32_t frame = 0; frame < MAX_CHUNK_FRAMES; frame++) {
          sumLeft += (double)output.left[frame] * output.left[frame];
          sumRight += (double)output.right[frame] * output.right[frame];
        }
      }
    }

    const double count = (double)(total / 2);
    return { (float)std::sqrt(2.0 * sumLeft / count), (float)std::sqrt(2.0 * sumRight / count) };
  }

  float measureDb(const FilterSettings& settings, float frequency) {
    return 20.0f * std::log10(measureSine(settings, frequency).left);
  }

  FilterSettings withType(FILTER_TYPE type, uint32_t order) {
    FilterSettings settings;
    settings.set(CUTOFF, CUTOFF_HZ).set(TYPE, (float)type).set(SLOPE, (float)(order - 1));
    return settings;
  }
}

TEST_CASE("LP и HP: крутизна 6 дБ/окт на порядок, на срезе −3 дБ (D-110, D-111)") {
  for (const FILTER_TYPE type : { FILTER_TYPE::LOW_PASS, FILTER_TYPE::HIGH_PASS }) {
    for (uint32_t order = 1; order <= MAX_FILTER_ORDER; order++) {
      CAPTURE((int)type);
      CAPTURE(order);
      const FilterSettings settings = withType(type, order);

      // Между двумя и четырьмя срезами затухание растёт как у Баттерворта: 10·lg((1 + 4^2n)/(1 + 2^2n)),
      // далеко от среза это 6·order дБ на октаву. Частоты низкие, чтобы деформация частот не мешала
      const float near = type == FILTER_TYPE::LOW_PASS ? 2.0f * CUTOFF_HZ : CUTOFF_HZ / 2.0f;
      const float far = type == FILTER_TYPE::LOW_PASS ? 4.0f * CUTOFF_HZ : CUTOFF_HZ / 4.0f;
      const float slope = measureDb(settings, near) - measureDb(settings, far);
      const double power = 2.0 * (double)order;
      const float expected = (float)(10.0 * std::log10((1.0 + std::pow(4.0, power)) / (1.0 + std::pow(2.0, power))));
      CHECK(slope == doctest::Approx(expected).epsilon(0.05));

      // В полосе пропускания усиление 1, у Баттерворта без резонанса пика нет
      const float pass = type == FILTER_TYPE::LOW_PASS ? CUTOFF_HZ / 10.0f : CUTOFF_HZ * 10.0f;
      CHECK(std::fabs(measureDb(settings, pass)) < 0.1f);

      // Прежний однополюсный LP 6 дБ/окт на срезе чуть отличается от звеньев SVF
      if (type != FILTER_TYPE::LOW_PASS || order > 1) {
        CHECK(measureDb(settings, CUTOFF_HZ) == doctest::Approx(-3.01f).epsilon(0.1));
      }
    }
  }
}

TEST_CASE("BP пропускает срез и режет края, Notch наоборот") {
  for (uint32_t order = 1; order <= MAX_FILTER_ORDER; order++) {
    CAPTURE(order);

    const FilterSettings band = withType(FILTER_TYPE::BAND_PASS, order);
    CHECK(std::fabs(measureDb(band, CUTOFF_HZ)) < 0.1f);
    CHECK(measureDb(band, CUTOFF_HZ * 8.0f) < -15.0f * (float)order);
    CHECK(measureDb(band, CUTOFF_HZ / 8.0f) < -15.0f * (float)order);

    const FilterSettings notch = withType(FILTER_TYPE::NOTCH, order);
    CHECK(measureDb(notch, CUTOFF_HZ) < -40.0f);
    // Звено с добротностью 0,707 широкое: на 1/16 среза отнимает |1 − w²| / √((1 − w²)² + 2w²), w = 1/16
    constexpr double W = 1.0 / 16.0;
    const double stageDb = 20.0 * std::log10((1.0 - W * W) / std::sqrt((1.0 - W * W) * (1.0 - W * W) + 2.0 * W * W));
    CHECK(measureDb(notch, CUTOFF_HZ / 16.0f) == doctest::Approx((float)(stageDb * order)).epsilon(0.1));
    CHECK(std::fabs(measureDb(notch, CUTOFF_HZ * 16.0f)) < 0.1f);
  }
}

TEST_CASE("Res поднимает пик на срезе LP и сужает полосу BP") {
  FilterSettings flat = withType(FILTER_TYPE::LOW_PASS, 2);
  FilterSettings resonant = withType(FILTER_TYPE::LOW_PASS, 2);
  resonant.set(RES, 100.0f);

  // Добротность 20 на срезе: +26 дБ против −3 дБ без резонанса
  CHECK(measureDb(resonant, CUTOFF_HZ) == doctest::Approx(26.0f).epsilon(0.05));
  CHECK(measureDb(flat, CUTOFF_HZ) < 0.0f);

  FilterSettings narrow = withType(FILTER_TYPE::BAND_PASS, 1);
  narrow.set(RES, 100.0f);
  CHECK(measureDb(narrow, CUTOFF_HZ * 1.5f) < measureDb(withType(FILTER_TYPE::BAND_PASS, 1), CUTOFF_HZ * 1.5f) - 10.0f);
}

TEST_CASE("Key track: срез = ручка × частота ноты / 40 Гц, вне голоса ничего не меняет (D-114)") {
  // Нота с частотой 40 Гц срез не сдвигает: 440·2^((p − 69)/12) = 40
  const float referencePitch = REFERENCE_PITCH + 12.0f * std::log2(40.0f / 440.0f);

  FilterSettings tracked = withType(FILTER_TYPE::LOW_PASS, 4);
  tracked.set(CUTOFF, 100.0f).set(KEYTRACK, 1.0f);
  tracked.pitch = referencePitch;
  CHECK(measureDb(tracked, 100.0f) == doctest::Approx(-3.01f).epsilon(0.1));

  // На октаву выше — срез вдвое выше
  tracked.pitch = referencePitch + 12.0f;
  CHECK(measureDb(tracked, 200.0f) == doctest::Approx(-3.01f).epsilon(0.1));

  // A4: 440 / 40 = 11
  tracked.pitch = REFERENCE_PITCH;
  CHECK(measureDb(tracked, 1100.0f) == doctest::Approx(-3.01f).epsilon(0.1));

  // Низ ручки 8 Гц — 2,3 октавы ниже ноты: у A4 это 88 Гц
  tracked.set(CUTOFF, 8.0f);
  CHECK(measureDb(tracked, 88.0f) == doctest::Approx(-3.01f).epsilon(0.1));

  // Вне голоса (главный граф) срез прежний
  tracked.set(CUTOFF, 100.0f);
  tracked.isVoice = false;
  CHECK(measureDb(tracked, 100.0f) == doctest::Approx(-3.01f).epsilon(0.1));
}

TEST_CASE("Key track: верх спектра доступен для всех нот от E1, а не только выше A4 (D-114)") {
  // C3 на 1,75 октавы ниже A4: с опорой A4 верх ручки давал бы ~5,9 кГц
  FilterSettings open = withType(FILTER_TYPE::LOW_PASS, 4);
  open.set(CUTOFF, 22050.0f).set(KEYTRACK, 1.0f);
  open.pitch = 48.0f;
  CHECK(measureDb(open, 15000.0f) > -1.0f);

  // E1 (41,2 Гц) — самая низкая нота, для которой верх ручки доходит до верха спектра
  open.pitch = 28.0f;
  CHECK(measureDb(open, 12000.0f) > -1.0f);
}

TEST_CASE("По умолчанию фильтр звучит как прежний однополюсный (D-109)") {
  const FilterSettings settings;
  CHECK(settings.values[TYPE] == 0.0f);
  CHECK(settings.values[SLOPE] == 0.0f);
  CHECK(settings.values[MIX] == 100.0f);

  // Прежний фильтр: тот же сигнал, частота и срез
  Filter reference;
  reference.setSampleRate(SAMPLE_RATE);
  const float alpha = reference.getAlpha(settings.values[CUTOFF]);
  const uint32_t total = (uint32_t)SAMPLE_RATE;
  double sum = 0.0;
  for (uint32_t i = 0; i < total; i++) {
    const double time = (double)i / SAMPLE_RATE;
    const float out = reference.calculateOut((float)std::sin(2.0 * std::numbers::pi * 3000.0 * time), alpha);

    if (i >= total / 2) {
      sum += (double)out * out;
    }
  }

  // Сумма квадратов в том же порядке: совпадение до бита значит совпадение каждого сэмпла
  CHECK(measureSine(settings, 3000.0f).left == (float)std::sqrt(2.0 * sum / (double)(total / 2)));
}

TEST_CASE("Mix, Level и Pan эффекта (D-109, D-111)") {
  // Срез далеко выше сигнала: обработанный почти равен сухому, разница видна только в Pan
  const float quiet = measureSine(withType(FILTER_TYPE::HIGH_PASS, 8), 100.0f).left;
  CHECK(quiet < 1e-6f);

  FilterSettings dry = withType(FILTER_TYPE::HIGH_PASS, 8);
  dry.set(MIX, 0.0f);
  CHECK(measureSine(dry, 100.0f).left == doctest::Approx(1.0f).epsilon(0.001));

  FilterSettings half = withType(FILTER_TYPE::HIGH_PASS, 8);
  half.set(MIX, 50.0f);
  CHECK(measureSine(half, 100.0f).left == doctest::Approx(0.5f).epsilon(0.001));

  // Level: удвоение — +10 дБ, 0 — тишина
  dry.set(LEVEL, 200.0f);
  CHECK(20.0f * std::log10(measureSine(dry, 100.0f).left) == doctest::Approx(10.0f).epsilon(0.001));
  dry.set(LEVEL, 50.0f);
  CHECK(20.0f * std::log10(measureSine(dry, 100.0f).left) == doctest::Approx(-10.0f).epsilon(0.001));
  dry.set(LEVEL, 0.0f);
  CHECK(measureSine(dry, 100.0f).left == 0.0f);

  // Pan вправо: обработанный уходит вправо, сухой влево
  half.set(PAN, 100.0f);
  const StereoLevels panned = measureSine(half, 100.0f);
  CHECK(panned.left == doctest::Approx(0.5f).epsilon(0.001));
  CHECK(panned.right < 1e-6f);

  // Pan влево наполовину: сухой уходит вправо, левый канал сухого затухает вдвое
  half.set(PAN, -50.0f);
  const StereoLevels partly = measureSine(half, 100.0f);
  CHECK(partly.left == doctest::Approx(0.25f).epsilon(0.001));
  CHECK(partly.right == doctest::Approx(0.5f).epsilon(0.001));

  CHECK(toLevelGain(100.0f) == 1.0f);
}

TEST_CASE("Res на 6 дБ/окт: подъём на срезе как у 12 дБ/окт, наклон прежний (D-113)") {
  for (const FILTER_TYPE type : { FILTER_TYPE::LOW_PASS, FILTER_TYPE::HIGH_PASS }) {
    CAPTURE((int)type);

    FilterSettings resonant = withType(type, 1);
    FilterSettings reference = withType(type, 2);
    resonant.set(RES, 100.0f);
    reference.set(RES, 100.0f);
    CHECK(measureDb(resonant, CUTOFF_HZ) == doctest::Approx(measureDb(reference, CUTOFF_HZ)).epsilon(0.03));

    // Половина Res даёт промежуточный пик: ручка работает на всём ходу
    FilterSettings middle = withType(type, 1);
    middle.set(RES, 50.0f);
    const float middleDb = measureDb(middle, CUTOFF_HZ);
    CHECK(middleDb > 3.0f);
    CHECK(middleDb < measureDb(resonant, CUTOFF_HZ) - 3.0f);

    // Узкий подъём не меняет наклон вдали от среза
    const float far = type == FILTER_TYPE::LOW_PASS ? 8.0f * CUTOFF_HZ : CUTOFF_HZ / 8.0f;
    CHECK(measureDb(resonant, far) == doctest::Approx(measureDb(withType(type, 1), far)).epsilon(0.05));
  }
}

TEST_CASE("Кривая для экрана совпадает со звуком фильтра (D-094)") {
  for (int type = 0; type < 4; type++) {
    for (uint32_t order = 1; order <= MAX_FILTER_ORDER; order++) {
      for (const float res : { 0.0f, 60.0f }) {
        CAPTURE(type);
        CAPTURE(order);
        CAPTURE(res);

        FilterSettings settings = withType((FILTER_TYPE)type, order);
        settings.set(RES, res).set(MIX, 70.0f).set(LEVEL, 140.0f);
        const FilterShape shape = {
          .type = (FILTER_TYPE)type, .order = order, .cutoff = CUTOFF_HZ, .res = res, .mix = 70.0f, .level = 140.0f,
        };

        for (const float frequency : { 125.0f, 700.0f, 1000.0f, 1400.0f, 8000.0f }) {
          CAPTURE(frequency);
          const double expected = getFilterResponseDb(shape, frequency, SAMPLE_RATE);

          // Глубже −60 дБ на слух уже всё равно, и там мешает точность float
          if (expected > -60.0) {
            CHECK(measureDb(settings, frequency) == doctest::Approx(expected).epsilon(0.01).scale(1.0));
          }
        }
      }
    }
  }

  ParameterValues values = { { "filterType", 2.0f }, { "slope", 3.0f }, { "cutoff", 500.0f } };
  const FilterShape read = readFilterShape(values);
  CHECK(read.type == FILTER_TYPE::BAND_PASS);
  CHECK(read.order == 4);
  CHECK(read.cutoff == 500.0f);
  CHECK(read.mix == 100.0f);
}

namespace {
  struct FilterStream {
    FilterProcessor processor;
    std::array<ParameterRamp, 8> parameters{};
    VoiceContext voice = { REFERENCE_PITCH, 1.0f, 0.0f, true };
    AudioBuffer input{};
    AudioBuffer output{};

    FilterStream() {
      processor.prepare(SAMPLE_RATE);
      processor.reset();
      parameters[CUTOFF] = { CUTOFF_HZ, CUTOFF_HZ };
      parameters[RES] = { 100, 100 };
      parameters[MIX] = { 100, 100 };
      parameters[LEVEL] = { 100, 100 };
    }

    void run(FILTER_TYPE type, uint32_t order, uint32_t frames = MAX_CHUNK_FRAMES) {
      parameters[TYPE].end = (float)type;
      parameters[SLOPE].end = (float)(order - 1);
      const AudioBuffer* inputs[] = { &input };
      AudioBuffer* outputs[] = { &output };

      processor.process({
        .frames = frames,
        .rampOffset = 0,
        .rampFrames = frames,
        .inputCount = 1,
        .outputCount = 1,
        .inputs = inputs,
        .outputs = outputs,
        .parameters = parameters.data(),
        .voice = &voice,
        .subgraph = nullptr,
      });
    }
  };
}

TEST_CASE("Фильтр 6 дБ/окт сохраняет историю резонансного звена при Res 0 (D-113)") {
  for (const auto type : { FILTER_TYPE::LOW_PASS, FILTER_TYPE::HIGH_PASS }) {
    CAPTURE((int)type);
    FilterStream stream;
    stream.parameters[RES] = {};
    stream.input.left[0] = 1.0f;
    stream.input.right[0] = -0.5f;
    stream.run(type, 1, 1);

    // При Res 0 на выходе только первое звено. Восстановим по нему историю полосы.
    const float g = (float)std::tan(std::numbers::pi * CUTOFF_HZ / SAMPLE_RATE);
    Svf reference;
    reference.process(stream.output.left[0], Svf::getCoefficients(g, std::numbers::sqrt2_v<float>));

    FilterStream dry = stream;
    dry.input = {};
    dry.run(type, 1, 1);
    const float first = dry.output.left[0];
    const float band = reference.process(first, Svf::getCoefficients(g, 0.05f)).band;
    const float expected = first + (20.0f * std::numbers::sqrt2_v<float> - 1.0f) * 0.05f * band;

    stream.input = {};
    stream.parameters[RES] = { 100, 100 };
    stream.run(type, 1, 1);
    CHECK(stream.output.left[0] == doctest::Approx(expected));
    CHECK(stream.output.right[0] == doctest::Approx(-0.5f * expected));
  }
}

TEST_CASE("A-032: смена типа и крутизны на резонансе продолжает прежний сигнал") {
  using enum FILTER_TYPE;
  float baseline = 0;
  float high = 0;
  float steep = 0;
  float shallow = 0;

  for (int phase = 0; phase < 48; phase++) {
    FilterStream stream;
    for (int start = 0; start <= 6144; start += MAX_CHUNK_FRAMES) {
      for (uint32_t i = 0; i < MAX_CHUNK_FRAMES; i++) {
        stream.input.left[i] = (float)std::sin(2 * std::numbers::pi * ((start + phase + i) % 48) / 48);
      }

      if (start < 6144) {
        stream.run(LOW_PASS, 2);
      }
    }

    const auto jump = [&](FILTER_TYPE type, uint32_t order) {
      FilterStream copy = stream;
      copy.run(type, order);
      return std::fabs(copy.output.left[0] - stream.output.left.back());
    };

    baseline = std::max(baseline, jump(LOW_PASS, 2));
    high = std::max(high, jump(HIGH_PASS, 2));
    steep = std::max(steep, jump(HIGH_PASS, 8));
    shallow = std::max(shallow, jump(LOW_PASS, 1));
  }

  REQUIRE(baseline > 2.5f);
  CHECK(high == baseline);
  CHECK(steep == baseline);
  CHECK(shallow == baseline);
}

TEST_CASE("A-032: повторная правка фильтра во время перехода не обрывает звук") {
  using enum FILTER_TYPE;
  const auto render = [](uint32_t block) {
    FilterStream stream;
    stream.parameters[RES] = {};
    stream.input.left.fill(1);
    stream.input.right.fill(-1);
    std::vector<float> result;

    const auto play = [&](FILTER_TYPE type, uint32_t order, uint32_t frames) {
      for (uint32_t start = 0; start < frames; start += block) {
        const uint32_t count = std::min(block, frames - start);
        stream.run(type, order, count);
        for (uint32_t i = 0; i < count; i++) {
          CHECK(stream.output.right[i] == -stream.output.left[i]);
          result.push_back(stream.output.left[i]);
        }
      }
    };

    play(LOW_PASS, 2, 1024);
    play(HIGH_PASS, 2, 192);
    play(BAND_PASS, 4, 32);
    play(LOW_PASS, 1, 1200);
    return result;
  };

  const auto signal = render(32);
  CHECK(signal == render(7));
  float largest = 0;
  for (size_t i = 1024; i < signal.size(); i++) {
    largest = std::max(largest, std::fabs(signal[i] - signal[i - 1]));
  }

  CHECK(largest < 0.01f);
  CHECK(signal[1024 + 192] == doctest::Approx(0.6f));
  CHECK(signal.back() == doctest::Approx(1.0f));
}

TEST_CASE("A-032: при 44,1 кГц переход фильтра длится 441 кадр и не требует памяти в аудиопотоке") {
  using enum FILTER_TYPE;
  FilterStream oldPath;
  oldPath.processor.prepare(44100);
  oldPath.input.left.fill(1);
  oldPath.parameters[MIX] = { 60, 60 };
  for (int step = 0; step < 32; step++) {
    oldPath.run(BAND_PASS, 3);
  }

  FilterStream changing = oldPath;
  FilterStream newPath = oldPath;
  newPath.processor.reset();
  for (uint32_t start = 0; start < 512; start += MAX_CHUNK_FRAMES) {
    oldPath.input.left[0] = newPath.input.left[0] = changing.input.left[0] = -1;
    oldPath.run(BAND_PASS, 3);
    newPath.run(NOTCH, 8);
    const size_t before = getThreadMemoryOperations();
    changing.run(NOTCH, 8);
    const size_t after = getThreadMemoryOperations();
    REQUIRE(after == before);

    for (uint32_t frame = 0; frame < MAX_CHUNK_FRAMES; frame++) {
      const float weight = std::min(1.0f, (float)(start + frame) / 441);
      const float expected = std::lerp(oldPath.output.left[frame], newPath.output.left[frame], weight);
      REQUIRE(changing.output.left[frame] == doctest::Approx(expected).epsilon(1e-6));
    }
  }

  changing.run(LOW_PASS, 1);
  changing.processor.reset();
  newPath.processor.reset();
  changing.run(HIGH_PASS, 5);
  newPath.run(HIGH_PASS, 5);
  CHECK(changing.output.left == newPath.output.left);
}

TEST_CASE("A-031: после спада Res за один шаг пик на срезе ограничен для любой начальной фазы") {
  for (const float hz : { 80.0f, 440.0f, 1000.0f, 12000.0f, 22050.0f }) {
    for (const FILTER_TYPE type : { FILTER_TYPE::BAND_PASS, FILTER_TYPE::NOTCH }) {
      for (uint32_t order = 1; order <= MAX_FILTER_ORDER; order++) {
        CAPTURE(hz);
        CAPTURE((int)type);
        CAPTURE(order);
        FilterStream stream;
        stream.parameters[CUTOFF] = { hz, hz };
        float peak = 0;
        for (int start = -48000; start < 4800; start += (int)MAX_CHUNK_FRAMES) {
          for (int frame = 0; frame < (int)MAX_CHUNK_FRAMES; frame++) {
            const double angle = 2 * std::numbers::pi * hz * (start + frame) / SAMPLE_RATE;
            stream.input.left[frame] = (float)std::sin(angle);
            stream.input.right[frame] = (float)std::cos(angle);
          }

          stream.parameters[RES] = { start <= 0 ? 100.0f : 0.0f, start < 0 ? 100.0f : 0.0f };
          stream.run(type, order);
          if (start >= 0) {
            // Для линейного фильтра максимум по начальной фазе равен длине пары откликов на sin и cos.
            for (uint32_t i = 0; i < MAX_CHUNK_FRAMES; i++) {
              peak = std::max(peak, std::hypot(stream.output.left[i], stream.output.right[i]));
            }
          }
        }

        CHECK(peak < 1.5f);
        const float settled = std::hypot(stream.output.left.back(), stream.output.right.back());
        CHECK(settled == doctest::Approx(type == FILTER_TYPE::BAND_PASS ? 1.0f : 0.0f).epsilon(0.001));
      }
    }
  }
}
