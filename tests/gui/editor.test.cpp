#include <doctest/doctest.h>

#include <RmlUi/Core.h>

#include <algorithm>
#include <cmath>
#include <clocale>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <memory>
#include <optional>
#include <set>
#include <string>
#include <vector>

#include "../../clap/clap.h"
#include "../../engine/preset/preset.h"
#include "../../gui/editorDocument/editorDocument.h"
#include "../../gui/editorView/editorView.h"
#include "../../gui/graphLayout/graphLayout.h"
#include "../../gui/knob/knob.h"
#include "../../gui/rmlRuntime/rmlRuntime.h"
#include "../../gui/wireLayer/wireLayer.h"
#include "../../plugin/plugin.h"
#include "../../plugin/pluginEditorBackend.h"
#include "./editorFixture.h"

TEST_CASE_FIXTURE(EditorFixture, "Редактор показывает главный граф, а внутри генератора его подграф (D-063)") {
  const ModuleId generator = this->findModule("generator");
  const ModuleId filter = this->findModule("filter");

  CHECK(this->view->getGraph() == std::nullopt);
  CHECK(this->find(".block[data-module=\"" + std::to_string(generator) + "\"]") != nullptr);
  CHECK(this->find(".block[data-module=\"" + std::to_string(filter) + "\"]") == nullptr);

  this->doubleClick(this->blockTitle(generator));

  CHECK(this->view->getGraph() == generator);
  CHECK(this->find(".block[data-module=\"" + std::to_string(filter) + "\"]") != nullptr);
  CHECK(this->find(".block[data-module=\"" + std::to_string(generator) + "\"]") == nullptr);
  CHECK(this->text(this->get(".crumb.current")) == "Generator 1");

  this->click(this->get(".crumb[data-action]"));

  CHECK(this->view->getGraph() == std::nullopt);
  CHECK(this->text(this->get(".crumb.current")) == "Main");
}

TEST_CASE_FIXTURE(EditorFixture, "Кнопка Open тоже открывает подграф (D-063)") {
  this->click(this->get("[data-action=\"open\"]"));
  this->frame();

  CHECK(this->view->getGraph() == this->findModule("generator"));
}

TEST_CASE_FIXTURE(EditorFixture, "Ручки строятся по описанию модуля и показывают значения с подписями (ТЗ §12, D-066)") {
  this->openGenerator();

  const ModuleId oscillator = this->findModule("oscillator");

  const size_t parameterCount = this->model().findModule(oscillator)->descriptor->parameters.size();

  CHECK(parameterCount > 1);
  CHECK(this->count("[data-parameter][data-module=\"" + std::to_string(oscillator) + "\"]") == (int)parameterCount);
  CHECK(this->shownValue(oscillator, "wave") == "Saw");
  CHECK(this->text(this->cell(this->findModule("filter"), "cutoff")->QuerySelector(".knob-value")) == "1000 Hz");
  CHECK(this->text(this->cell(this->findModule("amp"), "velocity")->QuerySelector(".knob-name")) == "Vel sens");
  CHECK(this->count("#macro-cells .knob-cell") == 8);
}

TEST_CASE_FIXTURE(EditorFixture, "Выход и макросы нельзя удалить из редактора: у них нет кнопок (D-034, D-055)") {
  const ModuleId output = this->model().getOutputId();

  CHECK(this->block(output)->QuerySelector("[data-action=\"remove\"]") == nullptr);
  CHECK(this->block(output)->QuerySelector("[data-action=\"toggle\"]") == nullptr);
}

TEST_CASE_FIXTURE(EditorFixture, "Меняется та ручка, которую взяли, а не первая в блоке") {
  this->openGenerator();
  this->panCanvas({ 1000, 520 }, { 1000, 280 });

  const ModuleId env = this->findModule("env");
  const auto& parameters = this->model().findModule(env)->descriptor->parameters;

  REQUIRE(parameters.size() > 1);

  const std::string first = parameters[0].key;
  const std::string second = parameters[1].key;
  const float firstBefore = this->value(env, first);
  const float secondBefore = this->value(env, second);
  const Rml::Vector2f start = this->center(this->knob(env, second));

  this->moveMouse(start);
  this->press();
  this->moveMouse(start + Rml::Vector2f(0.0f, -30.0f));
  this->release();

  CHECK(this->value(env, first) == firstBefore);
  CHECK(this->value(env, second) != secondBefore);
}

TEST_CASE_FIXTURE(EditorFixture, "Смена схемы во время движения ручки закрывает жест, отпускание второго конца не шлёт (D-067)") {
  this->openGenerator();

  const ModuleId filter = this->findModule("filter");
  const clap_id slot = *this->instance->slots.findSlot(filter, "cutoff");
  const Rml::Vector2f start = this->center(this->knob(filter, "cutoff"));

  const auto countEnds = [this, slot] {
    return std::ranges::count_if(this->drainHostEvents(), [slot](const SentEvent& event) {
      return event.type == CLAP_EVENT_PARAM_GESTURE_END && event.slot == slot;
    });
  };

  this->moveMouse(start);
  this->press();
  this->moveMouse(start + Rml::Vector2f(0.0f, -30.0f));
  this->drainHostEvents();

  this->apply(AddModule{ "lfo", this->view->getGraph() });

  CHECK(countEnds() == 1);

  this->release();

  CHECK(countEnds() == 0);
}

TEST_CASE_FIXTURE(EditorFixture, "Движение ручки вверх увеличивает значение, хост получает начало, значения и конец (D-067)") {
  this->openGenerator();

  const ModuleId filter = this->findModule("filter");
  const clap_id slot = *this->instance->slots.findSlot(filter, "cutoff");
  const float before = this->value(filter, "cutoff");
  const Rml::Vector2f start = this->center(this->knob(filter, "cutoff"));

  this->drainHostEvents();
  this->moveMouse(start);
  this->press();
  this->moveMouse(start + Rml::Vector2f(0.0f, -30.0f));

  CHECK(this->value(filter, "cutoff") > before);

  const std::vector<SentEvent> started = this->drainHostEvents();

  REQUIRE(started.size() == 2);
  CHECK(started[0].type == CLAP_EVENT_PARAM_GESTURE_BEGIN);
  CHECK(started[1].type == CLAP_EVENT_PARAM_VALUE);
  CHECK(started[1].slot == slot);

  SUBCASE("Закрытие редактора вместо отпускания ручки") {
    this->view.reset();

    const auto events = this->drainHostEvents();

    REQUIRE(events.size() == 1);
    CHECK(events[0].type == CLAP_EVENT_PARAM_GESTURE_END);
    CHECK(events[0].slot == slot);
    CHECK(this->instance->stepDepth == 0);
    return;
  }

  SUBCASE("Отпускание ручки") {
    this->moveMouse(start + Rml::Vector2f(0.0f, -60.0f));
    this->release();
  }

  const std::vector<SentEvent> finished = this->drainHostEvents();

  REQUIRE(finished.size() == 2);
  CHECK(finished[0].type == CLAP_EVENT_PARAM_VALUE);
  CHECK(finished[1].type == CLAP_EVENT_PARAM_GESTURE_END);

  // Текст под ручкой идёт за значением
  CHECK(this->text(this->cell(filter, "cutoff")->QuerySelector(".knob-value")) == formatParameter(*this->instance->slots.find(slot)->descriptor, this->value(filter, "cutoff")));
}

TEST_CASE_FIXTURE(EditorFixture, "Значение идёт на всю шкалу и упирается в границу") {
  this->openGenerator();

  const ModuleId filter = this->findModule("filter");
  const Rml::Vector2f start = this->center(this->knob(filter, "cutoff"));

  this->moveMouse(start);
  this->press();

  for (int step = 1; step <= 6; step++) {
    this->moveMouse(start + Rml::Vector2f(0.0f, -100.0f * (float)step));
  }

  CHECK(this->value(filter, "cutoff") == 22050.0f);

  for (int step = 1; step <= 8; step++) {
    this->moveMouse(start + Rml::Vector2f(0.0f, -500.0f + 100.0f * (float)step));
  }

  this->release();

  CHECK(this->value(filter, "cutoff") < 1000.0f);
}

TEST_CASE_FIXTURE(EditorFixture, "Ctrl даёт тонкую настройку, Shift нет: он занят выделением (D-121)") {
  this->openGenerator();

  const ModuleId filter = this->findModule("filter");
  const Rml::Vector2f start = this->center(this->knob(filter, "cutoff"));
  const ParameterDescriptor& parameter = *this->instance->slots.find(*this->instance->slots.findSlot(filter, "cutoff"))->descriptor;
  const float before = toNormalized(parameter, this->value(filter, "cutoff"));

  this->moveMouse(start);
  this->press();
  this->moveMouse(start + Rml::Vector2f(0.0f, -44.0f), Rml::Input::KM_CTRL);
  this->release();

  const float fine = toNormalized(parameter, this->value(filter, "cutoff")) - before;

  CHECK(fine == doctest::Approx(0.02f).epsilon(0.05));

  // Shift, нажатый уже во время движения, скорость не меняет
  this->moveMouse(start);
  this->press();
  this->moveMouse(start + Rml::Vector2f(0.0f, -44.0f), Rml::Input::KM_SHIFT);
  this->release();

  CHECK(toNormalized(parameter, this->value(filter, "cutoff")) - before - fine == doctest::Approx(0.2f).epsilon(0.05));
}

