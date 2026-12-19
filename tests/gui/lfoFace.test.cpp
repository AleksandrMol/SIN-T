#include <doctest/doctest.h>

#include "../../engine/preset/preset.h"
#include "../../gui/lfoScreen/lfoScreen.h"
#include "../../gui/wireLayer/wireLayer.h"
#include "./editorFixture.h"

struct LfoFaceFixture : EditorFixture {
  ModuleId lfo;

  LfoFaceFixture() {
    this->apply(AddModule{ "lfo" });
    this->lfo = this->findModule("lfo");
    this->apply(SetModulePosition{ this->lfo, { 40, 180 } });
  }

  Rml::Element* part(const std::string& selector) const {
    auto* element = this->block(this->lfo)->QuerySelector(selector);

    REQUIRE_MESSAGE(element, selector);
    return element;
  }

  Rml::Vector2f point(float x, float y) const {
    auto* screen = this->part("lfo-screen");
    const auto area = this->size(screen) - Rml::Vector2f(12);
    return this->offset(screen) + Rml::Vector2f(6 + x * area.x, 6 + (1 - y) * area.y);
  }

  void twice(float x, float y) {
    this->moveMouse(this->point(x, y));
    this->press();
    this->release();
    this->press();
    this->release();
  }

  const LfoShape& shape() const {
    return this->model().findModule(this->lfo)->lfoShape;
  }

  bool visible(const char* parameter) const {
    return this->cell(this->lfo, parameter)->IsVisible(true);
  }
};

TEST_CASE_FIXTURE(LfoFaceFixture, "LFO: шесть сочетаний типа и режима сохраняют геометрию панели") {
  auto* screen = this->part("lfo-screen");
  const auto size = this->size(this->block(this->lfo));
  const auto phase = this->center(this->cell(this->lfo, "phase"));
  const auto delay = this->center(this->cell(this->lfo, "delay"));

  for (int type : { 0, 1 }) {
    this->apply(SetParameter{ this->lfo, "type", (float)type });

    for (int mode : { 0, 1, 2 }) {
      CAPTURE(type);
      CAPTURE(mode);
      this->apply(SetParameter{ this->lfo, "mode", (float)mode });
      CHECK(this->part("lfo-screen") == screen);
      CHECK(this->size(this->block(this->lfo)) == size);
      CHECK(this->center(this->cell(this->lfo, "delay")) == delay);
      CHECK(this->center(this->cell(this->lfo, type ? "smooth" : "phase")) == phase);
      CHECK(this->visible("phase") == (type == 0));
      CHECK(this->visible("smooth") == (type == 1 && mode != 2));
      CHECK(this->visible("rate") == (type == 0 || mode != 2));
      CHECK(this->visible("delay") == (mode != 0));
      CHECK(this->visible("fadeIn") == (mode != 0));
      CHECK(this->visible("wave") == (type == 0));
      CHECK(this->visible("gridX") == (type == 0));
      CHECK(this->visible("gridY") == (type == 0));
      CHECK(this->part(".lfo-snap")->IsVisible(true) == (type == 0));
      CHECK(this->part(".lfo-modes")->GetChild(mode)->IsClassSet("is-on"));
    }
  }
}

TEST_CASE_FIXTURE(LfoFaceFixture, "LFO: кнопки панели, подписи и сохранение Classic") {
  const LfoShape shape = { { 0, 0.1f }, { 0.4f, 1 }, { 1, 0 } };

  this->apply(SetLfoShape{ this->lfo, shape });
  CHECK(this->shownValue(this->lfo, "wave") == "Custom");
  CHECK(this->shownValue(this->lfo, "gridX") == "8");
  CHECK(this->shownValue(this->lfo, "gridY") == "4");
  this->click(this->part(".lfo-snap"));
  CHECK(this->part(".lfo-snap")->IsClassSet("is-on"));
  this->click(this->part(".lfo-modes")->GetChild(1));
  CHECK(this->value(this->lfo, "mode") == 1);
  CHECK(this->shownValue(this->lfo, "rate") == "2.00 Hz");
  this->click(this->part(".lfo-sync"));
  CHECK(this->shownValue(this->lfo, "rate") == "1/4");
  CHECK(this->shownValue(this->lfo, "delay") == "0");
  this->click(this->part(".lfo-polarity"));
  CHECK(this->value(this->lfo, "polarity") == 1);
  this->click(this->part(".block-header [data-step=\"1\"]"));
  CHECK(this->shownValue(this->lfo, "type") == "Random");
  this->click(this->part(".block-header [data-step=\"-1\"]"));
  CHECK(this->shownValue(this->lfo, "type") == "Classic");
  CHECK(this->model().findModule(this->lfo)->lfoShape == shape);
}

