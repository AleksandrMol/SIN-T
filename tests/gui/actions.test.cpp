#include <doctest/doctest.h>

#include <RmlUi/Core.h>

#include <algorithm>
#include <set>
#include <string>
#include <vector>

#include "./editorFixture.h"

namespace {
  constexpr int CTRL = Rml::Input::KM_CTRL;

  /**
   * Меню ПКМ и клавиши действий (D-117, этап 5 D-118). Буфер общий на процесс (D-124), поэтому каждый тест начинает с пустого
   */
  struct ActionsFixture : EditorFixture {
    ActionsFixture() {
      this->backend->setClipboard("");
    }

    void rightClick(Rml::Element* element) {
      this->click(element, RIGHT_BUTTON);
    }

    void rightClickAt(Rml::Vector2f point) {
      this->moveMouse(point);
      this->press(RIGHT_BUTTON);
      this->release(RIGHT_BUTTON);
    }

    /**
     * Пункты открытого меню: подпись и активен ли
     */
    std::vector<std::pair<std::string, bool>> menu() const {
      Rml::ElementList items;
      std::vector<std::pair<std::string, bool>> result;

      if (this->get("#popup")->IsClassSet("hidden")) {
        return result;
      }

      this->document->QuerySelectorAll(items, ".menu-item");

      for (Rml::Element* item : items) {
        result.emplace_back(item->GetAttribute<Rml::String>("data-label", ""), !item->IsClassSet("disabled"));
      }

      return result;
    }

    std::vector<std::string> menuLabels() const {
      std::vector<std::string> labels;

      for (const auto& [label, isEnabled] : this->menu()) {
        labels.push_back(label);
      }

      return labels;
    }

    bool isMenuItemEnabled(const std::string& label) const {
      const auto items = this->menu();
      const auto found = std::ranges::find_if(items, [&label](const auto& item) {
        return item.first == label;
      });

      REQUIRE_MESSAGE(found != items.end(), "Нет пункта меню " << label);

      return found->second;
    }

    Rml::Vector2f canvasPoint(float x, float y) const {
      return this->offset(this->get("#canvas")) + Rml::Vector2f(x, y);
    }

    size_t undoCount() const {
      return this->instance->history.getUndoCount();
    }

    std::vector<ModuleId> modulesOfType(const std::string& type, std::optional<ModuleId> owner) const {
      std::vector<ModuleId> found;

      for (const auto& [id, module] : this->model().getModules()) {
        if (module.descriptor->type == type && module.owner == owner) {
          found.push_back(id);
        }
      }

      return found;
    }

    ModuleId findInGraph(const std::string& type) const {
      const auto found = this->modulesOfType(type, this->view->getGraph());

      REQUIRE_MESSAGE(!found.empty(), "Нет модуля " << type);

      return found.front();
    }
  };
}

TEST_CASE_FIXTURE(ActionsFixture, "ПКМ по пустому холсту: Add, а Paste только если есть что вставить (D-117)") {
  this->rightClickAt(this->canvasPoint(700.0f, 300.0f));

  CHECK(this->menuLabels() == std::vector<std::string>{ "Add" });

  this->key(Rml::Input::KI_ESCAPE);
  this->openGenerator();
  this->view->setFocused({ this->findInGraph("filter") });
  this->key(Rml::Input::KI_C, CTRL);
  this->rightClickAt(this->canvasPoint(700.0f, 300.0f));

  CHECK(this->menuLabels() == std::vector<std::string>{ "Add", "Paste" });
  CHECK(this->isMenuItemEnabled("Paste"));
}

TEST_CASE_FIXTURE(ActionsFixture, "ПКМ по модулю вне фокуса: Copy и Delete только для него, фокус не меняется (D-117)") {
  this->openGenerator();

  const ModuleId filter = this->findInGraph("filter");
  const ModuleId oscillator = this->findInGraph("oscillator");

  this->view->setFocused({ oscillator });
  this->rightClick(this->blockTitle(filter));

  CHECK(this->menuLabels() == std::vector<std::string>{ "Copy", "Delete" });
  CHECK(this->view->getFocused() == std::set<ModuleId>{ oscillator });

  const size_t steps = this->undoCount();

  this->clickMenu("Delete");

  CHECK(this->model().findModule(filter) == nullptr);
  CHECK(this->model().findModule(oscillator) != nullptr);
  CHECK(this->undoCount() == steps + 1);
}

TEST_CASE_FIXTURE(ActionsFixture, "ПКМ по модулю в фокусе: Group неактивен, действия для всей группы одним шагом (D-117, D-122)") {
  this->openGenerator();

  const ModuleId filter = this->findInGraph("filter");
  const ModuleId oscillator = this->findInGraph("oscillator");

  this->view->setFocused({ filter, oscillator });
  this->rightClick(this->blockTitle(filter));

  CHECK(this->menuLabels() == std::vector<std::string>{ "Group", "Copy", "Delete" });
  CHECK_FALSE(this->isMenuItemEnabled("Group"));

  const size_t steps = this->undoCount();

  this->clickMenu("Delete");

  CHECK(this->model().findModule(filter) == nullptr);
  CHECK(this->model().findModule(oscillator) == nullptr);
  CHECK(this->undoCount() == steps + 1);

  this->key(Rml::Input::KI_Z, CTRL);

  CHECK(this->model().findModule(filter) != nullptr);
  CHECK(this->model().findModule(oscillator) != nullptr);
}

