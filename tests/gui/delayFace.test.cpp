#include <doctest/doctest.h>

#include "../../gui/delayScreen/delayScreen.h"
#include "../../gui/meshBuilder/meshBuilder.h"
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

TEST_CASE_FIXTURE(EditorFixture, "Delay: модуляция вокруг 250 мс сохраняет масштаб обеих дорожек") {
  this->apply(AddModule{ "delay" });
  auto* screen = dynamic_cast<DelayScreen*>(this->get("delay-screen"));
  REQUIRE(screen);
  screen->setShape({ 0.25f, 0.1f, 0.5f, false });
  const float window = screen->getWindowSeconds();
  for (float time : { 0.249f, 0.251f, 0.24f, 0.26f, 0.25f }) {
    screen->setShape({ time, 0.1f, 0.5f, false });
    CHECK(screen->getWindowSeconds() == window);
  }
  screen->setShape({ 0.25f, 4.0f, 0.5f, true });
  CHECK(screen->getWindowSeconds() > window);
  screen->setShape({ 0.001f, 0.002f, 0.5f, true });
  CHECK(screen->getWindowSeconds() < window);
}

TEST_CASE_FIXTURE(EditorFixture, "Delay: фоновая сетка растягивается по времени каждого канала") {
  struct Screen : DelayScreen {
    using DelayScreen::DelayScreen;
    using DelayScreen::build;
  } screen("delay-screen");

  const auto grid = [&](DelayShape shape) {
    screen.setShape(shape);
    MeshBuilder builder;
    screen.build(builder, { 180, 60 }, 1);
    std::vector<Rml::Vector2f> lines;
    for (const auto& vertex : builder.takeMesh().vertices) {
      if (vertex.colour.alpha == 48 && (vertex.position.y == 0 || vertex.position.y == 30)) {
        lines.push_back(vertex.position);
      }
    }
    return lines;
  };
  const auto hasTick = [](const auto& lines, float x, float y) {
    return std::ranges::find(lines, Rml::Vector2f(x, y)) != lines.end();
  };
  const auto initial = grid({ 0.2f, 0.1f, 0, true });
  CHECK(hasTick(initial, 40, 0));
  CHECK(hasTick(initial, 20, 30));
  const auto edited = grid({ 0.25f, 0.15f, 0, true });
  CHECK(hasTick(edited, 50, 0));
  CHECK(hasTick(edited, 30, 30));
  const auto linked = grid({ 0.25f, 0.25f, 0, false });
  CHECK(hasTick(linked, 50, 0));
  CHECK(hasTick(linked, 50, 30));
}
