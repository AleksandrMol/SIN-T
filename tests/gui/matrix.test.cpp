#include <doctest/doctest.h>

#include <RmlUi/Core.h>

#include <set>
#include <string>
#include <vector>

#include "../../gui/editorScene/editorScene.h"
#include "./editorFixture.h"

namespace {
  ModRoute makeRoute(ModuleId source, const std::string& output, ModuleId target, const std::string& parameter) {
    return { { source, output }, { target, parameter }, 0.5f };
  }

  /**
   * Порядок групп и строк в виде «источник>цель»
   */
  std::vector<std::vector<std::string>> describe(const std::vector<std::vector<ModRoute>>& groups) {
    std::vector<std::vector<std::string>> result;

    for (const auto& group : groups) {
      result.emplace_back();

      for (const ModRoute& route : group) {
        result.back().push_back(std::to_string(route.source.module) + route.source.output + ">" + std::to_string(route.target.module) + route.target.parameter);
      }
    }

    return result;
  }

  using Groups = std::vector<std::vector<std::string>>;

  /**
   * Матрица в редакторе: LFO главного графа модулирует фильтр голоса дважды, ENV и макрос — по разу
   */
  struct MatrixFixture : EditorFixture {
    ModuleId filter = 0;
    ModuleId amp = 0;
    ModuleId env = 0;
    ModuleId lfo = 0;

    MatrixFixture() {
      this->filter = this->findModule("filter");
      this->amp = this->findModule("amp");
      this->env = this->findModule("env");

      const CommandResult added = my_plug_apply_command(this->instance, AddModule{ "lfo" });

      REQUIRE(added.has_value());
      this->lfo = **added;

      this->apply(AddRoute{ makeRoute(this->lfo, "out", this->filter, "cutoff") });
      this->apply(AddRoute{ makeRoute(MACROS_MODULE_ID, "macro1", this->filter, "cutoff") });
      this->apply(AddRoute{ makeRoute(this->lfo, "out", this->filter, "res") });
    }

    std::string title() const {
      return this->text(this->get("#matrix-title"));
    }

    /**
     * Подписи источников групп и число строк в каждой
     */
    std::vector<std::pair<std::string, int>> shownGroups() const {
      Rml::ElementList groups;
      std::vector<std::pair<std::string, int>> result;

      this->document->QuerySelectorAll(groups, ".route-group");

      for (Rml::Element* group : groups) {
        Rml::ElementList rows;

        group->QuerySelectorAll(rows, ".route");
        result.emplace_back(this->text(group->QuerySelector(".route-source .route-name")), (int)rows.size());
      }

      return result;
    }
  };
}

TEST_CASE("Строки матрицы собираются в группы по выходу источника в порядке первого маршрута (D-128)") {
  const std::vector<ModRoute> routes = {
    makeRoute(5, "out", 1, "a"),
    makeRoute(0, "macro1", 1, "b"),
    makeRoute(5, "out", 2, "a"),
    makeRoute(0, "macro2", 2, "b"),
    makeRoute(0, "macro1", 3, "c"),
  };

  CHECK(describe(arrangeMatrix(routes, {})) == Groups{
    { "5out>1a", "5out>2a" },
    { "0macro1>1b", "0macro1>3c" },
    { "0macro2>2b" },
  });

  CHECK(arrangeMatrix({}, {}).empty());
}

TEST_CASE("Фокус оставляет маршруты, у которых в фокусе источник или цель (D-129)") {
  const std::vector<ModRoute> routes = {
    makeRoute(5, "out", 1, "a"),
    makeRoute(6, "out", 2, "a"),
    makeRoute(6, "out", 5, "rate"),
    makeRoute(0, "macro1", 7, "a"),
  };

  // Модулятор: маршруты от него и к его параметрам
  CHECK(describe(arrangeMatrix(routes, { 5 })) == Groups{ { "5out>1a" }, { "6out>5rate" } });

  // Обычный модуль: что им управляет
  CHECK(describe(arrangeMatrix(routes, { 2 })) == Groups{ { "6out>2a" } });

  CHECK(describe(arrangeMatrix(routes, { 1, 7 })) == Groups{ { "5out>1a" }, { "0macro1>7a" } });
  CHECK(arrangeMatrix(routes, { 42 }).empty());
}