TEST_CASE_FIXTURE(EditorFixture, "Ступенчатая ручка не теряет мелкие движения и выдаёт только целые значения") {
  this->openGenerator();

  const ModuleId oscillator = this->findModule("oscillator");
  const Rml::Vector2f start = this->center(this->knob(oscillator, "wave"));

  this->moveMouse(start);
  this->press();

  // До верхней ступени нужно пройти 0.25 шкалы, это 55 точек
  for (int step = 1; step <= 60; step++) {
    this->moveMouse(start + Rml::Vector2f(0.0f, -(float)step));

    const float value = this->value(oscillator, "wave");

    CHECK(value == std::round(value));
  }

  this->release();

  CHECK(this->value(oscillator, "wave") == 4.0f);
  CHECK(this->shownValue(oscillator, "wave") == "Triangle");
}

TEST_CASE_FIXTURE(EditorFixture, "Двойной клик возвращает значение, с которым параметр загружен (D-061)") {
  this->openGenerator();

  const ModuleId amp = this->findModule("amp");
  const ModuleId filter = this->findModule("filter");

  this->apply(SetParameter{ filter, "cutoff", 300.0f });
  this->apply(SetParameter{ amp, "gain", 0.5f });

  this->doubleClick(this->knob(filter, "cutoff"));
  this->doubleClick(this->knob(amp, "gain"));

  CHECK(this->value(filter, "cutoff") == 1000.0f);

  // В описании 1, а в пресете 0: сброс на 1 сломал бы огибающую (D-043)
  CHECK(this->value(amp, "gain") == 0.0f);
}

TEST_CASE_FIXTURE(EditorFixture, "Колесо двигает холст по двум осям и над ручкой не меняет её (D-117)") {
  this->openGenerator();

  const ModuleId filter = this->findModule("filter");
  const float cutoff = this->value(filter, "cutoff");
  Rml::Element* block = this->block(filter);
  const Rml::Vector2f before = this->offset(block);

  // Как прокрутка страницы: колесо вниз показывает то, что ниже, поэтому схема уходит вверх
  this->moveMouse(this->center(this->knob(filter, "cutoff")));
  this->context->ProcessMouseWheel(Rml::Vector2f(0.0f, 1.0f), 0);
  this->frame();
  CHECK(this->value(filter, "cutoff") == cutoff);
  CHECK(this->offset(block).x == doctest::Approx(before.x));
  CHECK(this->offset(block).y == doctest::Approx(before.y - 40.0f));

  this->context->ProcessMouseWheel(Rml::Vector2f(1.0f, 0.0f), 0);
  this->frame();
  CHECK(this->offset(block).x == doctest::Approx(before.x - 40.0f));

  // Shift поворачивает обычное колесо набок
  this->context->ProcessMouseWheel(Rml::Vector2f(0.0f, -1.0f), Rml::Input::KM_SHIFT);
  this->frame();
  CHECK(this->offset(block).x == doctest::Approx(before.x));
  CHECK(this->offset(block).y == doctest::Approx(before.y - 40.0f));
  CHECK(this->value(filter, "cutoff") == cutoff);
}

TEST_CASE_FIXTURE(EditorFixture, "Средняя кнопка двигает холст даже с ручки, не трогая модель (D-117)") {
  this->openGenerator();

  const ModuleId filter = this->findModule("filter");
  const float cutoff = this->value(filter, "cutoff");
  const int marks = this->dirtyMarks;
  Rml::Element* block = this->block(filter);
  const Rml::Vector2f before = this->offset(block);
  const Rml::Vector2f start = this->center(this->knob(filter, "cutoff"));

  this->moveMouse(start);
  this->press(MIDDLE_BUTTON);
  this->moveMouse(start + Rml::Vector2f(30.0f, -50.0f));
  this->moveMouse(start + Rml::Vector2f(60.0f, -100.0f));
  this->release(MIDDLE_BUTTON);

  CHECK(this->value(filter, "cutoff") == cutoff);
  CHECK(this->dirtyMarks == marks);
  CHECK_FALSE(this->model().findModule(filter)->position.has_value());
  CHECK(this->offset(block).x == doctest::Approx(before.x + 60.0f));
  CHECK(this->offset(block).y == doctest::Approx(before.y - 100.0f));

  // После отпускания движение мыши холст не двигает
  this->moveMouse(start);
  CHECK(this->offset(block).x == doctest::Approx(before.x + 60.0f));
}

TEST_CASE_FIXTURE(EditorFixture, "Закрытие редактора во время переноса блока не записывает позицию") {
  const ModuleId output = this->model().getOutputId();
  this->apply(SetModulePosition{ output, { 400.0f, 200.0f } });

  Rml::Element* block = this->block(output);
  const Rml::Vector2f before = this->offset(block);
  const Rml::Vector2f title = this->center(block->QuerySelector(".block-title"));

  this->moveMouse(title);
  this->press();
  this->moveMouse(title + Rml::Vector2f(-40.0f, 20.0f));
  REQUIRE(this->offset(block) != before);

  this->view.reset();

  const auto position = this->model().findModule(output)->position;

  REQUIRE(position.has_value());
  CHECK(position->x == 400.0f);
  CHECK(position->y == 200.0f);
  CHECK(this->instance->stepDepth == 0);
}

TEST_CASE_FIXTURE(EditorFixture, "Space+ЛКМ двигает холст с блока, без Space блок снова переносится (D-117)") {
  const ModuleId output = this->model().getOutputId();
  Rml::Element* block = this->block(output);
  const Rml::Vector2f before = this->offset(block);
  const Rml::Vector2f title = this->center(block->QuerySelector(".block-title"));

  this->context->ProcessKeyDown(Rml::Input::KI_SPACE, 0);
  this->dragTo(title, title + Rml::Vector2f(-40.0f, 20.0f));

  CHECK_FALSE(this->model().findModule(output)->position.has_value());
  CHECK(this->offset(block).x == doctest::Approx(before.x - 40.0f));
  CHECK(this->offset(block).y == doctest::Approx(before.y + 20.0f));

  this->context->ProcessKeyUp(Rml::Input::KI_SPACE, 0);

  const Rml::Vector2f moved = this->center(block->QuerySelector(".block-title"));

  this->dragTo(moved, moved + Rml::Vector2f(10.0f, 10.0f));
  CHECK(this->model().findModule(output)->position.has_value());
}

TEST_CASE_FIXTURE(EditorFixture, "Space+ЛКМ по кнопке блока не нажимает её") {
  this->openGenerator();

  const ModuleId filter = this->findModule("filter");
  Rml::Element* toggle = this->block(filter)->QuerySelector("[data-action=\"toggle\"]");

  REQUIRE(toggle != nullptr);

  this->context->ProcessKeyDown(Rml::Input::KI_SPACE, 0);
  this->click(toggle);
  CHECK(this->model().findModule(filter)->enabled);

  this->context->ProcessKeyUp(Rml::Input::KI_SPACE, 0);
  this->click(toggle);
  CHECK_FALSE(this->model().findModule(filter)->enabled);
}

TEST_CASE_FIXTURE(EditorFixture, "Потеря клавиатуры отпускает Space: отпускание клавиши уже не придёт") {
  const ModuleId output = this->model().getOutputId();
  const Rml::Vector2f title = this->center(this->blockTitle(output));

  this->context->ProcessKeyDown(Rml::Input::KI_SPACE, 0);
  this->view->releaseKeys();
  this->dragTo(title, title + Rml::Vector2f(10.0f, 10.0f));

  CHECK(this->model().findModule(output)->position.has_value());
}

TEST_CASE_FIXTURE(EditorFixture, "Ctrl+колесо масштабирует вокруг курсора в пределах 30–200 % (D-119)") {
  const ModuleId output = this->model().getOutputId();
  Rml::Element* block = this->block(output);
  const Rml::Vector2f point = this->center(block) + Rml::Vector2f(-30.0f, 7.0f);
  const Rml::Vector2f before = this->offset(block);
  const Rml::Vector2f blockSize = this->size(block);

  this->zoomAt(point, 1);

  // Точка под курсором осталась на месте, всё остальное растянулось от неё
  CHECK(this->view->getZoom() == doctest::Approx(1.1f));
  CHECK(this->offset(block).x == doctest::Approx(point.x + (before.x - point.x) * 1.1f).epsilon(0.002));
  CHECK(this->offset(block).y == doctest::Approx(point.y + (before.y - point.y) * 1.1f).epsilon(0.002));
  CHECK(this->size(block).x == doctest::Approx(blockSize.x * 1.1f).epsilon(0.01));

  this->zoomAt(point, -1);
  CHECK(this->view->getZoom() == doctest::Approx(1.0f));
  CHECK(this->offset(block).x == doctest::Approx(before.x).epsilon(0.002));
  CHECK(this->offset(block).y == doctest::Approx(before.y).epsilon(0.002));

  this->zoomAt(point, 30);
  CHECK(this->view->getZoom() == doctest::Approx(2.0f));
  this->zoomAt(point, -60);
  CHECK(this->view->getZoom() == doctest::Approx(0.3f));

  // Масштаб — вид, а не схема
  CHECK_FALSE(this->model().findModule(output)->position.has_value());
}

