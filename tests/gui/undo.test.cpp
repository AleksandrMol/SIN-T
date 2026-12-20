#include <doctest/doctest.h>

#include <RmlUi/Core.h>

#include <algorithm>
#include <cstring>
#include <optional>
#include <set>
#include <string>

#include "../../engine/preset/preset.h"
#include "../../gui/knob/knob.h"
#include "./editorFixture.h"

namespace {
  constexpr int CTRL = Rml::Input::KM_CTRL;
  constexpr int CTRL_SHIFT = Rml::Input::KM_CTRL | Rml::Input::KM_SHIFT;

  /**
   * Состояние проекта в памяти: как его сохраняет и отдаёт обратно DAW
   */
  struct MemoryStream {
    std::string text;
    size_t offset = 0;

    clap_ostream_t output() {
      return { this, [](const clap_ostream_t* stream, const void* buffer, uint64_t size) -> int64_t {
        ((MemoryStream*)stream->ctx)->text.append((const char*)buffer, size);
        return (int64_t)size;
      } };
    }

    clap_istream_t input() {
      return { this, [](const clap_istream_t* stream, void* buffer, uint64_t size) -> int64_t {
        auto* self = (MemoryStream*)stream->ctx;
        const size_t count = std::min((size_t)size, self->text.size() - self->offset);

        std::memcpy(buffer, self->text.data() + self->offset, count);
        self->offset += count;

        return (int64_t)count;
      } };
    }
  };

  struct UndoFixture : EditorFixture {
    void undo() {
      this->key(Rml::Input::KI_Z, CTRL);
    }

    void redo() {
      this->key(Rml::Input::KI_Z, CTRL_SHIFT);
    }

    /**
     * Положение ручки на экране, 0..1
     */
    float knobPosition(ModuleId module, const std::string& parameter) {
      return dynamic_cast<Knob*>(this->knob(module, parameter))->getValue();
    }

    float normalized(ModuleId module, const std::string& parameter, float value) const {
      const ParameterDescriptor* descriptor = findByKey(this->model().findModule(module)->descriptor->parameters, parameter);

      REQUIRE(descriptor);
      return toNormalized(*descriptor, value);
    }

    size_t undoCount() const {
      return this->instance->history.getUndoCount();
    }

    const clap_plugin_state_t* state() const {
      return (const clap_plugin_state_t*)this->plugin->get_extension(this->plugin, CLAP_EXT_STATE);
    }
  };
}

TEST_CASE_FIXTURE(UndoFixture, "Движение ручки от нажатия до отпускания — один шаг отмены (D-122)") {
  this->openGenerator();

  const ModuleId filter = this->findModule("filter");
  const float before = this->value(filter, "cutoff");
  const Rml::Vector2f knob = this->center(this->knob(filter, "cutoff"));

  // Много промежуточных значений, а шаг один
  this->moveMouse(knob);
  this->press();

  for (int index = 1; index <= 5; index++) {
    this->moveMouse(knob + Rml::Vector2f(0.0f, -10.0f * (float)index));
  }

  this->release();

  const float after = this->value(filter, "cutoff");

  REQUIRE(after > before);
  CHECK(this->undoCount() == 1);

  this->undo();
  CHECK(this->value(filter, "cutoff") == before);
  CHECK(this->knobPosition(filter, "cutoff") == doctest::Approx(this->normalized(filter, "cutoff", before)));

  this->redo();
  CHECK(this->value(filter, "cutoff") == after);

  // Ctrl+Y тоже возвращает
  this->undo();
  this->key(Rml::Input::KI_Y, CTRL);
  CHECK(this->value(filter, "cutoff") == after);
}

TEST_CASE_FIXTURE(UndoFixture, "Действие, которое ничего не поменяло, шагом не становится") {
  this->openGenerator();

  // Ручка, которую повели вбок: перетаскивание началось, а значение прежнее
  const Rml::Vector2f knob = this->center(this->knob(this->findModule("filter"), "cutoff"));

  this->dragTo(knob, knob + Rml::Vector2f(40.0f, 0.0f));
  CHECK(this->instance->stepDepth == 0);
  CHECK(this->undoCount() == 0);
}

TEST_CASE_FIXTURE(UndoFixture, "Перенос группы вместе с записью авторасстановки отменяется одним шагом (D-122)") {
  this->openGenerator();

  const ModuleId oscillator = this->findModule("oscillator");
  const ModuleId filter = this->findModule("filter");
  const Rml::Vector2f oscillatorBefore = this->offset(this->block(oscillator));
  const Rml::Vector2f filterBefore = this->offset(this->block(filter));
  const SynthModel modelBefore = this->model();

  this->view->setFocused({ oscillator, filter });

  const Rml::Vector2f title = this->center(this->blockTitle(filter));

  this->dragTo(title, title + Rml::Vector2f(40.0f, 30.0f));
  REQUIRE(this->offset(this->block(oscillator)).x == doctest::Approx(oscillatorBefore.x + 40.0f));
  CHECK(this->undoCount() == 1);

  this->undo();
  CHECK(this->model() == modelBefore);
  CHECK(this->offset(this->block(oscillator)).x == doctest::Approx(oscillatorBefore.x));
  CHECK(this->offset(this->block(filter)).y == doctest::Approx(filterBefore.y));
}