TEST_CASE_FIXTURE(LfoFaceFixture, "LFO: шесть шаблонов до первой правки, сетка хранится в пресете") {
  for (int i = 0; i < 6; i++) {
    this->click(this->part("[data-key=\"wave\"][data-step=\"1\"]"));
    CHECK(this->shownValue(this->lfo, "wave") != "Custom");
  }

  CHECK(this->shownValue(this->lfo, "wave") == "Saw Up");
  this->apply(SetParameter{ this->lfo, "gridX", 64 });
  this->apply(SetParameter{ this->lfo, "gridY", 32 });
  this->click(this->part(".lfo-snap"));
  this->apply(SetParameter{ this->lfo, "type", 1 });
  const auto loaded = loadModel(&this->instance->registry, saveModel(this->model()));

  REQUIRE(loaded);
  const auto& values = loaded->findModule(this->lfo)->parameters;
  CHECK(values.at("gridX") == 64);
  CHECK(values.at("gridY") == 32);
  CHECK(values.at("snap") == 1);
}

TEST_CASE_FIXTURE(LfoFaceFixture, "LFO: скрытая Phase не оставляет провод над Smooth, маршрут сохраняется") {
  this->apply(AddRoute{ { { this->lfo, "out" }, { this->lfo, "phase" }, 0.2f } });
  auto* wires = dynamic_cast<WireLayer*>(this->get("#wires"));
  REQUIRE(wires);
  const auto count = wires->buildMesh().vertices.size();

  this->apply(SetParameter{ this->lfo, "type", 1 });
  CHECK(wires->buildMesh().vertices.size() < count);
  CHECK(findRoute(this->model(), this->lfo, this->lfo, "phase") != nullptr);
  this->apply(SetParameter{ this->lfo, "type", 0 });
  CHECK(wires->buildMesh().vertices.size() == count);
}

TEST_CASE_FIXTURE(LfoFaceFixture, "LFO: Snap, скачок, отмена всего жеста и повтор") {
  this->click(this->part(".lfo-snap"));
  this->twice(0.39f, 0.79f);
  REQUIRE(this->shape().size() == 3);
  CHECK(this->shape()[1].x == 0.375f);
  CHECK(this->shape()[1].y == 0.75f);
  const auto before = this->shape();

  this->dragTo(this->point(0.375f, 0.75f), this->point(1.1f, 0.45f));
  CHECK(this->shape()[1].x == 1);
  CHECK(this->shape()[1].y == 0.5f);
  const auto after = this->shape();
  REQUIRE(this->backend->undo());
  this->frame();
  CHECK(this->shape() == before);
  REQUIRE(this->backend->redo());
  this->frame();
  CHECK(this->shape() == after);
  const auto loaded = loadModel(&this->instance->registry, saveModel(this->model()));
  REQUIRE(loaded);
  CHECK(loaded->findModule(this->lfo)->lfoShape == after);
  this->twice(1, 0.5f);
  CHECK(this->shape().size() == 2);
}

TEST_CASE_FIXTURE(LfoFaceFixture, "LFO: независимые края, предел узлов и защита Random") {
  this->twice(0, 0);
  CHECK(this->shownValue(this->lfo, "wave") == "Saw Up");
  this->dragTo(this->point(0, 0), this->point(0.25f, 1.2f));
  REQUIRE(this->shape().size() == 2);
  CHECK(this->shape().front().x == 0);
  CHECK(this->shape().front().y == 1);
  CHECK(this->shape().back().y == 1);

  LfoShape full(MAX_LFO_NODES - 1, { 0, 0 });
  full.back().x = 1;
  this->apply(SetLfoShape{ this->lfo, full });
  this->twice(0.25f, 0.8f);
  REQUIRE(this->shape().size() == MAX_LFO_NODES);
  const auto saved = this->shape();
  this->twice(0.75f, 0.5f);
  CHECK(this->shape() == saved);
  this->apply(SetParameter{ this->lfo, "type", 1 });
  this->twice(0.25f, 0.8f);
  this->dragTo(this->point(0, 0), this->point(0, 1));
  CHECK(this->shape() == saved);
}

TEST_CASE_FIXTURE(LfoFaceFixture, "LFO: изгиб за линию и выпрямление за маркер") {
  this->dragTo(this->point(0.25f, 0.25f), this->point(0.25f, 0.85f));
  REQUIRE(this->shape().size() == 2);
  CHECK(this->shape()[0].curve == 2);
  this->twice(0.5f, 0.944f);
  REQUIRE(this->shape().size() == 2);
  CHECK(this->shape()[0].curve == 0);
}

TEST_CASE_FIXTURE(LfoFaceFixture, "LFO: внутренний узел можно отделить от совпавшего края") {
  this->apply(SetLfoShape{ this->lfo, { { 0, 0 }, { 0, 0 }, { 0.4f, 1 }, { 1, 0 } } });
  this->dragTo(this->point(0, 0), this->point(0.7f, 0.5f));
  CHECK(this->shape().front().y == 0);
  CHECK(this->shape()[1].x == 0.4f);
  CHECK(this->shape()[1].y == doctest::Approx(0.5).epsilon(0.03));
}