TEST_CASE_FIXTURE(EditorFixture, "Несколько щелчков колеса за кадр не сдвигают точку под курсором (D-120)") {
  const ModuleId output = this->model().getOutputId();
  Rml::Element* block = this->block(output);
  const Rml::Vector2f point = this->center(block) + Rml::Vector2f(-30.0f, 7.0f);
  const Rml::Vector2f before = this->offset(block);

  // Колесо присылает щелчки быстрее кадров: раскладка между ними не обновляется
  this->moveMouse(point);

  // Только в одну сторону: приближение и отдаление гасили бы ошибки друг друга
  for (int index = 0; index < 3; index++) {
    this->context->ProcessMouseWheel(Rml::Vector2f(0.0f, -1.0f), Rml::Input::KM_CTRL);
  }

  this->frame();

  const float zoom = this->view->getZoom();

  CHECK(zoom == doctest::Approx(1.331f));
  CHECK(this->offset(block).x == doctest::Approx(point.x + (before.x - point.x) * zoom).epsilon(0.002));
  CHECK(this->offset(block).y == doctest::Approx(point.y + (before.y - point.y) * zoom).epsilon(0.002));
}

TEST_CASE_FIXTURE(EditorFixture, "При любом масштабе мышь попадает в блок по всей его видимой площади (D-120)") {
  this->openGenerator();

  Rml::Element* canvas = this->get("#canvas");
  const Rml::Vector2f corner = this->offset(canvas);
  const Rml::Vector2f end = corner + this->size(canvas);

  // Под RmlUi с transform клик проваливался на холст там, где блок без растяжения лежал бы за краем холста
  for (const int steps : { 3, -6, 2 }) {
    this->zoomAt(this->center(canvas) + Rml::Vector2f(-150.0f, 40.0f), steps);

    int checked = 0;

    for (const auto& [id, module] : this->model().getModules()) {
      if (module.owner != this->view->getGraph()) {
        continue;
      }

      Rml::Element* block = this->block(id);
      const Rml::Vector2f from = this->offset(block);
      const Rml::Vector2f to = from + this->size(block);

      for (float y = std::max(from.y, corner.y) + 3.0f; y < std::min(to.y, end.y) - 3.0f; y += 9.0f) {
        for (float x = std::max(from.x, corner.x) + 3.0f; x < std::min(to.x, end.x) - 3.0f; x += 9.0f) {
          this->context->ProcessMouseMove((int)x, (int)y, 0);
          this->context->Update();

          Rml::Element* hover = this->context->GetHoverElement();

          CAPTURE(x);
          CAPTURE(y);
          CHECK((hover && block->Contains(hover)));
          checked++;
        }
      }
    }

    CAPTURE(steps);
    CHECK(checked > 100);
  }
}

TEST_CASE_FIXTURE(EditorFixture, "Текст блока при масштабе того размера, каким виден: буквы не растягиваются (D-120)") {
  const ModuleId output = this->model().getOutputId();
  Rml::Element* title = this->blockTitle(output);
  Rml::Element* panel = this->get(".panel-title");
  const float titleSize = title->GetComputedValues().font_size();
  const float panelSize = panel->GetComputedValues().font_size();

  this->zoomAt(this->center(this->get("#canvas")), 5);

  CHECK(title->GetComputedValues().font_size() == doctest::Approx(titleSize * this->view->getZoom()));
  CHECK(panel->GetComputedValues().font_size() == panelSize);
}

TEST_CASE_FIXTURE(EditorFixture, "Масштаб свой у главного графа и у генератора, как прокрутка (D-119)") {
  const auto unit = [&] {
    return this->document->GetComputedValues().font_size();
  };
  const Rml::Vector2f middle = this->center(this->get("#canvas"));

  this->zoomAt(middle, 3);

  const float zoom = this->view->getZoom();

  this->openGenerator();
  CHECK(this->view->getZoom() == 1.0f);
  CHECK(unit() == 1.0f);

  this->zoomAt(middle, -2);
  this->view->openGraph(std::nullopt);
  this->frame();
  CHECK(this->view->getZoom() == zoom);
  CHECK(unit() == doctest::Approx(zoom));
}

TEST_CASE_FIXTURE(EditorFixture, "Ctrl+= и Ctrl+- масштабируют вокруг центра холста, без Ctrl ничего (D-119)") {
  Rml::Element* canvas = this->get("#canvas");
  Rml::Element* world = this->get("#world");
  const Rml::Vector2f middle = this->center(canvas);
  const Rml::Vector2f origin = this->offset(world);

  this->key(Rml::Input::KI_OEM_PLUS);
  CHECK(this->view->getZoom() == 1.0f);

  this->key(Rml::Input::KI_OEM_PLUS, Rml::Input::KM_CTRL);
  CHECK(this->view->getZoom() == doctest::Approx(1.1f));

  // Угол схемы отъехал от центра холста в 1,1 раза
  CHECK(this->offset(world).x == doctest::Approx(middle.x + (origin.x - middle.x) * 1.1f).epsilon(0.002));

  this->key(Rml::Input::KI_SUBTRACT, Rml::Input::KM_CTRL);
  this->key(Rml::Input::KI_OEM_MINUS, Rml::Input::KM_CTRL);
  CHECK(this->view->getZoom() == doctest::Approx(1.0f / 1.1f));

  this->key(Rml::Input::KI_ADD, Rml::Input::KM_CTRL);
  CHECK(this->view->getZoom() == doctest::Approx(1.0f));
}

TEST_CASE_FIXTURE(EditorFixture, "При масштабе ручка крутится, блок переносится, модуль встаёт под курсор (D-119)") {
  this->openGenerator();

  const ModuleId filter = this->findModule("filter");
  const float cutoff = this->value(filter, "cutoff");
  Rml::Element* canvas = this->get("#canvas");

  // Вокруг заголовка: он остаётся на месте и не уходит под край холста
  this->zoomAt(this->center(this->blockTitle(filter)), 5);

  const float zoom = this->view->getZoom();

  REQUIRE(zoom > 1.5f);

  // Попадание по растянутой ручке: её центр на экране не там, где в раскладке
  const Rml::Vector2f knob = this->center(this->knob(filter, "cutoff"));

  this->dragTo(knob, knob + Rml::Vector2f(0.0f, -30.0f));
  CHECK(this->value(filter, "cutoff") > cutoff);

  // Блок идёт за мышью, а в модель ложится сдвиг в масштабе схемы
  Rml::Element* block = this->block(filter);
  const Rml::Vector2f title = this->center(block->QuerySelector(".block-title"));
  const Rml::Vector2f before = this->offset(block);

  this->dragTo(title, title + Rml::Vector2f(60.0f, 40.0f));

  const ModulePosition moved = *this->model().findModule(filter)->position;

  CHECK(this->offset(block).x == doctest::Approx(before.x + 60.0f).epsilon(0.002));
  CHECK(this->offset(block).y == doctest::Approx(before.y + 40.0f).epsilon(0.002));

  this->dragTo(this->center(block->QuerySelector(".block-title")), this->center(block->QuerySelector(".block-title")) + Rml::Vector2f(60.0f, 0.0f));
  CHECK(this->model().findModule(filter)->position->x == doctest::Approx(moved.x + 60.0f / zoom).epsilon(0.002));

  // Новый модуль встаёт углом в точку правого клика
  const Rml::Vector2f free = this->offset(canvas) + Rml::Vector2f(60.0f, this->size(canvas).y - 40.0f);
  const size_t count = this->model().getModules().size();

  this->moveMouse(free);
  this->press(RIGHT_BUTTON);
  this->release(RIGHT_BUTTON);
  this->clickMenu("Add");
  this->clickMenu("LFO");
  REQUIRE(this->model().getModules().size() == count + 1);

  const ModuleId added = this->findModule("lfo");

  CHECK(this->offset(this->block(added)).x == doctest::Approx(free.x).epsilon(0.01));
  CHECK(this->offset(this->block(added)).y == doctest::Approx(free.y).epsilon(0.01));
}

TEST_CASE_FIXTURE(EditorFixture, "Провода идут к растянутым портам и толще в той же мере (D-119)") {
  this->openGenerator();

  const ModuleId filter = this->findModule("filter");
  WireLayer* wires = dynamic_cast<WireLayer*>(this->get("#wires"));
  const auto findWire = [&] {
    for (size_t index = 0; index < wires->getWires().size(); index++) {
      if (wires->getWires()[index].to == this->port(filter, "in", "input")) {
        return index;
      }
    }

    FAIL("Нет провода в фильтр");
    return (size_t)0;
  };

  this->context->Render();
  this->zoomAt(wires->findMiddle(findWire()), 6);
  this->context->Render();

  const Rml::Vector2f middle = wires->findMiddle(findWire());

  // Клик по середине провода попадает в него: середина посчитана по растянутым концам
  this->moveMouse(middle);
  this->press();
  this->release();
  CHECK_FALSE(this->get("#wire-remove")->IsClassSet("hidden"));

  this->context->Render();
  CHECK(wires->getMesh() == wires->buildMesh());
}