TEST_CASE_FIXTURE(ActionsFixture, "Выход графа не копируется и не удаляется") {
  this->openGenerator();

  const ModuleId voiceOutput = this->voiceOutput();

  this->rightClick(this->blockTitle(voiceOutput));

  CHECK_FALSE(this->isMenuItemEnabled("Copy"));
  CHECK_FALSE(this->isMenuItemEnabled("Delete"));

  // Выход в группе: удаляются остальные
  const ModuleId filter = this->findInGraph("filter");

  this->key(Rml::Input::KI_ESCAPE);
  this->view->setFocused({ filter, voiceOutput });
  this->key(Rml::Input::KI_DELETE);

  CHECK(this->model().findModule(filter) == nullptr);
  CHECK(this->model().findModule(voiceOutput) != nullptr);
}

TEST_CASE_FIXTURE(ActionsFixture, "Ctrl+C и Ctrl+V: копия встаёт углом под курсор и получает фокус, повтор сдвигается (D-125)") {
  this->openGenerator();

  const ModuleId filter = this->findInGraph("filter");
  const ModuleId oscillator = this->findInGraph("oscillator");
  const float cutoff = 2345.0f;

  this->apply(SetParameter{ filter, "cutoff", cutoff });
  this->view->setFocused({ filter, oscillator });
  this->key(Rml::Input::KI_C, CTRL);

  const Rml::Vector2f point = this->canvasPoint(80.0f, 420.0f);
  const size_t steps = this->undoCount();

  this->moveMouse(point);
  this->key(Rml::Input::KI_V, CTRL);

  const auto filters = this->modulesOfType("filter", this->view->getGraph());
  const auto oscillators = this->modulesOfType("oscillator", this->view->getGraph());

  REQUIRE(filters.size() == 2);
  REQUIRE(oscillators.size() == 2);
  CHECK(this->undoCount() == steps + 1);

  const ModuleId newFilter = filters.back();
  const ModuleId newOscillator = oscillators.back();

  CHECK(this->value(newFilter, "cutoff") == cutoff);
  CHECK(this->view->getFocused() == std::set<ModuleId>{ newFilter, newOscillator });

  // Провод между скопированными модулями тоже скопирован
  CHECK(std::ranges::any_of(this->model().getConnections(), [&](const Connection& connection) {
    return connection.fromModule == newOscillator && connection.toModule == newFilter;
  }));

  // Левый верхний угол группы — в точке курсора
  const Rml::Vector2f first = this->offset(this->block(newFilter));
  const Rml::Vector2f second = this->offset(this->block(newOscillator));

  CHECK(std::min(first.x, second.x) == doctest::Approx(point.x).epsilon(0.01));
  CHECK(std::min(first.y, second.y) == doctest::Approx(point.y).epsilon(0.01));

  // Повторная вставка в то же место не ложится поверх
  this->key(Rml::Input::KI_V, CTRL);

  const auto third = this->modulesOfType("filter", this->view->getGraph());

  REQUIRE(third.size() == 3);
  CHECK(this->model().findModule(third.back())->position->x > this->model().findModule(newFilter)->position->x);
  CHECK(this->model().findModule(third.back())->position->y > this->model().findModule(newFilter)->position->y);
}

TEST_CASE_FIXTURE(ActionsFixture, "Ctrl+V с курсором вне холста вставляет в центр видимой части (D-125)") {
  this->openGenerator();
  this->view->setFocused({ this->findInGraph("filter") });
  this->key(Rml::Input::KI_C, CTRL);

  // Курсор над матрицей, под холстом
  this->moveMouse(this->center(this->get("#matrix")));
  this->key(Rml::Input::KI_V, CTRL);

  const auto filters = this->modulesOfType("filter", this->view->getGraph());

  REQUIRE(filters.size() == 2);

  Rml::Element* canvas = this->get("#canvas");
  const Rml::Vector2f corner = this->offset(this->block(filters.back()));

  CHECK(corner.x == doctest::Approx(this->center(canvas).x).epsilon(0.01));
  CHECK(corner.y == doctest::Approx(this->center(canvas).y).epsilon(0.01));
}

TEST_CASE_FIXTURE(ActionsFixture, "Пункт Paste вставляет в точку клика, в том числе в другой граф (D-125, D-127)") {
  this->openGenerator();
  this->view->setFocused({ this->findInGraph("filter") });
  this->key(Rml::Input::KI_C, CTRL);
  this->view->openGraph(std::nullopt);
  this->frame();

  const Rml::Vector2f point = this->canvasPoint(500.0f, 380.0f);

  this->rightClickAt(point);
  this->clickMenu("Paste");

  const auto filters = this->modulesOfType("filter", std::nullopt);

  REQUIRE(filters.size() == 1);
  CHECK(this->offset(this->block(filters.front())).x == doctest::Approx(point.x).epsilon(0.01));
  CHECK(this->offset(this->block(filters.front())).y == doctest::Approx(point.y).epsilon(0.01));
}

