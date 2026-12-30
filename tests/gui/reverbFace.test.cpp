#include <doctest/doctest.h>
#include <cmath>

#include "../../gui/reverbScreen/reverbScreen.h"
#include "./editorFixture.h"

TEST_CASE_FIXTURE(EditorFixture, "Reverb: Hall, два ряда ручек и отдельная выходная секция") {
  this->apply(AddModule{ "reverb" });
  const auto id = this->findModule("reverb");
  CHECK(this->count(".reverb-mode") == 4);
  CHECK(this->text(this->get(".reverb-mode.is-on")) == "Hall");
  CHECK(this->count(".reverb-mode[data-action]") == 0);
  CHECK(this->count(".reverb-face knob") == 11);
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