TEST_CASE_FIXTURE(EditorFixture, "Клик по модулю ставит фокус, другой модуль его забирает, пустой холст и Esc снимают (D-117)") {
  this->openGenerator();

  const ModuleId oscillator = this->findModule("oscillator");
  const ModuleId filter = this->findModule("filter");
  const auto focused = [&] {
    return this->view->getFocused();
  };

  CHECK(focused().empty());

  this->click(this->blockTitle(oscillator));
  CHECK(focused() == std::set<ModuleId>{ oscillator });
  CHECK(this->block(oscillator)->IsClassSet("focused"));

  // Работа с ручкой тоже ставит фокус на её модуль
  const Rml::Vector2f knob = this->center(this->knob(filter, "cutoff"));
  const float cutoff = this->value(filter, "cutoff");

  this->dragTo(knob, knob + Rml::Vector2f(0.0f, -20.0f));
  CHECK(this->value(filter, "cutoff") > cutoff);
  CHECK(focused() == std::set<ModuleId>{ filter });
  CHECK_FALSE(this->block(oscillator)->IsClassSet("focused"));
  CHECK(this->block(filter)->IsClassSet("focused"));

  this->click(this->get("#canvas"));
  CHECK(focused().empty());
  CHECK_FALSE(this->block(filter)->IsClassSet("focused"));

  this->click(this->blockTitle(filter));
  this->key(Rml::Input::KI_ESCAPE);
  CHECK(focused().empty());

  // Клик по панели макросов фокус не трогает
  this->click(this->blockTitle(filter));
  this->click(this->get(".panel-title"));
  CHECK(focused() == std::set<ModuleId>{ filter });
}

TEST_CASE_FIXTURE(EditorFixture, "Esc сначала закрывает меню, потом снимает фокус") {
  const ModuleId output = this->model().getOutputId();

  this->click(this->blockTitle(output));
  this->click(this->get("[data-action=\"add-module\"]"));
  REQUIRE_FALSE(this->get("#popup")->IsClassSet("hidden"));
  this->click(this->blockTitle(output));
  this->click(this->get("[data-action=\"add-module\"]"));

  this->key(Rml::Input::KI_ESCAPE);
  CHECK(this->get("#popup")->IsClassSet("hidden"));
  CHECK(this->view->getFocused() == std::set<ModuleId>{ output });

  this->key(Rml::Input::KI_ESCAPE);
  CHECK(this->view->getFocused().empty());
}

TEST_CASE_FIXTURE(EditorFixture, "Shift+ЛКМ переключает фокус и не трогает ручки, кнопки и положение (D-117)") {
  this->openGenerator();

  const ModuleId oscillator = this->findModule("oscillator");
  const ModuleId filter = this->findModule("filter");
  const float cutoff = this->value(filter, "cutoff");
  Rml::Element* toggle = this->block(filter)->QuerySelector("[data-action=\"toggle\"]");
  const int shift = Rml::Input::KM_SHIFT;

  this->click(this->blockTitle(oscillator));

  // Shift+клик по кнопке включения добавляет модуль, но не выключает его
  this->click(toggle, 0, shift);
  CHECK(this->view->getFocused() == std::set<ModuleId>{ oscillator, filter });
  CHECK(this->model().findModule(filter)->enabled);

  // Shift+перетаскивание ручки и блока ничего не двигает, а переключает фокус
  const Rml::Vector2f knob = this->center(this->knob(filter, "cutoff"));

  this->context->ProcessMouseMove(1, 1, 0);
  this->dragTo(knob, knob + Rml::Vector2f(0.0f, -40.0f), shift);
  CHECK(this->value(filter, "cutoff") == cutoff);
  CHECK(this->view->getFocused() == std::set<ModuleId>{ oscillator });

  const Rml::Vector2f title = this->center(this->blockTitle(oscillator));

  this->context->ProcessMouseMove(1, 1, 0);
  this->dragTo(title, title + Rml::Vector2f(30.0f, 30.0f), shift);
  CHECK_FALSE(this->model().findModule(oscillator)->position.has_value());
  CHECK(this->view->getFocused().empty());
}

TEST_CASE_FIXTURE(EditorFixture, "Рамка выделяет задетые блоки, Shift+рамка добавляет, холст при этом не едет (D-121)") {
  this->openGenerator();

  const ModuleId oscillator = this->findModule("oscillator");
  const ModuleId filter = this->findModule("filter");
  const ModuleId amp = this->findModule("amp");
  Rml::Element* canvas = this->get("#canvas");
  Rml::Element* marquee = this->get("#marquee");
  const Rml::Vector2f before = this->offset(this->block(filter));

  // От пустого места под фильтром вверх: рамка задевает только фильтр
  const Rml::Vector2f filterBox = this->offset(this->block(filter));
  const Rml::Vector2f below(filterBox.x + 120.0f, this->offset(canvas).y + this->size(canvas).y - 10.0f);

  this->moveMouse(below);
  this->press();
  this->moveMouse(below + Rml::Vector2f(10.0f, -20.0f));
  this->moveMouse(Rml::Vector2f(filterBox.x + 90.0f, filterBox.y + 20.0f));
  CHECK_FALSE(marquee->IsClassSet("hidden"));
  CHECK(this->view->getFocused() == std::set<ModuleId>{ filter });
  this->release();

  CHECK(marquee->IsClassSet("hidden"));
  CHECK(this->offset(this->block(filter)).x == doctest::Approx(before.x));
  CHECK(this->offset(this->block(filter)).y == doctest::Approx(before.y));

  // Shift+рамка через усилитель добавляет его к фильтру
  const Rml::Vector2f ampBox = this->offset(this->block(amp));
  const Rml::Vector2f ampBelow(ampBox.x + 20.0f, below.y);

  this->dragTo(ampBelow, Rml::Vector2f(ampBox.x + 40.0f, ampBox.y + 20.0f), Rml::Input::KM_SHIFT);
  CHECK(this->view->getFocused() == std::set<ModuleId>{ filter, amp });

  // Без Shift новая рамка начинает выделение заново
  this->dragTo(ampBelow, Rml::Vector2f(ampBox.x + 40.0f, ampBox.y + 20.0f));
  CHECK(this->view->getFocused() == std::set<ModuleId>{ amp });
  CHECK_FALSE(this->view->getFocused().contains(oscillator));
}

TEST_CASE_FIXTURE(EditorFixture, "Выделенные блоки переносятся вместе, клик без движения оставляет один (D-121)") {
  this->openGenerator();

  const ModuleId oscillator = this->findModule("oscillator");
  const ModuleId filter = this->findModule("filter");
  const ModuleId amp = this->findModule("amp");
  const Rml::Vector2f filterTitle = this->center(this->blockTitle(filter));

  this->click(this->blockTitle(oscillator));
  this->click(this->blockTitle(filter), 0, Rml::Input::KM_SHIFT);
  REQUIRE(this->view->getFocused() == std::set<ModuleId>{ oscillator, filter });

  const Rml::Vector2f oscillatorBefore = this->offset(this->block(oscillator));
  const Rml::Vector2f filterBefore = this->offset(this->block(filter));
  const Rml::Vector2f ampBefore = this->offset(this->block(amp));

  this->dragTo(filterTitle, filterTitle + Rml::Vector2f(30.0f, 50.0f));

  CHECK(this->view->getFocused() == std::set<ModuleId>{ oscillator, filter });
  CHECK(this->offset(this->block(oscillator)).x == doctest::Approx(oscillatorBefore.x + 30.0f));
  CHECK(this->offset(this->block(oscillator)).y == doctest::Approx(oscillatorBefore.y + 50.0f));
  CHECK(this->offset(this->block(filter)).x == doctest::Approx(filterBefore.x + 30.0f));
  CHECK(this->offset(this->block(amp)).x == doctest::Approx(ampBefore.x));

  // Положения в модели у обоих, а после кадра блоки не прыгают обратно
  const ModulePosition oscillatorPosition = *this->model().findModule(oscillator)->position;
  const ModulePosition filterPosition = *this->model().findModule(filter)->position;

  this->frame();
  CHECK(this->offset(this->block(oscillator)).x == doctest::Approx(oscillatorBefore.x + 30.0f));
  CHECK(filterPosition.x - oscillatorPosition.x == doctest::Approx(filterBefore.x - oscillatorBefore.x));

  this->click(this->blockTitle(filter));
  CHECK(this->view->getFocused() == std::set<ModuleId>{ filter });
}

TEST_CASE_FIXTURE(EditorFixture, "Фокус переживает перестройку, удалённый модуль из него выпадает, смена графа его снимает") {
  this->openGenerator();

  const ModuleId oscillator = this->findModule("oscillator");
  const ModuleId filter = this->findModule("filter");

  this->click(this->blockTitle(oscillator));
  this->click(this->blockTitle(filter), 0, Rml::Input::KM_SHIFT);
  REQUIRE(this->view->getFocused().size() == 2);

  // Выключение меняет структуру: блоки строятся заново, а рамка фокуса остаётся
  this->apply(SetModuleEnabled{ oscillator, false });
  CHECK(this->view->getFocused() == std::set<ModuleId>{ oscillator, filter });
  CHECK(this->block(oscillator)->IsClassSet("focused"));

  this->apply(RemoveModule{ filter });
  CHECK(this->view->getFocused() == std::set<ModuleId>{ oscillator });

  this->view->openGraph(std::nullopt);
  this->frame();
  CHECK(this->view->getFocused().empty());
}

