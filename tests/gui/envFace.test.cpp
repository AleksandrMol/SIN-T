#include <doctest/doctest.h>

#include <RmlUi/Core.h>

#include <algorithm>
#include <array>
#include <string>
#include <vector>

#include "../../gui/envScreen/envScreen.h"
#include "../envTime.h"
#include "./editorFixture.h"

namespace {
  constexpr int CTRL = Rml::Input::KM_CTRL;

  EnvShape makeShape() {
    return {
      .attack = 0.1f,
      .hold = 0.05f,
      .decay = 0.2f,
      .sustain = 0.5f,
      .release = 0.3f,
    };
  }
}

struct EnvFixture : EditorFixture {
  ModuleId env = 0;

  EnvFixture() {
    this->openGenerator();
    this->env = this->findModule("env");
    this->panCanvas({ 1000, 520 }, { 1000, 280 });
  }

  EnvScreen* screen() const {
    return dynamic_cast<EnvScreen*>(this->block(this->env)->QuerySelector("env-screen"));
  }

  Rml::Element* syncSwitch() const {
    return this->block(this->env)->QuerySelector(".sync-switch");
  }

  Rml::Vector2f handle(ENV_HANDLE handle) const {
    return this->screen()->findHandleInWindow(handle);
  }

  /**
   * Точка экрана огибающей в координатах окна: x 0..1, y 0..1 снизу вверх
   */
  Rml::Vector2f at(float x, float y) const {
    return this->screen()->toWindow({ x, y });
  }

  float seconds(const std::string& key) const {
    const ParameterDescriptor* parameter = findByKey(this->model().findModule(this->env)->descriptor->parameters, key);
    const bool isSynced = this->value(this->env, "sync") > 0.5f;

    return toSeconds(*parameter->timeScale, this->value(this->env, key), isSynced, ENV_SCREEN_TEMPO);
  }

  std::string text(const std::string& key) const {
    const ParameterDescriptor* parameter = findByKey(this->model().findModule(this->env)->descriptor->parameters, key);

    return formatParameter(*parameter, this->value(this->env, key), this->value(this->env, "sync") > 0.5f);
  }

  /**
   * Перетаскивание с остановкой на полпути: экран в это время замер
   */
  void dragHandle(ENV_HANDLE from, Rml::Vector2f to, int modifiers = 0) {
    this->dragTo(this->handle(from), to, modifiers);
  }
};

TEST_CASE_FIXTURE(EnvFixture, "У ENV экран, переключатель BPM/MS и ручки всех параметров, кроме переключателя (D-144)") {
  REQUIRE(this->screen() != nullptr);
  REQUIRE(this->syncSwitch() != nullptr);

  for (const ParameterDescriptor& parameter : this->model().findModule(this->env)->descriptor->parameters) {
    CAPTURE(parameter.key);
    CHECK(this->count(cellSelector(this->env, parameter.key)) == (parameter.key == "sync" ? 0 : 1));
  }

  CHECK(this->screen()->getShape() == readEnvShape(this->model().findModule(this->env)->parameters, ENV_SCREEN_TEMPO));
  CHECK_FALSE(this->syncSwitch()->IsClassSet("is-on"));
}

TEST_CASE_FIXTURE(EnvFixture, "Переключатель BPM/MS переводит время в доли такта и обратно, хост видит жест") {
  this->instance->hostTempo = 120.0f;
  this->drainHostEvents();
  this->click(this->syncSwitch());

  CHECK(this->value(this->env, "sync") == 1.0f);
  CHECK(this->syncSwitch()->IsClassSet("is-on"));
  CHECK(this->text("decay") == "1/4T");
  CHECK(this->screen()->getShape().isSynced);

  const std::vector<SentEvent> events = this->drainHostEvents();

  CHECK(std::ranges::count(events, (uint16_t)CLAP_EVENT_PARAM_GESTURE_BEGIN, &SentEvent::type) == 1);
  CHECK(std::ranges::count(events, (uint16_t)CLAP_EVENT_PARAM_GESTURE_END, &SentEvent::type) == 1);

  this->click(this->syncSwitch());
  CHECK(this->value(this->env, "sync") == 0.0f);
  CHECK_FALSE(this->syncSwitch()->IsClassSet("is-on"));
  CHECK(this->seconds("decay") == doctest::Approx(1.0f / 3.0f).epsilon(0.001));
}