TEST_CASE_FIXTURE(UndoFixture, "Удалённый модуль возвращается со своим ID, проводами и маршрутами, новый модуль ID не повторяет") {
  const ModuleId generator = this->findModule("generator");
  const SynthModel before = this->model();

  REQUIRE(this->model().getRoutes().size() == 1);

  this->click(this->block(generator)->QuerySelector("[data-action=\"remove\"]"));
  REQUIRE(this->model().findModule(generator) == nullptr);

  this->undo();
  CHECK(this->model() == before);
  CHECK(this->count(".route") == 1);
  CHECK(this->block(generator) != nullptr);

  // ID отменённого модуля не достаётся новому (D-036)
  this->redo();
  this->undo();

  const ModuleId next = this->model().getNextId();

  this->click(this->get("[data-action=\"add-module\"]"));
  this->clickMenu("Generator");
  CHECK(this->model().findModule(next) != nullptr);
  CHECK(next > generator);
}

TEST_CASE_FIXTURE(UndoFixture, "Модуль из меню с его местом — один шаг, после отмены его нет") {
  const SynthModel before = this->model();

  this->click(this->get("[data-action=\"add-module\"]"));
  this->clickMenu("Generator");
  REQUIRE(this->model().getModules().size() > before.getModules().size());
  CHECK(this->undoCount() == 1);

  this->undo();
  CHECK(this->model().getModules() == before.getModules());
  CHECK(this->model().getConnections() == before.getConnections());
  CHECK(this->model().getRoutes() == before.getRoutes());

  // Счётчик ID назад не уходит (D-036)
  CHECK(this->model().getNextId() > before.getNextId());
}

TEST_CASE_FIXTURE(UndoFixture, "Загрузка пресета отменяется: правки и имя возвращаются, значения по умолчанию тоже (D-123)") {
  const ModuleId filter = this->findModule("filter");

  this->apply(SetParameter{ filter, "cutoff", 700.0f });

  const SynthModel edited = this->model();
  const std::string name = this->instance->presetName;
  const SynthModel loaded = *this->instance->loadedModel;
  SynthModel empty(&this->instance->registry);

  REQUIRE(my_plug_load_preset(this->instance, saveModel(empty), "Empty").has_value());
  this->frame();
  REQUIRE(this->count(".block") == 1);

  this->undo();
  CHECK(this->model() == edited);
  CHECK(this->instance->presetName == name);
  CHECK(*this->instance->loadedModel == loaded);
  CHECK(this->text(this->get("#preset-button")) == "Init");

  // Значение по умолчанию для хоста — из пресета, а не из правки (D-061)
  CHECK(this->value(filter, "cutoff") == 700.0f);
  CHECK(loaded.findModule(filter)->parameters.at("cutoff") != 700.0f);

  this->redo();
  CHECK(this->count(".block") == 1);
  CHECK(this->instance->presetName == "Empty");

  // Обычный шаг имя не трогает: его мог поменять Save as уже после действия
  this->undo();
  this->instance->presetName = "Saved later";
  this->undo();
  CHECK(this->instance->presetName == "Saved later");
}

TEST_CASE_FIXTURE(UndoFixture, "Автоматизация хоста не становится шагом, загрузка состояния хостом очищает историю (D-123)") {
  this->openGenerator();

  const ModuleId filter = this->findModule("filter");
  const clap_id slot = *this->instance->slots.findSlot(filter, "cutoff");

  this->instance->slotInbox.post(slot, 0.25f);
  this->frame();
  this->apply(SetParameter{ filter, "res", 0.5f });
  CHECK(this->undoCount() == 1);

  // Значение от хоста не в шаге правки: отмена правки его не трогает
  this->undo();
  CHECK(this->knobPosition(filter, "cutoff") == doctest::Approx(0.25f));

  MemoryStream stream;
  const clap_ostream_t output = stream.output();

  REQUIRE(this->state()->save(this->plugin, &output));

  this->redo();
  this->apply(SetParameter{ filter, "res", 0.9f });
  REQUIRE(this->undoCount() > 0);

  const clap_istream_t input = stream.input();

  REQUIRE(this->state()->load(this->plugin, &input));
  this->frame();
  CHECK(this->undoCount() == 0);
  CHECK(this->instance->history.getRedoCount() == 0);
}

