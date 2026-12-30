#include <doctest/doctest.h>
#include <cmath>

#include "../../gui/reverbScreen/reverbScreen.h"
#include "./editorFixture.h"

TEST_CASE_FIXTURE(EditorFixture, "Reverb: Hall, два ряда ручек и отдельная выходная секция") {
  this->apply(AddModule{ "reverb" });
  const auto id = this->findModule("reverb");
  const auto size = this->size(this->block(id));
  const auto mix = this->center(this->knob(id, "mix"));
  CHECK_FALSE(this->cell(id, "erBalance")->IsVisible(true));
  CHECK(this->count(".reverb-mode") == 4);
  CHECK(this->text(this->get(".reverb-mode.is-on")) == "Hall");
  CHECK(this->count(".reverb-mode[data-action]") == 2);
  this->click(this->get(".reverb-mode[data-value=\"1\"]"));
  CHECK(this->value(id, "type") == 1);
  CHECK(this->cell(id, "erBalance")->IsVisible(true));
  CHECK(this->value(id, "erBalance") == 50);
  CHECK(this->size(this->block(id)) == size);
  CHECK(this->center(this->knob(id, "mix")) == mix);
  CHECK(this->center(this->knob(id, "erBalance")).x < mix.x);
  CHECK(this->text(this->get(".reverb-mode.is-on")) == "Room");
  this->click(this->get(".reverb-mode[data-value=\"0\"]"));
  CHECK(this->value(id, "type") == 0);
  CHECK_FALSE(this->cell(id, "erBalance")->IsVisible(true));
  CHECK(this->count(".reverb-face knob") == 12);
  const auto point = [&](const char* key) { return this->center(this->knob(id, key)); };
  CHECK(point("preDelay").y < point("diffusion").y);
  CHECK(point("size").x == point("modDepth").x);
  CHECK(point("size").x < point("mix").x);
  CHECK(point("mix").x < point("pan").x);
  CHECK(point("pan").x < point("level").x);
  CHECK(point("level").x < this->offset(this->block(id)).x + this->size(this->block(id)).x);
}

TEST_CASE_FIXTURE(EditorFixture, "Reverb: фронт занимает до 30 %, длина хвоста логарифмическая") {
  this->apply(AddModule{ "reverb" });
  const auto id = this->findModule("reverb");
  const auto shape = [&]() {
    auto* screen = dynamic_cast<ReverbScreen*>(this->get("reverb-screen"));
    REQUIRE(screen);
    return screen->getShape();
  };
  this->apply(SetParameter{ id, "attack", 0 });
  this->apply(SetParameter{ id, "preDelay", 0 });
  this->apply(SetParameter{ id, "decay", 0.2f });
  CHECK(shape().start() == 0);
  CHECK(shape().peak() == 0);
  const float shortest = shape().end();
  CHECK(shortest > 0);
  this->apply(SetParameter{ id, "decay", std::sqrt(0.2f * 30) });
  CHECK(shape().end() == doctest::Approx((shortest + 0.7f) / 2));
  this->apply(SetParameter{ id, "decay", 30 });
  CHECK(shape().end() == doctest::Approx(0.7));
  this->apply(SetParameter{ id, "preDelay", 500 });
  this->apply(SetParameter{ id, "attack", 300 });
  CHECK(shape().peak() == doctest::Approx(0.3));
  CHECK(shape().end() == doctest::Approx(1));
}

TEST_CASE_FIXTURE(EditorFixture, "Reverb: экран в голосе отслеживает параметры отражений") {
  this->apply(AddModule{ "reverb", this->findModule("generator") });
  this->openGenerator();
  const auto id = this->findModule("reverb");
  this->apply(SetParameter{ id, "diffusion", 0 });
  this->apply(SetParameter{ id, "size", 200 });
  this->apply(SetParameter{ id, "damping", 500 });
  auto* screen = dynamic_cast<ReverbScreen*>(this->get("reverb-screen"));
  REQUIRE(screen);
  CHECK(screen->getShape().diffusion == 0);
  CHECK(screen->getShape().size == 1);
  CHECK(screen->getShape().damping == 0);
}