TEST_CASE_FIXTURE(EditorFixture, "Любое нажатие мыши в окне забирает клавиатуру у DAW (D-116)") {
  const int before = this->keyboardRequests;

  this->click(this->get("#canvas"));
  CHECK(this->keyboardRequests == before + 1);

  this->click(this->get("#canvas"), MIDDLE_BUTTON);
  CHECK(this->keyboardRequests == before + 2);
}

TEST_CASE_FIXTURE(EditorFixture, "Значение вводится числом и подписью, ошибка не меняет параметр") {
  this->openGenerator();

  const ModuleId filter = this->findModule("filter");
  const ModuleId oscillator = this->findModule("oscillator");
  Rml::Element* prompt = this->get("#prompt");
  Rml::Element* input = this->get("#prompt-input");

  CHECK(prompt->IsClassSet("hidden"));

  this->promptValue(this->knob(filter, "cutoff"));

  CHECK_FALSE(prompt->IsClassSet("hidden"));
  CHECK(this->keyboardRequests > 0);
  CHECK(input->GetAttribute<Rml::String>("value", "") == "1000 Hz");

  input->SetAttribute("value", "440 Hz");
  this->click(this->get("[data-action=\"prompt-accept\"]"));

  CHECK(this->value(filter, "cutoff") == 440.0f);
  CHECK(prompt->IsClassSet("hidden"));

  this->promptValue(this->knob(oscillator, "wave"));
  input->SetAttribute("value", "triangle");
  this->key(Rml::Input::KI_RETURN);

  CHECK(this->value(oscillator, "wave") == 4.0f);

  this->promptValue(this->knob(filter, "cutoff"));
  input->SetAttribute("value", "много");
  this->click(this->get("[data-action=\"prompt-accept\"]"));

  CHECK(this->value(filter, "cutoff") == 440.0f);
  CHECK_FALSE(this->view->getMessage().empty());

  this->promptValue(this->knob(filter, "cutoff"));
  input->SetAttribute("value", "5000");
  this->click(this->get("[data-action=\"prompt-cancel\"]"));

  CHECK(this->value(filter, "cutoff") == 440.0f);
}

TEST_CASE_FIXTURE(EditorFixture, "Автоматизация хоста двигает ручку без пересоздания элементов (ТЗ §8.2)") {
  this->openGenerator();

  const ModuleId filter = this->findModule("filter");
  const clap_id slot = *this->instance->slots.findSlot(filter, "cutoff");
  auto* knob = dynamic_cast<Knob*>(this->knob(filter, "cutoff"));

  this->instance->slotInbox.post(slot, 0.25f);
  this->frame();

  CHECK(knob->getValue() == doctest::Approx(0.25f));
  CHECK(this->knob(filter, "cutoff") == knob);
}

TEST_CASE_FIXTURE(EditorFixture, "Новый проект перестраивает вид и выходит из исчезнувшего генератора") {
  this->openGenerator();

  const std::string saved = saveModel(this->model());
  const ModuleId generator = this->findModule("generator");

  this->view->openGraph(generator);
  this->frame();

  SynthModel empty(&this->instance->registry);

  REQUIRE(my_plug_load_preset(this->instance, saveModel(empty), "Empty").has_value());
  this->frame();

  CHECK(this->view->getGraph() == std::nullopt);
  CHECK(this->count(".block") == 1);
  CHECK(this->text(this->get("#preset-button")) == "Empty");

  REQUIRE(my_plug_load_preset(this->instance, saved, "").has_value());
  this->frame();

  CHECK(this->count(".block") == 2);
  CHECK(this->text(this->get("#preset-button")) == "Init");
}

TEST_CASE_FIXTURE(EditorFixture, "Модуль добавляется из меню, автоматически расставленные блоки не прыгают (D-068)") {
  this->openGenerator();

  const ModuleId oscillator = this->findModule("oscillator");
  const Rml::Vector2f before = this->offset(this->block(oscillator));
  const size_t count = this->model().getModules().size();

  this->click(this->get("[data-action=\"add-module\"]"));
  this->clickMenu("LFO");

  REQUIRE(this->model().getModules().size() == count + 1);

  const ModuleId lfo = this->findModule("lfo");

  CHECK(this->model().findModule(lfo)->owner == this->findModule("generator"));
  CHECK(this->model().findModule(lfo)->position.has_value());
  CHECK(this->model().findModule(oscillator)->position.has_value());
  CHECK(this->offset(this->block(oscillator)).x == before.x);
  CHECK(this->offset(this->block(oscillator)).y == before.y);
  CHECK(this->get("#popup")->IsClassSet("hidden"));
}

TEST_CASE_FIXTURE(EditorFixture, "Меню модулей подчиняется правилам графа (D-004)") {
  this->click(this->get("[data-action=\"add-module\"]"));

  Rml::ElementList items;

  this->document->QuerySelectorAll(items, ".menu-item");

  const auto hasItem = [this](const std::string& label) {
    Rml::ElementList current;

    this->document->QuerySelectorAll(current, ".menu-item");

    return std::ranges::any_of(current, [&label](Rml::Element* item) {
      return item->GetAttribute<Rml::String>("data-label", "") == label;
    });
  };

  CHECK(hasItem("Generator"));
  CHECK(hasItem("Filter"));
  CHECK_FALSE(hasItem("Output"));
  CHECK_FALSE(hasItem("Macros"));

  this->key(Rml::Input::KI_ESCAPE);
  this->openGenerator();
  this->click(this->get("[data-action=\"add-module\"]"));

  CHECK_FALSE(hasItem("Generator"));
  CHECK(hasItem("Filter"));
}

TEST_CASE_FIXTURE(EditorFixture, "Правый клик по холсту добавляет модуль в это место") {
  Rml::Element* canvas = this->get("#canvas");
  const Rml::Vector2f point = this->offset(canvas) + Rml::Vector2f(700.0f, 300.0f);

  this->moveMouse(point);
  this->press(RIGHT_BUTTON);
  this->release(RIGHT_BUTTON);
  this->clickMenu("Add");
  this->clickMenu("Filter");

  const auto added = std::ranges::find_if(this->model().getModules(), [](const auto& entry) {
    return !entry.second.owner && entry.second.descriptor->type == "filter";
  });

  REQUIRE(added != this->model().getModules().end());
  REQUIRE(added->second.position.has_value());
  CHECK(added->second.position->x == doctest::Approx(700.0f));
  CHECK(added->second.position->y == doctest::Approx(300.0f));
}

TEST_CASE_FIXTURE(EditorFixture, "Клик мимо меню закрывает его") {
  this->click(this->get("[data-action=\"add-module\"]"));
  CHECK_FALSE(this->get("#popup")->IsClassSet("hidden"));

  this->moveMouse(this->center(this->get("#canvas")));
  this->press();
  this->release();

  CHECK(this->get("#popup")->IsClassSet("hidden"));
}

TEST_CASE_FIXTURE(EditorFixture, "Блок передвигается, положение в модели и в пресете (D-065)") {
  const ModuleId output = this->model().getOutputId();
  Rml::Element* title = this->blockTitle(output);
  const Rml::Vector2f before = this->offset(this->block(output));
  const Rml::Vector2f start = this->center(title);

  this->dragTo(start, start + Rml::Vector2f(100.0f, 50.0f));

  const Rml::Vector2f after = this->offset(this->block(output));

  CHECK(after.x == doctest::Approx(before.x + 100.0f).epsilon(0.02));
  CHECK(after.y == doctest::Approx(before.y + 50.0f).epsilon(0.02));
  REQUIRE(this->model().findModule(output)->position.has_value());

  const std::string text = saveModel(this->model());

  CHECK(text.find("\"position\"") != std::string::npos);
  CHECK(this->dirtyMarks > 0);
}

TEST_CASE_FIXTURE(EditorFixture, "Сдвиг холста не меняет модель, блок после сдвига ставится верно") {
  const ModuleId output = this->model().getOutputId();
  Rml::Element* canvas = this->get("#canvas");
  const Rml::Vector2f free = this->offset(canvas) + Rml::Vector2f(900.0f, 400.0f);
  const int marks = this->dirtyMarks;
  const Rml::Vector2f before = this->offset(this->block(output));

  this->panCanvas(free, free + Rml::Vector2f(-40.0f, 30.0f));

  CHECK(this->dirtyMarks == marks);
  CHECK_FALSE(this->model().findModule(output)->position.has_value());
  CHECK(this->offset(this->block(output)).x == doctest::Approx(before.x - 40.0f).epsilon(0.02));

  const Rml::Vector2f start = this->center(this->blockTitle(output));

  this->dragTo(start, start + Rml::Vector2f(10.0f, 10.0f));

  const ModulePosition position = *this->model().findModule(output)->position;

  // В модели положение без сдвига холста
  CHECK(position.x == doctest::Approx(before.x + 10.0f - this->offset(canvas).x).epsilon(0.02));
}