TEST_CASE_FIXTURE(UndoFixture, "Ctrl+Z не работает посреди перетаскивания и в поле ввода") {
  this->openGenerator();

  const ModuleId filter = this->findModule("filter");

  this->apply(SetParameter{ filter, "res", 0.5f });

  // Посреди движения ручки шаг ещё открыт
  const Rml::Vector2f knob = this->center(this->knob(filter, "cutoff"));

  this->moveMouse(knob);
  this->press();
  this->moveMouse(knob + Rml::Vector2f(0.0f, -20.0f));
  this->moveMouse(knob + Rml::Vector2f(0.0f, -30.0f));
  this->undo();
  CHECK(this->value(filter, "res") == 0.5f);
  this->release();
  CHECK(this->undoCount() == 2);

  // В поле ввода Ctrl+Z относится к тексту
  this->promptValue(this->knob(filter, "cutoff"));
  REQUIRE_FALSE(this->get("#prompt")->IsClassSet("hidden"));
  this->undo();
  CHECK(this->undoCount() == 2);
}

TEST_CASE_FIXTURE(UndoFixture, "Закрытое посреди перетаскивания окно не оставляет шаг открытым") {
  this->openGenerator();

  const ModuleId filter = this->findModule("filter");
  const Rml::Vector2f knob = this->center(this->knob(filter, "cutoff"));

  this->moveMouse(knob);
  this->press();
  this->moveMouse(knob + Rml::Vector2f(0.0f, -20.0f));
  this->moveMouse(knob + Rml::Vector2f(0.0f, -30.0f));
  REQUIRE(this->instance->stepDepth == 1);

  this->view.reset();
  CHECK(this->instance->stepDepth == 0);
  CHECK(my_plug_undo(this->instance));
}

TEST_CASE_FIXTURE(UndoFixture, "Загрузка состояния прерывает жест до смены слотов даже при прежней схеме") {
  this->openGenerator();

  const ModuleId filter = this->findModule("filter");
  const auto slot = *this->instance->slots.findSlot(filter, "cutoff");
  const auto other = *this->instance->slots.findSlot(filter, "res");
  const float before = this->value(filter, "cutoff");
  const auto start = this->center(this->knob(filter, "cutoff"));
  MemoryStream stream;
  clap_id loadedSlot = slot;

  SUBCASE("Прежние слоты") {
    auto output = stream.output();

    REQUIRE(this->state()->save(this->plugin, &output));
  }

  SUBCASE("Cutoff и Resonance поменялись слотами") {
    auto bindings = this->instance->slots.getPoolBindings();
    SlotTable slots;

    std::swap(bindings.at(slot), bindings.at(other));
    loadedSlot = other;

    for (const auto& [id, binding] : bindings) {
      REQUIRE(slots.restore(id, binding));
    }

    slots.sync(this->model());
    stream.text = saveSession(this->model(), slots, "");
  }

  this->drainHostEvents();
  this->moveMouse(start);
  this->press();
  this->moveMouse(start + Rml::Vector2f(0.0f, -30.0f));
  this->moveMouse(start + Rml::Vector2f(0.0f, -50.0f));
  REQUIRE(this->value(filter, "cutoff") != before);

  const auto started = this->drainHostEvents();

  REQUIRE(started.size() == 2);
  REQUIRE(started[0].type == CLAP_EVENT_PARAM_GESTURE_BEGIN);
  REQUIRE(started[0].slot == slot);

  auto input = stream.input();

  REQUIRE(this->state()->load(this->plugin, &input));
  CHECK(this->instance->stepDepth == 0);
  CHECK(this->instance->slots.findSlot(filter, "cutoff") == loadedSlot);

  const auto ended = this->drainHostEvents();

  REQUIRE(ended.size() == 1);
  CHECK(ended[0].type == CLAP_EVENT_PARAM_GESTURE_END);
  CHECK(ended[0].slot == slot);

  this->frame();
  REQUIRE(this->value(filter, "cutoff") == before);
  this->moveMouse(start + Rml::Vector2f(0.0f, -51.0f));
  this->release();

  CHECK(this->value(filter, "cutoff") == before);
  CHECK(this->drainHostEvents().empty());
  CHECK(this->undoCount() == 0);
  CHECK_FALSE(my_plug_redo(this->instance));

  this->dragTo(start, start + Rml::Vector2f(0.0f, -20.0f));
  CHECK(this->value(filter, "cutoff") > before);
  CHECK(this->undoCount() == 1);

  const auto next = this->drainHostEvents();

  REQUIRE(next.size() == 3);
  CHECK(next.front().type == CLAP_EVENT_PARAM_GESTURE_BEGIN);
  CHECK(next.back().type == CLAP_EVENT_PARAM_GESTURE_END);
  for (const SentEvent& event : next) {
    CHECK(event.slot == loadedSlot);
  }
}