TEST_CASE_FIXTURE(EnvFixture, "Экран следует за параметрами без перестройки блока") {
  EnvScreen* screen = this->screen();

  this->apply(SetParameter{ this->env, "attack", envTime("attack", 0.5f) });
  this->apply(SetParameter{ this->env, "sustain", 0.25f });
  this->apply(SetParameter{ this->env, "releaseCurve", 0.5f });

  CHECK(this->screen() == screen);
  CHECK(screen->getShape().attack == doctest::Approx(0.5f).epsilon(0.001));
  CHECK(screen->getShape().sustain == 0.25f);
  CHECK(screen->getShape().releaseCurve == 0.5f);
  CHECK(screen->getSpan() == 1.5f);
}

TEST_CASE_FIXTURE(EnvFixture, "Узел атаки идёт за мышью, масштаб на время перетаскивания замирает (D-144)") {
  this->apply(SetParameter{ this->env, "hold", envTime("hold", 0.1f) });

  EnvScreen* screen = this->screen();
  const float span = screen->getSpan();
  const float target = findEnvStageTime(screen->getShape(), span, ENV_HANDLE::ATTACK, 0.3f);

  this->moveMouse(this->handle(ENV_HANDLE::ATTACK));
  this->press();
  this->moveMouse(this->at(0.2f, 1.0f));
  this->moveMouse(this->at(0.3f, 1.0f));

  CHECK(screen->getSpan() == span);
  CHECK(screen->getHighlight() == ENV_HANDLE::ATTACK);
  CHECK(this->seconds("attack") == doctest::Approx(target).epsilon(0.03));

  this->release();
  CHECK_FALSE(screen->getHighlight() == ENV_HANDLE::ATTACK);
  CHECK(screen->getSpan() == fitEnvSpan(screen->getShape()));
}

TEST_CASE_FIXTURE(EnvFixture, "Узел конца спада меняет Decay и Sustain одним шагом отмены") {
  const float decay = this->value(this->env, "decay");
  const float sustain = this->value(this->env, "sustain");
  const float release = this->value(this->env, "release");
  const Rml::Vector2f from = this->handle(ENV_HANDLE::DECAY);

  this->dragTo(from, this->at(this->screen()->toScreen(from).x + 0.1f, 0.25f));

  CHECK(this->value(this->env, "decay") > decay);
  CHECK(this->value(this->env, "sustain") == doctest::Approx(0.25f).epsilon(0.02));
  CHECK(this->value(this->env, "release") == release);

  REQUIRE(this->backend->undo());
  this->frame();

  CHECK(this->value(this->env, "decay") == decay);
  CHECK(this->value(this->env, "sustain") == sustain);
}

TEST_CASE_FIXTURE(EnvFixture, "Узлы на одном месте: вбок тянется атака, с Ctrl — Hold") {
  REQUIRE(this->value(this->env, "hold") == 0.0f);

  const Rml::Vector2f peak = this->handle(ENV_HANDLE::ATTACK);

  CHECK(this->screen()->findHandles(peak) == std::vector{ ENV_HANDLE::ATTACK, ENV_HANDLE::HOLD });

  this->dragTo(peak, peak + Rml::Vector2f(30.0f, 0.0f));
  CHECK(this->seconds("attack") > 0.005f);
  CHECK(this->value(this->env, "hold") == 0.0f);

  const float attack = this->value(this->env, "attack");
  const Rml::Vector2f moved = this->handle(ENV_HANDLE::ATTACK);

  this->dragTo(moved, moved + Rml::Vector2f(30.0f, 0.0f), CTRL);
  CHECK(this->value(this->env, "hold") > 0.0f);
  CHECK(this->value(this->env, "attack") == attack);

  // Обратно до вершины атаки и дальше: Hold ровно 0, атака не тронута
  this->dragTo(this->handle(ENV_HANDLE::HOLD), this->at(0.0f, 1.0f));
  CHECK(this->value(this->env, "hold") == 0.0f);
  CHECK(this->value(this->env, "attack") == attack);
}