TEST_CASE_FIXTURE(EditorFixture, "Reverb: живые отражения только в фокусе, до десяти экранов, без лишних кадров") {
  this->apply(AddModule{ "reverb" });
  const auto id = this->findModule("reverb");
  const auto generator = this->findModule("generator");
  const auto output = this->model().getOutputId();
  this->apply(Disconnect{ { generator, "out", output, "in" } });
  this->apply(Connect{ { generator, "out", id, "in" } });
  this->apply(Connect{ { id, "out", output, "in" } });
  for (int i = 0; i < 10; ++i) this->apply(AddModule{ "lfo" });
  std::set<ModuleId> focus{ id, generator };
  for (const auto& [key, module] : this->model().getModules()) {
    if (!module.owner && module.descriptor->type == "lfo") focus.insert(key);
  }

  REQUIRE(this->plugin->activate(this->plugin, 48000, 1, 256));
  auto& engine = this->instance->engine;
  std::array<float, 256> left{}, right{};
  const auto process = [&]() { engine.process(left.data(), right.data(), 256); };
  auto* screen = dynamic_cast<ReverbScreen*>(this->get("reverb-screen"));
  REQUIRE(screen);
  this->view->setFocused({ id });
  process();
  this->frame();
  CHECK(screen->getActivity().light == 0);
  this->view->setFocused({});
  engine.noteOn({ -1, 0, 0, 60 }, 1);
  for (int i = 0; i < 50; ++i) process();
  this->frame();
  CHECK(screen->getActivity().light == 0);
  this->view->setFocused(focus);
  this->frame();
  CHECK(screen->getActivity().light == 0);
  focus.erase(*focus.rbegin());
  this->view->setFocused(focus);
  this->frame();
  const auto live = screen->getActivity();
  CHECK(live.light > 0);
  CHECK_FALSE(this->view->update());
  process();
  CHECK(this->view->update());
  CHECK(screen->getActivity().sweep > live.sweep);
  CHECK(screen->getActivity().motionA != live.motionA);
  CHECK_FALSE(this->view->update());
  this->view->setFocused({});
  this->frame();
  CHECK(screen->getActivity().light == 0);
  this->view->setFocused({ id });
  this->frame();
  CHECK(screen->getActivity().light > 0);
  this->plugin->reset(this->plugin);
  this->frame();
  CHECK(screen->getActivity().light == 0);
  CHECK_FALSE(this->view->update());
  this->plugin->deactivate(this->plugin);
}

TEST_CASE_FIXTURE(EditorFixture, "Room: ранние отражения и поздний хвост светятся независимо") {
  float balance = 50;
  SUBCASE("Только ранние") { balance = 0; }
  SUBCASE("Обе ветки") { balance = 50; }
  SUBCASE("Только поздние") { balance = 100; }

  this->apply(AddModule{ "reverb" });
  const auto id = this->findModule("reverb");
  const auto generator = this->findModule("generator");
  const auto output = this->model().getOutputId();
  this->apply(Disconnect{ { generator, "out", output, "in" } });
  this->apply(Connect{ { generator, "out", id, "in" } });
  this->apply(Connect{ { id, "out", output, "in" } });
  this->apply(SetParameter{ id, "type", 1 });
  this->apply(SetParameter{ id, "erBalance", balance });
  auto* screen = dynamic_cast<ReverbScreen*>(this->get("reverb-screen"));
  REQUIRE(screen);
  CHECK(screen->getShape().room);
  CHECK(screen->getShape().balance == balance / 100);
  CHECK(screen->getShape().lateStart() > screen->getShape().start());

  REQUIRE(this->plugin->activate(this->plugin, 48000, 1, 256));
  auto& engine = this->instance->engine;
  std::array<float, 256> left{}, right{};
  this->view->setFocused({});
  engine.noteOn({ -1, 0, 0, 60 }, 1);
  for (int i = 0; i < 50; ++i) engine.process(left.data(), right.data(), 256);
  this->frame();
  CHECK(screen->getActivity() == ReverbActivity{});
  this->view->setFocused({ id });
  this->frame();
  const auto live = screen->getActivity();
  CHECK((live.earlyLight > 0) == (balance < 100));
  CHECK((live.earlySweep > 0) == (balance < 100));
  CHECK((live.light > 0) == (balance > 0));
  CHECK((live.sweep > 0) == (balance > 0));
  CHECK_FALSE(this->view->update());
  this->plugin->reset(this->plugin);
  this->frame();
  CHECK(screen->getActivity() == ReverbActivity{});
  CHECK_FALSE(this->view->update());
  this->plugin->deactivate(this->plugin);
}