TEST_CASE_FIXTURE(EditorFixture, "Модуль удаляется и отключается кнопками блока (ТЗ §3.3)") {
  this->openGenerator();

  const ModuleId filter = this->findModule("filter");

  this->click(this->block(filter)->QuerySelector("[data-action=\"toggle\"]"));

  CHECK_FALSE(this->model().findModule(filter)->enabled);
  CHECK(this->block(filter)->IsClassSet("disabled"));

  this->click(this->block(filter)->QuerySelector("[data-action=\"toggle\"]"));

  CHECK(this->model().findModule(filter)->enabled);

  this->click(this->block(filter)->QuerySelector("[data-action=\"remove\"]"));

  CHECK(this->model().findModule(filter) == nullptr);
  CHECK(this->find(".block[data-module=\"" + std::to_string(filter) + "\"]") == nullptr);
}

TEST_CASE_FIXTURE(EditorFixture, "Удаление генератора убирает его подграф и маршруты из матрицы (ТЗ §3.3)") {
  CHECK(this->count(".route") == 1);

  this->click(this->block(this->findModule("generator"))->QuerySelector("[data-action=\"remove\"]"));

  CHECK(this->count(".route") == 0);
  CHECK(this->count(".matrix-empty") == 1);
  CHECK(this->model().getRoutes().empty());
}

TEST_CASE_FIXTURE(EditorFixture, "Аудиопровод тянется от выхода ко входу и наоборот (ТЗ §8.1)") {
  this->openGenerator();

  const ModuleId oscillator = this->findModule("oscillator");
  const ModuleId amp = this->findModule("amp");
  const Connection forward = { oscillator, "out", amp, "in" };

  this->drag(this->port(oscillator, "out", "output"), this->port(amp, "in", "input"));
  CHECK(hasConnection(this->model(), forward));

  this->apply(Disconnect{ forward });

  this->drag(this->port(amp, "in", "input"), this->port(oscillator, "out", "output"));
  CHECK(hasConnection(this->model(), forward));
}

TEST_CASE_FIXTURE(EditorFixture, "Провод можно отпустить на блок с одним подходящим портом") {
  this->openGenerator();

  const ModuleId oscillator = this->findModule("oscillator");
  const ModuleId amp = this->findModule("amp");

  this->drag(this->port(oscillator, "out", "output"), this->blockTitle(amp));

  CHECK(hasConnection(this->model(), { oscillator, "out", amp, "in" }));
}

TEST_CASE_FIXTURE(EditorFixture, "Недопустимые провода не создаются и не подсвечиваются (D-007)") {
  this->openGenerator();

  const ModuleId oscillator = this->findModule("oscillator");
  const ModuleId filter = this->findModule("filter");
  const ModuleId amp = this->findModule("amp");
  const size_t connections = this->model().getConnections().size();
  Rml::Element* target = this->port(filter, "in", "input");
  const Rml::Vector2f start = this->center(this->port(amp, "out", "output"));

  this->moveMouse(start);
  this->press();
  this->moveMouse(start + Rml::Vector2f(-5.0f, 0.0f));
  this->moveMouse(this->center(target));

  // Цикл amp -> filter -> amp запрещён, а вход осциллятора отсутствует
  CHECK_FALSE(target->IsClassSet("legal"));

  this->release();

  CHECK(this->model().getConnections().size() == connections);
  CHECK(this->view->getMessage().empty());

  // Подсветка не остаётся после отпускания
  this->drag(this->port(oscillator, "out", "output"), this->get("#canvas"));

  CHECK(this->count(".legal") == 0);
  CHECK(this->model().getConnections().size() == connections);
}

TEST_CASE_FIXTURE(EditorFixture, "Провод модуляции тянется на ручку, новый маршрут виден в матрице (D-064)") {
  this->openGenerator();

  const ModuleId env = this->findModule("env");
  const ModuleId filter = this->findModule("filter");
  const auto modulation = [this](ModuleId module, const std::string& port) {
    return this->port(module, port, "modulation");
  };

  this->drag(modulation(env, "out"), this->knob(filter, "cutoff"));

  const ModRoute* route = findRoute(this->model(), env, filter, "cutoff");

  REQUIRE(route != nullptr);
  CHECK(route->depth == 0.5f);
  CHECK(this->count(".route") == 2);
}

TEST_CASE_FIXTURE(EditorFixture, "Ступенчатая ручка без модуляции и повторный маршрут не принимают провод (D-025)") {
  this->openGenerator();

  const ModuleId env = this->findModule("env");
  const ModuleId amp = this->findModule("amp");
  const size_t routes = this->model().getRoutes().size();

  // Маршрут ENV -> gain уже есть в пресете
  this->drag(this->port(env, "out", "modulation"), this->knob(amp, "gain"));

  CHECK(this->model().getRoutes().size() == routes);

  // Цель не подсвечена, поэтому отпускание на неё просто ничего не делает, без сообщения об ошибке
  CHECK(this->view->getMessage().empty());
}

TEST_CASE_FIXTURE(EditorFixture, "Макрос в панели: маршрут между уровнями виден меткой и в матрице (D-063)") {
  this->openGenerator();

  const ModuleId filter = this->findModule("filter");

  CHECK(this->cell(filter, "cutoff")->QuerySelector(".knob-mark") == nullptr);

  this->drag(this->port(MACROS_MODULE_ID, "macro1", "modulation"), this->knob(filter, "cutoff"));

  REQUIRE(findRoute(this->model(), MACROS_MODULE_ID, filter, "cutoff") != nullptr);
  CHECK(this->cell(filter, "cutoff")->QuerySelector(".knob-mark") != nullptr);
  CHECK(this->count(".route") == 2);

  // Макрос сам себя не модулирует
  this->drag(this->port(MACROS_MODULE_ID, "macro1", "modulation"), this->knob(MACROS_MODULE_ID, "macro2"));

  CHECK(this->model().getRoutes().size() == 2);
}

TEST_CASE_FIXTURE(EditorFixture, "Velocity доступна внутри генератора (D-052)") {
  this->openGenerator();

  const ModuleId generator = this->findModule("generator");
  const ModuleId filter = this->findModule("filter");

  this->drag(this->port(generator, "velocity", "modulation"), this->knob(filter, "cutoff"));

  CHECK(findRoute(this->model(), generator, filter, "cutoff") != nullptr);
}

TEST_CASE_FIXTURE(EditorFixture, "Клик по проводу выделяет его, кнопка удаляет") {
  this->openGenerator();

  const ModuleId oscillator = this->findModule("oscillator");
  const ModuleId filter = this->findModule("filter");
  const Connection connection = { oscillator, "out", filter, "in" };
  Rml::Element* remove = this->get("#wire-remove");
  Rml::Element* canvas = this->get("#canvas");

  CHECK(remove->IsClassSet("hidden"));

  // Провод идёт между портами почти горизонтально, поэтому его середину видно посреди них
  const Rml::Vector2f from = this->center(this->port(oscillator, "out", "output"));
  const Rml::Vector2f to = this->offset(this->port(filter, "in", "input"));
  const Rml::Vector2f middle = (from + to + Rml::Vector2f(0.0f, 7.0f)) * 0.5f;

  REQUIRE(this->context->GetElementAtPoint(middle) == canvas);

  this->moveMouse(middle);
  this->press();
  this->release();

  CHECK_FALSE(remove->IsClassSet("hidden"));

  this->click(remove);

  CHECK_FALSE(hasConnection(this->model(), connection));
  CHECK(remove->IsClassSet("hidden"));
}

TEST_CASE_FIXTURE(EditorFixture, "Клавиша Delete удаляет выделенный провод, клик мимо снимает выделение") {
  this->openGenerator();

  const ModuleId oscillator = this->findModule("oscillator");
  const ModuleId filter = this->findModule("filter");
  const Connection connection = { oscillator, "out", filter, "in" };
  const Rml::Vector2f from = this->center(this->port(oscillator, "out", "output"));
  const Rml::Vector2f to = this->offset(this->port(filter, "in", "input"));
  const Rml::Vector2f middle = (from + to + Rml::Vector2f(0.0f, 7.0f)) * 0.5f;

  this->moveMouse(middle);
  this->press();
  this->release();
  this->moveMouse(this->center(this->get("#canvas")));
  this->press();
  this->release();

  CHECK(this->get("#wire-remove")->IsClassSet("hidden"));

  this->key(Rml::Input::KI_DELETE);
  CHECK(hasConnection(this->model(), connection));

  this->moveMouse(middle);
  this->press();
  this->release();
  this->key(Rml::Input::KI_DELETE);

  CHECK_FALSE(hasConnection(this->model(), connection));
}

TEST_CASE_FIXTURE(EditorFixture, "Глубина меняется ползунком матрицы, маршрут удаляется кнопкой (ТЗ §6.3)") {
  const ModRoute route = this->model().getRoutes().front();
  Rml::Element* slider = this->get(".route-depth");
  const float width = this->size(slider).x;
  const Rml::Vector2f left = this->offset(slider) + Rml::Vector2f(0.0f, 5.0f);

  this->moveMouse(left + Rml::Vector2f(width * 0.5f, 0.0f));
  this->press();
  this->moveMouse(left + Rml::Vector2f(width * 0.25f, 0.0f));
  this->release();

  CHECK(this->model().getRoutes().front().depth == doctest::Approx(-0.5f).epsilon(0.03));
  CHECK(this->text(this->get(".route-value")) == "-0.50");

  this->click(this->get("[data-action=\"remove-route\"]"));

  CHECK(this->model().getRoutes().empty());
  CHECK(findRoute(this->model(), route.source.module, route.target.module, route.target.parameter) == nullptr);
}