TEST_CASE_FIXTURE(EnvFixture, "Узел отпускания: время от начала отпускания, левее его — кратчайшее") {
  const Rml::Vector2f end = this->handle(ENV_HANDLE::RELEASE);

  this->dragTo(end, end + Rml::Vector2f(25.0f, 40.0f));
  CHECK(this->seconds("release") > 0.2f);
  CHECK(this->value(this->env, "sustain") == 0.7f);

  const float start = getEnvReleaseStart(this->screen()->getShape(), this->screen()->getSpan());

  this->dragTo(this->handle(ENV_HANDLE::RELEASE), this->at(start - 0.1f, 0.0f));
  CHECK(this->text("release") == "1.0 ms");
}

TEST_CASE_FIXTURE(EnvFixture, "В режиме BPM узел встаёт на доли такта (D-139)") {
  this->apply(SetParameter{ this->env, "sync", 1.0f });
  this->apply(SetParameter{ this->env, "decay", envStep("decay", "1/4") });

  const EnvShape shape = this->screen()->getShape();
  const float span = this->screen()->getSpan();
  const float halfX = getEnvHandlePoint(shape, span, ENV_HANDLE::HOLD).x + (getEnvHandlePoint(shape, span, ENV_HANDLE::DECAY).x - getEnvHandlePoint(shape, span, ENV_HANDLE::HOLD).x) * 2.0f;

  // Двойная длина спада от его начала — ровно половина такта
  this->dragHandle(ENV_HANDLE::DECAY, this->at(halfX, shape.sustain));
  CHECK(this->text("decay") == "1/2");
}

TEST_CASE_FIXTURE(EnvFixture, "Ручка изгиба: атака вверх выпуклее, спад вниз круче, Ctrl тоньше, двойной клик — прямая") {
  const Rml::Vector2f attack = this->handle(ENV_HANDLE::ATTACK_CURVE);

  this->dragTo(attack, attack - Rml::Vector2f(0.0f, 22.0f));
  CHECK(this->value(this->env, "attackCurve") == doctest::Approx(0.2f).epsilon(0.02));

  const Rml::Vector2f decay = this->handle(ENV_HANDLE::DECAY_CURVE);

  this->dragTo(decay, decay + Rml::Vector2f(0.0f, 22.0f));
  CHECK(this->value(this->env, "decayCurve") == doctest::Approx(0.2f).epsilon(0.02));

  const Rml::Vector2f release = this->handle(ENV_HANDLE::RELEASE_CURVE);

  this->dragTo(release, release - Rml::Vector2f(0.0f, 22.0f), CTRL);
  CHECK(this->value(this->env, "releaseCurve") == doctest::Approx(-0.02f).epsilon(0.02));

  this->moveMouse(this->handle(ENV_HANDLE::ATTACK_CURVE));
  this->press();
  this->release();
  this->press();
  this->release();
  CHECK(this->value(this->env, "attackCurve") == 0.0f);
  CHECK(this->value(this->env, "decayCurve") != 0.0f);

  // Двойной клик по узлу ничего не сбрасывает: у узлов нет одного значения по умолчанию
  this->apply(SetParameter{ this->env, "decay", envTime("decay", 0.6f) });
  this->apply(SetParameter{ this->env, "sustain", 0.3f });

  const ParameterValues before = this->model().findModule(this->env)->parameters;

  this->moveMouse(this->handle(ENV_HANDLE::DECAY));
  this->press();
  this->release();
  this->press();
  this->release();
  CHECK(this->model().findModule(this->env)->parameters == before);
}

TEST_CASE_FIXTURE(EnvFixture, "Хост видит жесты: у узла спада два параметра, оба закрыты") {
  this->drainHostEvents();

  const Rml::Vector2f from = this->handle(ENV_HANDLE::DECAY);

  this->moveMouse(from);
  this->press();
  this->moveMouse(from + Rml::Vector2f(18.0f, 30.0f));

  const auto started = this->drainHostEvents();

  SUBCASE("Отпускание узла перед закрытием редактора") {
    this->release();
    this->view.reset();
  }

  SUBCASE("Закрытие редактора во время движения узла") {
    this->view.reset();
  }

  const auto finished = this->drainHostEvents();

  for (const char* key : { "decay", "sustain" }) {
    const clap_id slot = *this->instance->slots.findSlot(this->env, key);

    CHECK(std::ranges::count_if(started, [slot](const SentEvent& event) {
      return event.slot == slot && event.type == CLAP_EVENT_PARAM_GESTURE_BEGIN;
    }) == 1);
    CHECK(std::ranges::count_if(finished, [slot](const SentEvent& event) {
      return event.slot == slot && event.type == CLAP_EVENT_PARAM_GESTURE_END;
    }) == 1);
  }

  CHECK(this->instance->stepDepth == 0);
}

