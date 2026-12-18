#include <doctest/doctest.h>

#include "../../engine/preset/preset.h"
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
