#include <doctest/doctest.h>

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