TEST_CASE_FIXTURE(EnvFixture, "Мимо ручек экран не тянется и блок не едет, ручка под мышью подсвечена") {
  const SynthModel before = this->model();
  const Rml::Vector2f blockAt = this->offset(this->block(this->env));
  const Rml::Vector2f empty = this->at(0.97f, 0.97f);

  REQUIRE(this->screen()->findHandles(empty).empty());

  this->dragTo(empty, empty + Rml::Vector2f(-30.0f, 20.0f));
  CHECK(this->offset(this->block(this->env)) == blockAt);
  CHECK(this->model().findModule(this->env)->parameters == before.findModule(this->env)->parameters);

  this->moveMouse(this->handle(ENV_HANDLE::RELEASE));
  CHECK(this->screen()->getHighlight() == ENV_HANDLE::RELEASE);

  this->moveMouse(empty);
  CHECK_FALSE(this->screen()->getHighlight().has_value());
}

TEST_CASE("Огибающая на экране: стадии по времени, отпускание сразу от узла Sustain, кривые как у звука (D-148)") {
  const EnvShape shape = makeShape();
  const float span = fitEnvSpan(shape);

  CHECK(span == 0.75f);

  const std::vector<Rml::Vector2f> line = traceEnv(shape, span, 8);
  const float width = 1.0f;

  CHECK(line.front().x == 0.0f);
  CHECK(line.front().y == 0.0f);
  CHECK(line.back().x == doctest::Approx(0.65f / 0.75f));
  CHECK(line.back().y == 0.0f);

  CHECK(getEnvHandlePoint(shape, span, ENV_HANDLE::ATTACK).x == doctest::Approx(0.1f / 0.75f * width));
  CHECK(getEnvHandlePoint(shape, span, ENV_HANDLE::HOLD).x == doctest::Approx(0.15f / 0.75f * width));
  CHECK(getEnvHandlePoint(shape, span, ENV_HANDLE::DECAY).y == 0.5f);
  CHECK(getEnvReleaseStart(shape, span) == getEnvHandlePoint(shape, span, ENV_HANDLE::DECAY).x);

  // Узел Sustain — точка на линии, за ним сразу спад отпускания, без ровного участка
  const auto sustain = std::ranges::find_if(line, [&](Rml::Vector2f point) {
    return point.x == getEnvHandlePoint(shape, span, ENV_HANDLE::DECAY).x && point.y == shape.sustain;
  });

  REQUIRE(sustain != line.end());
  CHECK(std::next(sustain)->y == shape.sustain);
  CHECK(std::next(sustain, 2)->y < shape.sustain);
  CHECK(std::next(sustain, 2)->x > sustain->x);

  // Ручка изгиба на линии: середина стадии по тем же формулам, что и звук
  EnvShape curved = shape;
  curved.attackCurve = 1.0f;

  CHECK(getEnvHandlePoint(curved, span, ENV_HANDLE::ATTACK_CURVE).y == doctest::Approx(shapeEnvStage(0.5f, 1.0f)));
  CHECK(shapeEnvStage(0.5f, 1.0f) > 0.8f);

  curved.decayCurve = 0.5f;
  curved.releaseCurve = -0.5f;
  CHECK(getEnvHandlePoint(curved, span, ENV_HANDLE::DECAY_CURVE).y == doctest::Approx(1.0f - 0.5f * shapeEnvStage(0.5f, 0.5f)));
  CHECK(getEnvHandlePoint(curved, span, ENV_HANDLE::RELEASE_CURVE).y == doctest::Approx(0.5f * (1.0f - shapeEnvStage(0.5f, -0.5f))));
  CHECK(getEnvHandlePoint(curved, span, ENV_HANDLE::RELEASE_CURVE).x == doctest::Approx(getEnvReleaseStart(shape, span) + 0.15f / span));

  // Линия проходит через ручки изгиба: середина стадии на линии
  const std::vector<Rml::Vector2f> bent = traceEnv(curved, span, 2);

  CHECK(bent[1].y == doctest::Approx(getEnvHandlePoint(curved, span, ENV_HANDLE::ATTACK_CURVE).y));
  CHECK(bent[4].y == doctest::Approx(getEnvHandlePoint(curved, span, ENV_HANDLE::DECAY_CURVE).y));
  CHECK(bent[7].y == doctest::Approx(getEnvHandlePoint(curved, span, ENV_HANDLE::RELEASE_CURVE).y));

  for (const ENV_HANDLE node : { ENV_HANDLE::ATTACK, ENV_HANDLE::HOLD, ENV_HANDLE::DECAY, ENV_HANDLE::RELEASE }) {
    CAPTURE((int)node);
    CHECK(findEnvStageTime(shape, span, node, getEnvHandlePoint(shape, span, node).x) > 0.0f);
  }

  CHECK(findEnvStageTime(shape, span, ENV_HANDLE::ATTACK, getEnvHandlePoint(shape, span, ENV_HANDLE::ATTACK).x) == doctest::Approx(0.1f));
  CHECK(findEnvStageTime(shape, span, ENV_HANDLE::HOLD, getEnvHandlePoint(shape, span, ENV_HANDLE::HOLD).x) == doctest::Approx(0.05f));
  CHECK(findEnvStageTime(shape, span, ENV_HANDLE::DECAY, getEnvHandlePoint(shape, span, ENV_HANDLE::DECAY).x) == doctest::Approx(0.2f));
  CHECK(findEnvStageTime(shape, span, ENV_HANDLE::RELEASE, getEnvHandlePoint(shape, span, ENV_HANDLE::RELEASE).x) == doctest::Approx(0.3f));
  CHECK(findEnvStageTime(shape, span, ENV_HANDLE::HOLD, 0.0f) == 0.0f);
}