TEST_CASE_FIXTURE(MatrixFixture, "Матрица показывает группы: имя источника один раз на группу (D-128)") {
  const auto groups = this->shownGroups();

  // ENV голоса модулирует Amp в пресете по умолчанию
  REQUIRE(groups.size() == 3);
  CHECK(groups[0].second == 1);
  CHECK(groups[1] == std::pair<std::string, int>{ this->view->getScene().makeSourceLabel({ this->lfo, "out" }), 2 });
  CHECK(groups[2] == std::pair<std::string, int>{ "Macro 1", 1 });
  CHECK(this->count(".route-source") == 3);

  // Линия отделяет каждую группу, кроме первой
  CHECK(this->count(".route-group.separated") == 2);
  CHECK(this->title() == "Modulation matrix");
}

TEST_CASE_FIXTURE(MatrixFixture, "Матрица идёт за фокусом и отмечает скрытые маршруты в заголовке (D-129)") {
  this->view->setFocused({ this->lfo });
  this->frame();

  CHECK(this->shownGroups() == std::vector<std::pair<std::string, int>>{
    { this->view->getScene().makeSourceLabel({ this->lfo, "out" }), 2 },
  });
  CHECK(this->title() == "Modulation matrix · 2 of 4");

  // Значения новых строк заполнены сразу, без правки модели
  CHECK(this->text(this->get(".route-value")) == "+0.50");

  this->key(Rml::Input::KI_ESCAPE);

  CHECK(this->shownGroups().size() == 3);
  CHECK(this->title() == "Modulation matrix");
}

TEST_CASE_FIXTURE(MatrixFixture, "Фокус на обычном модуле показывает, что им управляет (D-129)") {
  this->openGenerator();
  this->view->setFocused({ this->filter });
  this->frame();

  const auto groups = this->shownGroups();

  REQUIRE(groups.size() == 2);
  CHECK(groups[0].second == 2);
  CHECK(groups[1].first == "Macro 1");
  CHECK(this->title() == "Modulation matrix · 3 of 4");

  // Модуль без маршрутов: список пуст, но видно, что маршруты есть
  this->view->setFocused({ this->findModule("oscillator") });
  this->frame();

  CHECK(this->shownGroups().empty());
  CHECK(this->count(".matrix-empty") == 1);
  CHECK(this->title() == "Modulation matrix · 0 of 4");
}

TEST_CASE_FIXTURE(MatrixFixture, "Ползунок отфильтрованной матрицы меняет свой маршрут, новый маршрут источника в фокусе появляется сразу") {
  this->view->setFocused({ this->lfo });
  this->frame();

  Rml::ElementList sliders;

  this->document->QuerySelectorAll(sliders, ".route-depth");
  REQUIRE(sliders.size() == 2);

  const Rml::Vector2f left = this->offset(sliders[1]) + Rml::Vector2f(0.0f, 5.0f);
  const float width = this->size(sliders[1]).x;

  this->moveMouse(left + Rml::Vector2f(width * 0.5f, 0.0f));
  this->press();
  this->moveMouse(left + Rml::Vector2f(width * 0.9f, 0.0f));
  this->release();

  const ModRoute* resonance = findRoute(this->model(), this->lfo, this->filter, "res");
  const ModRoute* cutoff = findRoute(this->model(), this->lfo, this->filter, "cutoff");

  REQUIRE(resonance);
  REQUIRE(cutoff);
  CHECK(resonance->depth == doctest::Approx(0.8f).epsilon(0.05));
  CHECK(cutoff->depth == 0.5f);

  this->apply(AddRoute{ makeRoute(this->lfo, "out", this->amp, "gain") });

  CHECK(this->shownGroups().front().second == 3);
  CHECK(this->title() == "Modulation matrix · 3 of 5");
}