TEST_CASE_FIXTURE(ActionsFixture, "Генератор не вставляется внутрь генератора: Paste неактивен, Ctrl+V ничего не делает (D-127)") {
  const ModuleId generator = this->findModule("generator");

  this->view->setFocused({ generator });
  this->key(Rml::Input::KI_C, CTRL);
  this->openGenerator();

  const SynthModel before = this->model();

  this->rightClickAt(this->canvasPoint(700.0f, 300.0f));
  CHECK_FALSE(this->isMenuItemEnabled("Paste"));

  this->key(Rml::Input::KI_ESCAPE);
  this->moveMouse(this->canvasPoint(700.0f, 300.0f));
  this->key(Rml::Input::KI_V, CTRL);
  CHECK(this->model() == before);

  // В главном графе генератор вставляется вместе с подграфом
  this->view->openGraph(std::nullopt);
  this->frame();
  this->key(Rml::Input::KI_V, CTRL);
  CHECK(this->modulesOfType("generator", std::nullopt).size() == 2);
}

TEST_CASE_FIXTURE(ActionsFixture, "Delete удаляет выделенный провод, а без него модули в фокусе; Ctrl+D тоже удаляет (D-117)") {
  this->openGenerator();

  const ModuleId filter = this->findInGraph("filter");
  const ModuleId oscillator = this->findInGraph("oscillator");
  const size_t wires = this->model().getConnections().size();

  this->view->setFocused({ oscillator });
  this->key(Rml::Input::KI_DELETE);

  CHECK(this->model().findModule(oscillator) == nullptr);
  CHECK(this->model().getConnections().size() < wires);

  this->view->setFocused({ filter });
  this->key(Rml::Input::KI_D, CTRL);

  CHECK(this->model().findModule(filter) == nullptr);

  // Пустой фокус: удалять нечего
  const SynthModel before = this->model();

  this->key(Rml::Input::KI_DELETE);
  CHECK(this->model() == before);
}

TEST_CASE_FIXTURE(ActionsFixture, "Ctrl+A открывает меню добавления под курсором, Ctrl+G пока ничего не делает (D-117)") {
  const Rml::Vector2f point = this->canvasPoint(600.0f, 260.0f);

  this->moveMouse(point);
  this->key(Rml::Input::KI_A, CTRL);

  CHECK(std::ranges::contains(this->menuLabels(), "Filter"));

  this->clickMenu("Filter");

  const auto filters = this->modulesOfType("filter", std::nullopt);

  REQUIRE(filters.size() == 1);
  CHECK(this->offset(this->block(filters.front())).x == doctest::Approx(point.x).epsilon(0.01));

  const SynthModel before = this->model();

  this->view->setFocused({ filters.front() });
  this->key(Rml::Input::KI_G, CTRL);
  CHECK(this->model() == before);
}

TEST_CASE_FIXTURE(ActionsFixture, "ПКМ по параметру: ввод значения и сброс к значению загрузки, фокус не меняется (D-061, D-117)") {
  this->openGenerator();

  const ModuleId filter = this->findInGraph("filter");
  const float loaded = this->value(filter, "cutoff");

  this->apply(SetParameter{ filter, "cutoff", loaded * 2.0f });
  this->rightClick(this->knob(filter, "cutoff"));

  CHECK(this->menuLabels() == std::vector<std::string>{ "Enter value...", "Reset" });
  CHECK(this->view->getFocused().empty());

  this->clickMenu("Reset");
  CHECK(this->value(filter, "cutoff") == loaded);
}

TEST_CASE_FIXTURE(ActionsFixture, "Клавиши действий не срабатывают в поле ввода") {
  this->openGenerator();

  const ModuleId filter = this->findInGraph("filter");

  this->view->setFocused({ filter });
  this->promptValue(this->knob(filter, "cutoff"));
  this->key(Rml::Input::KI_DELETE);
  this->key(Rml::Input::KI_C, CTRL);

  CHECK(this->model().findModule(filter) != nullptr);
  CHECK(this->backend->getClipboard().empty());
}

TEST_CASE_FIXTURE(ActionsFixture, "Буфер общий для всех экземпляров плагина в процессе (D-124)") {
  const auto* factory = (const clap_plugin_factory_t*)clap_entry.get_factory(CLAP_PLUGIN_FACTORY_ID);
  const clap_plugin_t* other = factory->create_plugin(factory, &this->host, factory->get_plugin_descriptor(factory, 0)->id);

  REQUIRE(other->init(other));

  {
    PluginEditorBackend otherBackend(my_plugin_instance(other));

    this->openGenerator();
    this->view->setFocused({ this->findInGraph("filter") });
    this->key(Rml::Input::KI_C, CTRL);

    CHECK_FALSE(otherBackend.getClipboard().empty());
    CHECK(otherBackend.getClipboard() == this->backend->getClipboard());
  }

  other->destroy(other);
}