TEST_CASE("Огибающая шире замершего масштаба обрезана правым краем, ручки за краем не рисуются и не берутся") {
  EnvShape shape = makeShape();

  shape.release = 2.0f;

  const std::vector<Rml::Vector2f> line = traceEnv(shape, 1.0f, 8);

  CHECK(line.back().x == 1.0f);
  CHECK(line.back().y > 0.0f);
  CHECK(std::ranges::all_of(line, [](Rml::Vector2f point) { return point.x <= 1.0f; }));
  CHECK(getEnvHandlePoint(shape, 1.0f, ENV_HANDLE::RELEASE).x > 1.0f);

  // Правее экрана время растёт дальше: узел можно утянуть за край
  CHECK(findEnvStageTime(shape, 1.0f, ENV_HANDLE::ATTACK, 1.5f) == doctest::Approx(1.5f));
}

TEST_CASE("Подписи сетки: не больше четырёх, без нуля и правого края, в секундах или долях такта (D-148)") {
  EnvShape shape = makeShape();

  // 0,75 с, сетка по 0,1 с: подпись каждой второй линии
  CHECK(getEnvGridLabels(shape, 0.75f) == std::vector<EnvGridLabel>{ { 0.2f / 0.75f, "200 ms" }, { 0.4f / 0.75f, "400 ms" }, { 0.6f / 0.75f, "600 ms" } });

  CHECK(getEnvGridLabels(shape, 5.0f) == std::vector<EnvGridLabel>{ { 0.4f, "2 s" }, { 0.8f, "4 s" } });
  CHECK(getEnvGridLabels(shape, 1.5f) == std::vector<EnvGridLabel>{ { 0.4f / 1.5f, "400 ms" }, { 0.8f / 1.5f, "800 ms" }, { 1.2f / 1.5f, "1.2 s" } });

  for (const float span : { 0.01f, 0.015f, 0.75f, 1.5f, 7.5f, 50.0f }) {
    CAPTURE(span);

    const std::vector<EnvGridLabel> labels = getEnvGridLabels(shape, span);

    CHECK(labels.size() >= 1);
    CHECK(labels.size() <= 4);
    CHECK(std::ranges::all_of(labels, [](const EnvGridLabel& label) { return label.x > 0.0f && label.x <= 0.8f; }));
  }

  // Такт при 120 BPM — 2 с. Половина такта: сетка по 1/16, подписи через линию
  shape.isSynced = true;
  CHECK(getEnvGridLabels(shape, 1.0f) == std::vector<EnvGridLabel>{ { 0.25f, "1/8" }, { 0.5f, "1/4" }, { 0.75f, "3/8" } });
  CHECK(getEnvGridLabels(shape, 4.0f).front().text == "1/2");
  CHECK(getEnvGridLabels(shape, 4.0f)[1].text == "1 bar");
  CHECK(getEnvGridLabels(shape, 8.0f)[1].text == "2 bars");
  CHECK(getEnvGridLabels(shape, 4.0f)[2].text == "1.5 bars");
}