TEST_CASE_FIXTURE(EditorFixture, "Ползунок и кнопка строки матрицы действуют на свой маршрут") {
  const ModRoute first = this->model().getRoutes().front();
  const std::string output = this->model().findModule(MACROS_MODULE_ID)->descriptor->modOutputs[2].key;

  this->apply(AddRoute{ { { MACROS_MODULE_ID, output }, { this->findModule("filter"), "cutoff" }, 0.5f } });

  Rml::ElementList sliders;

  this->document->QuerySelectorAll(sliders, ".route-depth");
  REQUIRE(sliders.size() == 2);

  const float width = this->size(sliders[1]).x;
  const Rml::Vector2f left = this->offset(sliders[1]) + Rml::Vector2f(0.0f, 5.0f);

  this->moveMouse(left + Rml::Vector2f(width * 0.5f, 0.0f));
  this->press();
  this->moveMouse(left + Rml::Vector2f(width * 0.25f, 0.0f));
  this->release();

  CHECK(this->model().getRoutes()[0].depth == first.depth);
  CHECK(this->model().getRoutes()[1].depth == doctest::Approx(-0.5f).epsilon(0.03));

  Rml::ElementList buttons;

  this->document->QuerySelectorAll(buttons, "[data-action=\"remove-route\"]");
  REQUIRE(buttons.size() == 2);
  this->click(buttons[1]);

  REQUIRE(this->model().getRoutes().size() == 1);
  CHECK(this->model().getRoutes().front().source == first.source);
  CHECK(this->model().getRoutes().front().target == first.target);
}

TEST_CASE_FIXTURE(EditorFixture, "Перетаскивание глубины не переходит на соседний маршрут, если свой уже удалён") {
  const ModRoute first = this->model().getRoutes().front();
  const std::string output = this->model().findModule(MACROS_MODULE_ID)->descriptor->modOutputs[2].key;

  this->apply(AddRoute{ { { MACROS_MODULE_ID, output }, { this->findModule("filter"), "cutoff" }, 0.5f } });

  Rml::Element* slider = this->get(".route-depth");
  const float width = this->size(slider).x;
  const Rml::Vector2f left = this->offset(slider) + Rml::Vector2f(0.0f, 5.0f);

  this->moveMouse(left + Rml::Vector2f(width * 0.5f, 0.0f));
  this->press();
  this->moveMouse(left + Rml::Vector2f(width * 0.4f, 0.0f));

  // Правка из хоста пришла раньше кадра: вид ещё показывает удалённый маршрут
  REQUIRE(my_plug_apply_command(this->instance, RemoveRoute{ first.source, first.target }).has_value());
  this->moveMouse(left + Rml::Vector2f(width * 0.25f, 0.0f));
  this->release();

  REQUIRE(this->model().getRoutes().size() == 1);
  CHECK(this->model().getRoutes().front().depth == 0.5f);
  CHECK(this->view->getMessage().empty());
}

TEST_CASE_FIXTURE(EditorFixture, "Маршрут между уровнями добавляется из матрицы (ТЗ §6.2)") {
  this->click(this->get("[data-action=\"add-route\"]"));
  this->clickMenu("Macro 3");
  this->frame();
  this->clickMenu("G1 Filter 1 Cutoff");

  const ModuleId filter = this->findModule("filter");

  CHECK(findRoute(this->model(), MACROS_MODULE_ID, filter, "cutoff") != nullptr);
  CHECK(this->count(".route") == 2);
}

TEST_CASE_FIXTURE(EditorFixture, "Меню целей маршрута показывает только допустимое (D-004)") {
  const auto listItems = [this] {
    Rml::ElementList items;
    std::vector<std::string> labels;

    this->document->QuerySelectorAll(items, ".menu-item");

    for (Rml::Element* item : items) {
      labels.push_back(item->GetAttribute<Rml::String>("data-label", ""));
    }

    return labels;
  };

  this->click(this->get("[data-action=\"add-route\"]"));
  this->clickMenu("G1 ENV 1");
  this->frame();

  const std::vector<std::string> labels = listItems();

  CHECK(std::ranges::contains(labels, "G1 Filter 1 Cutoff"));

  // Этот маршрут уже есть, а параметр генератора не модулируется
  CHECK_FALSE(std::ranges::contains(labels, "G1 Amp 1 Gain"));
  CHECK_FALSE(std::ranges::contains(labels, "G1 Polyphony"));
}

TEST_CASE_FIXTURE(EditorFixture, "Пресеты: сохранение как новый, обновление только осознанно, загрузка из списка (ТЗ §9)") {
  const std::filesystem::path directory = std::filesystem::temp_directory_path() / "sint-gui-presets";

  std::filesystem::remove_all(directory);
  this->instance->presetLibrary.emplace(directory);

  const ModuleId filter = this->findModule("filter");

  this->apply(SetParameter{ filter, "cutoff", 700.0f });

  // У пресета по умолчанию нет файла, поэтому Save спрашивает имя
  this->click(this->get("[data-action=\"save\"]"));
  CHECK_FALSE(this->get("#prompt")->IsClassSet("hidden"));

  this->get("#prompt-input")->SetAttribute("value", "Бас");
  this->click(this->get("[data-action=\"prompt-accept\"]"));

  CHECK(this->text(this->get("#preset-button")) == "Бас");

  this->apply(SetParameter{ filter, "cutoff", 800.0f });

  // Новый файл с занятым именем не заменяет старый
  this->click(this->get("[data-action=\"save-as\"]"));
  this->click(this->get("[data-action=\"prompt-accept\"]"));

  CHECK_FALSE(this->view->getMessage().empty());
  CHECK(loadModel(&this->instance->registry, *this->instance->presetLibrary->read("Бас"))->findModule(filter)->parameters.at("cutoff") == 700.0f);

  this->click(this->get("[data-action=\"save\"]"));

  CHECK(loadModel(&this->instance->registry, *this->instance->presetLibrary->read("Бас"))->findModule(filter)->parameters.at("cutoff") == 800.0f);

  this->click(this->get("#preset-button"));
  this->clickMenu("Init");
  this->frame();

  CHECK(this->value(filter, "cutoff") == 1000.0f);
  CHECK(this->text(this->get("#preset-button")) == "Init");

  this->click(this->get("#preset-button"));
  this->clickMenu("Бас");
  this->frame();

  CHECK(this->value(filter, "cutoff") == 800.0f);

  std::filesystem::remove_all(directory);
}

TEST_CASE_FIXTURE(EditorFixture, "Текст из файла не становится разметкой") {
  REQUIRE(my_plug_load_preset(this->instance, saveModel(this->model()), "<b>x</b>&").has_value());
  this->frame();

  CHECK(this->get("#preset-button")->GetNumChildren() == 1);
  CHECK(this->get("#preset-button")->QuerySelector("b") == nullptr);
}

TEST_CASE_FIXTURE(EditorFixture, "Тип неизвестного модуля из файла не становится разметкой") {
  const std::string text = R"({
    "version": 1, "nextModuleId": 5,
    "modules": [
      { "id": 1, "type": "output", "typeVersion": 1 },
      { "id": 2, "type": "<b>x</b>", "typeVersion": 7 }
    ],
    "connections": [],
    "routes": []
  })";

  REQUIRE(my_plug_load_preset(this->instance, text, "Stub").has_value());
  this->frame();

  CHECK(this->block(2)->QuerySelector(".block-title b") == nullptr);
}

TEST_CASE_FIXTURE(EditorFixture, "Неизвестный модуль виден, двигается и не даёт менять свои данные (D-021, D-065)") {
  const std::string text = R"({
    "version": 1, "nextModuleId": 5,
    "modules": [
      { "id": 1, "type": "output", "typeVersion": 1 },
      { "id": 2, "type": "future.chorus", "typeVersion": 7, "parameters": { "rate": 0.5 } }
    ],
    "connections": [ { "fromModule": 2, "fromPort": "out", "toModule": 1, "toPort": "in" } ],
    "routes": []
  })";

  REQUIRE(my_plug_load_preset(this->instance, text, "Stub").has_value());
  this->frame();

  Rml::Element* stub = this->block(2);

  CHECK(stub->IsClassSet("stub"));
  CHECK(stub->QuerySelector("knob") == nullptr);
  CHECK(stub->QuerySelector("[data-action=\"toggle\"]") == nullptr);

  const Rml::Vector2f start = this->center(stub->QuerySelector(".block-title"));

  this->dragTo(start, start + Rml::Vector2f(30.0f, 30.0f));

  CHECK(this->model().findModule(2)->position.has_value());
  CHECK(saveModel(this->model()).find("future.chorus") != std::string::npos);
}

