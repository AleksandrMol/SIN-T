#include <doctest/doctest.h>

#include <RmlUi/Core.h>

#include <algorithm>
#include <string>
#include <vector>

#include "../../gui/filterScreen/filterScreen.h"
#include "./editorFixture.h"

struct FilterFixture : EditorFixture {
  ModuleId filter = 0;

  FilterFixture() {
    this->openGenerator();
    this->filter = this->findModule("filter");
  }

  Rml::Element* arrow(const std::string& key, int step) const {
    return this->block(this->filter)->QuerySelector(
      "[data-action=\"step-parameter\"][data-key=\"" + key + "\"][data-step=\"" + std::to_string(step) + "\"]"
    );
  }

  Rml::Element* keytrackButton() const {
    return this->block(this->filter)->QuerySelector(".toggle-button");
  }

  FilterScreen* screen() const {
    return dynamic_cast<FilterScreen*>(this->block(this->filter)->QuerySelector("filter-screen"));
  }
};

TEST_CASE_FIXTURE(FilterFixture, "У каждого параметра фильтра одно место: тип и крутизна — поля, Key track — кнопка, остальное ручки (D-112)") {
  const std::vector<std::string> fields = { "filterType", "slope" };

  for (const ParameterDescriptor& parameter : this->model().findModule(this->filter)->descriptor->parameters) {
    CAPTURE(parameter.key);

    if (parameter.key == "keytrack") {
      CHECK(this->count(cellSelector(this->filter, parameter.key)) == 0);
      continue;
    }

    const bool isField = std::ranges::find(fields, parameter.key) != fields.end();

    CHECK(this->count(cellSelector(this->filter, parameter.key)) == 1);
    CHECK(this->knob(this->filter, parameter.key)->GetTagName() == (isField ? "value-field" : "knob"));
  }

  CHECK(this->keytrackButton() != nullptr);
  CHECK(this->screen() != nullptr);
  CHECK(this->shownValue(this->filter, "filterType") == "Low pass");
  CHECK(this->shownValue(this->filter, "slope") == "6 dB/oct");
}

TEST_CASE_FIXTURE(FilterFixture, "Стрелки переключают тип и крутизну по кругу") {
  this->click(this->arrow("filterType", 1));
  CHECK(this->value(this->filter, "filterType") == 1.0f);
  CHECK(this->shownValue(this->filter, "filterType") == "High pass");

  this->click(this->arrow("filterType", -1));
  this->click(this->arrow("filterType", -1));
  CHECK(this->shownValue(this->filter, "filterType") == "Notch");

  this->click(this->arrow("slope", -1));
  CHECK(this->shownValue(this->filter, "slope") == "48 dB/oct");

  this->click(this->arrow("slope", 1));
  this->click(this->arrow("slope", 1));
  CHECK(this->shownValue(this->filter, "slope") == "12 dB/oct");
}

TEST_CASE_FIXTURE(FilterFixture, "Кнопка Key track включает и выключает, хост видит жест") {
  Rml::Element* button = this->keytrackButton();

  CHECK_FALSE(button->IsClassSet("is-on"));

  this->drainHostEvents();
  this->click(button);

  CHECK(this->value(this->filter, "keytrack") == 1.0f);
  CHECK(this->keytrackButton()->IsClassSet("is-on"));
  CHECK(this->drainHostEvents().size() == 3);

  this->click(this->keytrackButton());
  CHECK(this->value(this->filter, "keytrack") == 0.0f);
  CHECK_FALSE(this->keytrackButton()->IsClassSet("is-on"));
}

TEST_CASE_FIXTURE(FilterFixture, "Экран рисует кривую из параметров без перестройки блока (D-094)") {
  FilterScreen* screen = this->screen();

  REQUIRE(screen != nullptr);
  CHECK(screen->getShape().type == FILTER_TYPE::LOW_PASS);

  this->apply(SetParameter{ this->filter, "filterType", 2.0f });
  this->apply(SetParameter{ this->filter, "slope", 3.0f });
  this->apply(SetParameter{ this->filter, "cutoff", 400.0f });
  this->apply(SetParameter{ this->filter, "res", 50.0f });
  this->frame();

  CHECK(this->screen() == screen);
  CHECK(screen->getShape().type == FILTER_TYPE::BAND_PASS);
  CHECK(screen->getShape().order == 4);
  CHECK(screen->getShape().cutoff == 400.0f);
  CHECK(screen->getShape().res == 50.0f);
}

TEST_CASE("Кривая экрана: LP ровная слева и падает справа, пик резонанса не срезан") {
  FilterShape shape;
  shape.order = 4;
  shape.cutoff = 1000.0f;

  const std::vector<Rml::Vector2f> flat = traceFilter(shape, 160);
  const float zero = (float)((0.0 - FILTER_SCREEN_BOTTOM_DB) / (FILTER_SCREEN_TOP_DB - FILTER_SCREEN_BOTTOM_DB));

  CHECK(flat.front().y == doctest::Approx(zero).epsilon(0.001));
  CHECK(flat.back().y == 0.0f);
  CHECK(std::ranges::is_sorted(flat, {}, &Rml::Vector2f::x));

  shape.res = 100.0f;
  const std::vector<Rml::Vector2f> resonant = traceFilter(shape, 160);
  const float peak = std::ranges::max(resonant, {}, &Rml::Vector2f::y).y;

  // Точка на самом срезе есть, поэтому высота пика не зависит от сетки. Частота экрана 48 кГц
  const double peakDb = getFilterResponseDb(shape, shape.cutoff, 48000.0);
  const float expected = (float)((peakDb - FILTER_SCREEN_BOTTOM_DB) / (FILTER_SCREEN_TOP_DB - FILTER_SCREEN_BOTTOM_DB));
  CHECK(peakDb > 15.0);
  CHECK(peak == doctest::Approx(expected).epsilon(0.01));
}