TEST_CASE_FIXTURE(LfoFaceFixture, "LFO: захват рядом с узлом и сбоку от почти вертикальной линии") {
  this->apply(SetLfoShape{ this->lfo, { { 0, 0 }, { 0.4f, 0 }, { 0.42f, 1 }, { 1, 1 } } });
  const auto nearLine = this->point(0.405f, 0.25f) + Rml::Vector2f(8, 0);
  this->dragTo(nearLine, nearLine - Rml::Vector2f(0, 40));
  CHECK(this->shape()[1].curve == doctest::Approx(1));
  this->dragTo(this->point(0.4f, 0) - Rml::Vector2f(7, 0), this->point(0.2f, 0.4f));
  CHECK(this->shape()[1].x == doctest::Approx(0.2).epsilon(0.03));
  CHECK(this->shape()[1].y == doctest::Approx(0.4).epsilon(0.03));
}

TEST_CASE_FIXTURE(LfoFaceFixture, "Указатель Classic обновляется только в фокусе и скрыт в Random") {
  this->apply(AddRoute{ { { this->lfo, "out" }, { this->findModule("oscillator"), "level" }, 0.1f } });
  auto* screen = dynamic_cast<LfoScreen*>(this->part("lfo-screen"));
  REQUIRE(screen);
  REQUIRE(this->plugin->activate(this->plugin, 48000, 1, 256));
  std::array<float, 256> left{}, right{};
  this->instance->engine.process(left.data(), right.data(), 256);
  this->frame();
  CHECK_FALSE(screen->getPointer());
  this->click(this->blockTitle(this->lfo));
  this->frame();
  REQUIRE(screen->getPointer());
  CHECK_FALSE(this->view->update());
  this->instance->engine.process(left.data(), right.data(), 256);
  CHECK(this->view->update());
  CHECK_FALSE(this->view->update());
  this->apply(SetParameter{ this->lfo, "type", 1 });
  CHECK_FALSE(screen->getPointer());
  this->plugin->deactivate(this->plugin);
}

TEST_CASE_FIXTURE(LfoFaceFixture, "Random читает накопленную историю при фокусе и не рисует лишних кадров") {
  this->apply(SetParameter{ this->lfo, "type", 1 });
  this->apply(AddRoute{ { { this->lfo, "out" }, { this->findModule("oscillator"), "level" }, 0.1f } });
  auto* screen = dynamic_cast<LfoScreen*>(this->part("lfo-screen"));
  REQUIRE(screen);
  REQUIRE(this->plugin->activate(this->plugin, 48000, 1, 256));
  std::array<float, 256> left{}, right{};
  const auto advance = [&] {
    for (int i = 0; i < 10; i++) {
      this->instance->engine.process(left.data(), right.data(), 256);
    }
  };

  advance();
  this->frame();
  CHECK(screen->getHistory().empty());
  this->click(this->blockTitle(this->lfo));
  this->frame();
  CHECK(screen->getHistory().size() > 1);
  CHECK_FALSE(this->view->update());
  advance();
  CHECK(this->view->update());
  CHECK_FALSE(this->view->update());
  this->click(this->blockTitle(this->findModule("generator")));
  this->frame();
  CHECK(screen->getHistory().empty());
  advance();
  CHECK_FALSE(this->view->update());
  this->plugin->deactivate(this->plugin);
}

TEST_CASE_FIXTURE(LfoFaceFixture, "Classic подсвечивает узел и ручку изгиба при наведении на участок") {
  auto* screen = dynamic_cast<LfoScreen*>(this->part("lfo-screen"));
  REQUIRE(screen);
  this->apply(SetLfoShape{ this->lfo, { { 0, 0 }, { 1, 1 } } });

  this->moveMouse(this->point(1, 1));
  REQUIRE(screen->getHighlight());
  CHECK(screen->getHighlight()->index == 1);
  CHECK_FALSE(screen->getHighlight()->curve);

  for (float x : { 0.5f, 0.25f }) {
    this->moveMouse(this->point(x, x));
    REQUIRE(screen->getHighlight());
    CHECK(screen->getHighlight()->index == 0);
    CHECK(screen->getHighlight()->curve);
  }

  this->moveMouse(this->point(0.25f, 0.9f));
  CHECK_FALSE(screen->getHighlight());
  this->moveMouse(this->point(0, 0));
  REQUIRE(screen->getHighlight());
  this->moveMouse(this->point(-0.1f, 0));
  CHECK_FALSE(screen->getHighlight());

  this->moveMouse(this->point(0, 0));
  this->apply(SetParameter{ this->lfo, "type", 1 });
  CHECK_FALSE(screen->getHighlight());
}