TEST_CASE_FIXTURE(EditorFixture, "Ошибка загрузки пресета видна и не меняет модель") {
  const std::filesystem::path directory = std::filesystem::temp_directory_path() / "sint-gui-bad-preset";

  std::filesystem::remove_all(directory);
  this->instance->presetLibrary.emplace(directory);

  REQUIRE(this->instance->presetLibrary->write("Bad", "не JSON", PRESET_WRITE::CREATE).has_value());

  const SynthModel before = this->model();

  this->click(this->get("#preset-button"));
  this->clickMenu("Bad");
  this->frame();

  CHECK(this->model() == before);
  CHECK_FALSE(this->view->getMessage().empty());
  CHECK(this->text(this->get("#preset-button")) == "Init");

  std::filesystem::remove_all(directory);
}

TEST_CASE_FIXTURE(EditorFixture, "Параметр без слота работает, но помечен: хост его не видит (D-011)") {
  this->openGenerator();

  const ModuleId generator = this->findModule("generator");

  // 7 параметров на ENV: столько модулей заведомо не помещаются в пул из 1024 слотов
  for (int index = 0; index < 150; index++) {
    REQUIRE(my_plug_apply_command(this->instance, AddModule{ "env", generator }).has_value());
  }

  this->frame();

  CHECK(this->count(".knob-mark.unexported") > 0);
}

TEST_CASE_FIXTURE(EditorFixture, "Числовая локаль хоста не ломает расположение и подписи (D-025)") {
  // Хост мог поменять локаль на весь процесс. В этой среде её может не быть, тогда проверка бессмысленна
  const std::string previous = std::setlocale(LC_NUMERIC, nullptr);

  if (!std::setlocale(LC_NUMERIC, "ru_RU.UTF-8") && !std::setlocale(LC_NUMERIC, "de_DE.UTF-8")) {
    MESSAGE("Нет локали с десятичной запятой, проверка пропущена");
    return;
  }

  const ModuleId output = this->model().getOutputId();

  this->apply(SetModulePosition{ output, { 300.5f, 120.25f } });

  const Rml::Vector2f offset = this->offset(this->block(output)) - this->offset(this->get("#canvas"));

  CHECK(offset.x == doctest::Approx(300.5f).epsilon(0.01));
  CHECK(offset.y == doctest::Approx(120.25f).epsilon(0.01));
  CHECK(this->text(this->get(".route-value")) == "+1.00");

  std::setlocale(LC_NUMERIC, previous.c_str());
}

TEST_CASE("Закрытие и открытие редактора не накапливает память (без OpenGL)") {
  const auto readMemory = [] {
    FILE* file = std::fopen("/proc/self/statm", "r");
    long size = 0;
    long resident = 0;

    REQUIRE(file != nullptr);
    REQUIRE(std::fscanf(file, "%ld %ld", &size, &resident) == 2);
    std::fclose(file);

    return resident * 4;
  };

  // Первые окна заполняют кэши шрифтов и аллокатора, рост считается после них
  for (int index = 0; index < 20; index++) {
    EditorFixture fixture;
  }

  const long before = readMemory();

  for (int index = 0; index < 100; index++) {
    EditorFixture fixture;
  }

  const long growth = readMemory() - before;

  MESSAGE("Рост за 100 открытий: " << growth << " КБ");
  CHECK(growth < 500);
}

TEST_CASE_FIXTURE(EditorFixture, "Высота блока для авторасстановки совпадает с настоящей у каждого модуля (D-108)") {
  const ModuleId generator = this->findModule("generator");

  for (const ModuleDescriptor* descriptor : this->instance->registry.getAll()) {
    if (descriptor->role == MODULE_ROLE::OUTPUT || descriptor->role == MODULE_ROLE::MACROS) {
      continue;
    }

    // Модуль, который живёт в голосе, проверяется в подграфе, остальные в главном графе
    const std::optional<ModuleId> owner = descriptor->isAllowedInPoly && descriptor->role != MODULE_ROLE::GENERATOR
      ? std::optional<ModuleId>(generator)
      : std::nullopt;

    this->apply(AddModule{ descriptor->type, owner });
  }

  // ID заглушки не совпадает с ID открытого генератора: иначе вид остался бы внутри него (docs/BACKLOG.md)
  const std::string stub = R"({
    "version": 1, "nextModuleId": 10,
    "modules": [ { "id": 1, "type": "output", "typeVersion": 1 }, { "id": 9, "type": "future.chorus", "typeVersion": 7 } ],
    "connections": [], "routes": []
  })";

  const auto checkHeights = [this] {
    const float scale = this->context->GetDensityIndependentPixelRatio();

    for (const auto& [id, block] : this->view->getScene().getBlocks()) {
      const ModuleInstance& module = *this->model().findModule(id);

      CAPTURE(module.descriptor->type);
      CHECK(this->size(block).y / scale == doctest::Approx(getBlockHeight(module)).epsilon(0.001));
    }
  };

  checkHeights();
  this->openGenerator();
  checkHeights();

  REQUIRE(my_plug_load_preset(this->instance, stub, "Stub").has_value());
  this->frame();
  REQUIRE(this->view->getScene().getBlocks().size() == 2);
  checkHeights();
}

TEST_CASE_FIXTURE(EditorFixture, "Зажатый Space и клавиши без действия не просят кадр, клавиши с действием и ввод текста просят") {
  this->frame();
  REQUIRE_FALSE(this->view->update());

  // Автоповтор X11: отпускание и нажатие десятки раз в секунду
  for (int repeat = 0; repeat < 10; repeat++) {
    this->context->ProcessKeyDown(Rml::Input::KI_SPACE, 0);
    CHECK_FALSE(this->view->update());
    this->context->ProcessKeyUp(Rml::Input::KI_SPACE, 0);
    CHECK_FALSE(this->view->update());
  }

  this->context->ProcessKeyDown(Rml::Input::KI_F5, 0);
  CHECK_FALSE(this->view->update());
  this->context->ProcessKeyDown(Rml::Input::KI_G, Rml::Input::KM_CTRL);
  CHECK_FALSE(this->view->update());

  // Space после отпускания по-прежнему готовит сдвиг холста
  Rml::Element* canvas = this->get("#canvas");
  const Rml::Vector2f from = this->offset(canvas) + Rml::Vector2f(600.0f, 300.0f);
  const Rml::Vector2f before = this->offset(this->blockTitle(this->findModule("generator")));

  this->context->ProcessKeyDown(Rml::Input::KI_SPACE, 0);
  this->dragTo(from, from + Rml::Vector2f(40.0f, 0.0f));
  this->context->ProcessKeyUp(Rml::Input::KI_SPACE, 0);
  this->frame();

  CHECK(this->offset(this->blockTitle(this->findModule("generator"))).x == doctest::Approx(before.x + 40.0f));

  this->context->ProcessKeyDown(Rml::Input::KI_ESCAPE, 0);
  CHECK(this->view->update());

  // В поле ввода любая клавиша меняет текст
  this->openGenerator();
  this->promptValue(this->knob(this->findModule("filter"), "cutoff"));
  this->frame();
  this->view->update();
  this->context->ProcessKeyDown(Rml::Input::KI_BACK, 0);
  CHECK(this->view->update());
}

TEST_CASE_FIXTURE(EditorFixture, "Перенос блока меняет модель и проект, но не таблицу слотов") {
  const ModuleId generator = this->findModule("generator");
  const uint64_t revision = this->instance->modelRevision;
  const int dirty = this->dirtyMarks;
  const SlotTable slots = this->instance->slots;

  this->apply(SetModulePosition{ generator, { 321.0f, 123.0f } });

  CHECK(this->instance->modelRevision == revision + 1);
  CHECK(this->dirtyMarks == dirty + 1);
  CHECK(this->instance->slots == slots);
  CHECK(this->model().findModule(generator)->position == ModulePosition{ 321.0f, 123.0f });

  // Вид догоняет модель: блок стоит на новом месте
  const Rml::Vector2f world = this->offset(this->get("#world"));

  CHECK(this->offset(this->block(generator)).x - world.x == doctest::Approx(321.0f).epsilon(0.01));

  // Следующая правка схемы доходит до движка как обычно
  this->apply(AddModule{ "lfo" });
  CHECK(this->instance->slots.findSlot(this->findModule("lfo"), "rate").has_value());
}

TEST_CASE_FIXTURE(EditorFixture, "В режиме BPM ручки времени ENV подписаны долями такта (D-138, D-140)") {
  this->openGenerator();

  const ModuleId env = this->findModule("env");
  const auto shown = [this, env](const std::string& parameter) {
    for (const KnobView& knob : this->view->getScene().getKnobs()) {
      if (knob.module == env && knob.parameter->key == parameter) {
        return knob.shownText;
      }
    }

    FAIL("Нет ручки " << parameter);
    return std::string();
  };

  CHECK(shown("decay") == "300ms");
  CHECK(shown("hold") == "0.0ms");

  this->instance->hostTempo = 120.0f;
  this->apply(SetParameter{ env, "sync", 1.0f });

  // Все времена переведены в ближайшие доли по отношению длительностей: 5 мс ближе к 1/128T (10,4 мс), чем к «0» (1 мс)
  CHECK(shown("attack") == "1/128T");
  CHECK(shown("hold") == "0");
  CHECK(shown("decay") == "1/4T");
  CHECK(shown("release") == "1/16D");
  CHECK(this->block(env)->QuerySelector(".sync-switch")->IsClassSet("is-on"));
}