TEST_CASE_FIXTURE(EnvFixture, "Подписи сетки на экране: текст поверх сетки, мышь проходит сквозь него") {
  const auto labels = [this] {
    std::vector<std::string> texts;
    Rml::ElementList elements;

    this->screen()->QuerySelectorAll(elements, ".env-label");

    for (Rml::Element* element : elements) {
      texts.push_back(element->GetInnerRML());
    }

    return texts;
  };

  const std::vector<EnvGridLabel> expected = getEnvGridLabels(this->screen()->getShape(), this->screen()->getSpan());

  REQUIRE(labels().size() == expected.size());
  CHECK(labels().front() == expected.front().text);

  this->apply(SetParameter{ this->env, "sync", 1.0f });
  CHECK(labels() != std::vector<std::string>{});
  CHECK(labels().front().find('/') != std::string::npos);

  // Ручка под подписью всё равно берётся
  Rml::Element* label = this->screen()->QuerySelector(".env-label");

  this->moveMouse(this->center(label));
  CHECK(this->context->GetHoverElement() == this->screen());
}

TEST_CASE_FIXTURE(EnvFixture, "Узел, утянутый за правый край, удлиняет стадию, после отпускания огибающая снова на экране") {
  const Rml::Vector2f end = this->handle(ENV_HANDLE::DECAY);
  const float decay = findEnvStageTime(this->screen()->getShape(), this->screen()->getSpan(), ENV_HANDLE::DECAY, 1.6f);

  this->moveMouse(end);
  this->press();
  this->moveMouse(this->at(0.9f, 0.5f));
  this->moveMouse(this->at(1.6f, 0.5f));

  // Пока тянут, масштаб замер: отпускание за краем, его не видно и не взять
  CHECK(getEnvHandlePoint(this->screen()->getShape(), this->screen()->getSpan(), ENV_HANDLE::RELEASE).x > 1.0f);
  CHECK(this->screen()->findHandles(this->handle(ENV_HANDLE::RELEASE)).empty());

  this->release();

  const EnvShape shape = this->screen()->getShape();

  CHECK(shape.decay == doctest::Approx(decay).epsilon(0.02));
  CHECK(getEnvHandlePoint(shape, this->screen()->getSpan(), ENV_HANDLE::RELEASE).x <= 1.0f);
}

TEST_CASE("Масштаб и сетка: круглые секунды в режиме ms, доли такта в режиме BPM") {
  EnvShape shape = makeShape();

  CHECK(getEnvGridStep(shape, 1.0f) == doctest::Approx(0.2f));

  shape.release = 3.0f;
  CHECK(fitEnvSpan(shape) == 5.0f);

  shape.release = 5.0f;
  CHECK(fitEnvSpan(shape) == 7.5f);

  shape = { .attack = 0.001f, .decay = 0.001f, .release = 0.001f };
  CHECK(fitEnvSpan(shape) == doctest::Approx(0.01f));

  // 0,65 с при 120 BPM — чуть больше такта в половину: масштаб в целый такт, сетка по восьмым
  shape = makeShape();
  shape.isSynced = true;
  CHECK(fitEnvSpan(shape) == 1.0f);
  CHECK(getEnvGridStep(shape, 1.0f) == doctest::Approx(0.125f));
}

