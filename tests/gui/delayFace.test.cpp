#include <doctest/doctest.h>

#include "./editorFixture.h"

TEST_CASE_FIXTURE(EditorFixture, "Delay: Link скрывает Time R и сохраняет положение остальных ручек") {
  this->apply(AddModule{ "delay" });
  const auto id = this->findModule("delay");
  this->apply(SetModulePosition{ id, { 30, 180 } });
  const auto size = this->size(this->block(id));
  const auto feedback = this->center(this->knob(id, "feedback"));
  const auto mix = this->center(this->knob(id, "mix"));
  CHECK_FALSE(this->cell(id, "timeR")->IsVisible(true));
  CHECK(this->text(this->cell(id, "timeL")->QuerySelector(".knob-name")) == "Time");
  this->click(this->get(".delay-link"));
  CHECK(this->cell(id, "timeR")->IsVisible(true));
  CHECK(this->text(this->cell(id, "timeL")->QuerySelector(".knob-name")) == "Time L");
  CHECK(this->size(this->block(id)) == size);
  CHECK(this->center(this->knob(id, "feedback")) == feedback);
  CHECK(this->center(this->knob(id, "mix")) == mix);
  this->click(this->get(".delay-pingPong"));
  CHECK(this->value(id, "pingPong") == 1);
  this->click(this->get(".delay-crossfade"));
  CHECK(this->value(id, "crossfade") == 1);
  this->click(this->get(".delay-sync"));
  CHECK(this->value(id, "sync") == 0);
}

TEST_CASE_FIXTURE(EditorFixture, "Delay: в голосе видны выбор и доступное деление при смене темпа в тишине") {
  const auto generator = this->findModule("generator");
  this->apply(AddModule{ "delay", generator });
  this->openGenerator();
  auto* label = this->get(".delay-label");
  CHECK(this->text(label).find("1/4 · 500 ms") != std::string::npos);
  this->instance->hostTempo = 40;
  this->frame();
  CHECK(this->text(label).find("1/4 → 1/4T · 1000 ms") != std::string::npos);
  this->instance->hostTempo = 120;
  this->frame();
  CHECK(this->text(label).find("1/4 · 500 ms") != std::string::npos);
}