TEST_CASE("Ручки на одном месте: выбор по первому движению") {
  const std::array<ENV_HANDLE, 2> peak = { ENV_HANDLE::ATTACK, ENV_HANDLE::HOLD };
  const std::array<ENV_HANDLE, 2> corner = { ENV_HANDLE::HOLD, ENV_HANDLE::DECAY };

  CHECK(pickEnvHandle(peak, { 3.0f, 1.0f }, false) == ENV_HANDLE::ATTACK);
  CHECK(pickEnvHandle(peak, { -3.0f, 1.0f }, false) == ENV_HANDLE::ATTACK);
  CHECK(pickEnvHandle(peak, { 3.0f, 1.0f }, true) == ENV_HANDLE::HOLD);
  CHECK(pickEnvHandle(corner, { 0.0f, 3.0f }, false) == ENV_HANDLE::DECAY);
  CHECK(pickEnvHandle(corner, { 3.0f, 0.0f }, false) == ENV_HANDLE::HOLD);
  CHECK(pickEnvHandle(corner, { 0.0f, 3.0f }, true) == ENV_HANDLE::DECAY);

  CHECK(getEnvCurveDirection(ENV_HANDLE::ATTACK_CURVE) == 1.0f);
  CHECK(getEnvCurveDirection(ENV_HANDLE::RELEASE_CURVE) == -1.0f);
  CHECK(getEnvCurveDirection(ENV_HANDLE::DECAY) == 0.0f);
}

TEST_CASE_FIXTURE(EnvFixture, "Указатель ENV следует за звуком только в фокусе и не запрашивает лишних кадров (D-136)") {
  REQUIRE(this->plugin->activate(this->plugin, 48000, 1, 256));
  Engine& engine = this->instance->engine;
  std::array<float, 256> left{}, right{};
  engine.noteOn({ -1, 0, 0, 60 }, 1.0f);
  engine.process(left.data(), right.data(), 256);
  this->frame();
  CHECK_FALSE(this->screen()->getPointer());

  this->click(this->blockTitle(this->env));
  REQUIRE(this->screen()->getPointer());
  this->frame(); // Завершаем обновление матрицы после смены фокуса
  const float first = *this->screen()->getPointer();
  CHECK_FALSE(this->view->update());

  engine.process(left.data(), right.data(), 256);
  CHECK(this->view->update());
  REQUIRE(this->screen()->getPointer());
  CHECK(*this->screen()->getPointer() > first);
  CHECK_FALSE(this->view->update());

  this->panCanvas({ 1000, 280 }, { 1000, 520 });
  this->click(this->blockTitle(this->findModule("oscillator")));
  CHECK_FALSE(this->screen()->getPointer());
  this->click(this->blockTitle(this->env));
  CHECK(this->screen()->getPointer().has_value());
  this->plugin->reset(this->plugin);
  this->frame();
  CHECK_FALSE(this->screen()->getPointer());
  this->plugin->deactivate(this->plugin);
}

TEST_CASE("Положение указателя ENV следует за длительностью стадий") {
  const EnvShape shape = makeShape();
  const auto check = [&](float position, float time) {
    const float x = getEnvPointerX(shape, 0.5f, position);

    CAPTURE(position);
    CHECK(x == doctest::Approx(time / 0.5f));
  };

  check(0.5f, 0.05f);
  check(1.5f, 0.125f);
  check(2.5f, 0.25f);
  check(3.0f, 0.35f);
  check(4.0f, 0.35f);
  check(4.5f, 0.50f);
  check(4.9f, 0.62f);
}

TEST_CASE_FIXTURE(EnvFixture, "ENV и LFO одинакового размера, стадии и изгибы разделены в одном ряду") {
  this->apply(AddModule{ "lfo", this->model().findModule(this->env)->owner });
  const ModuleId lfo = this->findModule("lfo");
  auto* panel = this->block(this->env);
  auto* other = this->block(lfo);
  REQUIRE(other);
  CHECK(this->size(panel) == this->size(other));
  CHECK(this->size(this->screen()) == this->size(other->QuerySelector("lfo-screen")));

  auto* divider = panel->QuerySelector(".knob-divider");
  REQUIRE(divider);
  const auto release = this->center(this->knob(this->env, "release"));
  const auto curve = this->center(this->knob(this->env, "attackCurve"));
  CHECK(release.y == curve.y);
  CHECK(release.x < this->center(divider).x);
  CHECK(curve.x > this->center(divider).x);
}
