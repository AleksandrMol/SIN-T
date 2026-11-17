#include <doctest/doctest.h>

#include "../engine/undoHistory/undoHistory.h"
#include "./modelFixture.h"

namespace {
  /**
   * Модели, различимые по значению cutoff: так видно, какое состояние вернулось
   */
  struct HistoryFixture : Fixture {
    ModuleId filter = 0;

    HistoryFixture() {
      this->filter = this->add("test.filter");
    }

    UndoState state(float cutoff) {
      REQUIRE(this->model->apply(SetParameter{ this->filter, "cutoff", cutoff }).has_value());

      return { .model = *this->model, .loadedModel = std::nullopt, .presetName = {} };
    }

    float cutoff(const UndoState& state) const {
      return state.model.findModule(this->filter)->parameters.at("cutoff");
    }
  };
}

TEST_CASE_FIXTURE(HistoryFixture, "Отмена возвращает прошлые состояния по очереди, возврат идёт обратно (D-122)") {
  UndoHistory history(10);

  history.push(this->state(100.0f), false);
  history.push(this->state(200.0f), false);

  auto step = history.undo(this->state(300.0f));

  REQUIRE(step);
  CHECK(this->cutoff(step->state) == 200.0f);

  step = history.undo(step->state);
  REQUIRE(step);
  CHECK(this->cutoff(step->state) == 100.0f);
  CHECK_FALSE(history.undo(step->state));

  step = history.redo(step->state);
  REQUIRE(step);
  CHECK(this->cutoff(step->state) == 200.0f);

  step = history.redo(step->state);
  REQUIRE(step);
  CHECK(this->cutoff(step->state) == 300.0f);
  CHECK_FALSE(history.redo(step->state));
}

TEST_CASE_FIXTURE(HistoryFixture, "Новое действие после отмены стирает возврат") {
  UndoHistory history(10);

  history.push(this->state(100.0f), false);
  REQUIRE(history.undo(this->state(200.0f)));
  CHECK(history.getRedoCount() == 1);

  history.push(this->state(100.0f), false);
  CHECK(history.getRedoCount() == 0);
  CHECK(history.getUndoCount() == 1);
}

TEST_CASE_FIXTURE(HistoryFixture, "История помнит не больше заданного числа шагов, старые уходят первыми") {
  UndoHistory history(3);

  for (const float cutoff : { 100.0f, 200.0f, 300.0f, 400.0f }) {
    history.push(this->state(cutoff), false);
  }

  CHECK(history.getUndoCount() == 3);

  auto step = history.undo(this->state(500.0f));

  step = history.undo(step->state);
  step = history.undo(step->state);
  REQUIRE(step);
  CHECK(this->cutoff(step->state) == 200.0f);
  CHECK_FALSE(history.undo(step->state));
}

TEST_CASE_FIXTURE(HistoryFixture, "Шаг загрузки пресета хранит пресет и в обе стороны идёт затуханием (D-123)") {
  UndoHistory history(10);
  UndoState before = this->state(100.0f);

  before.loadedModel = before.model;
  before.presetName = "Bass";
  history.push(before, true);

  UndoState plain = this->state(150.0f);

  plain.loadedModel = plain.model;
  plain.presetName = "Lead";
  history.push(plain, false);

  // Обычный шаг пресет не хранит: он не меняется, а копия модели стоит памяти
  auto step = history.undo(this->state(200.0f));

  REQUIRE(step);
  CHECK_FALSE(step->isReplacement);
  CHECK_FALSE(step->state.loadedModel);
  CHECK(step->state.presetName.empty());

  UndoState current = step->state;

  current.loadedModel = current.model;
  current.presetName = "Lead";
  step = history.undo(current);
  REQUIRE(step);
  CHECK(step->isReplacement);
  CHECK(step->state.presetName == "Bass");
  CHECK(step->state.loadedModel);

  // Возврат загрузки тоже затуханием и с пресетом, который был до отмены
  step = history.redo(step->state);
  REQUIRE(step);
  CHECK(step->isReplacement);
  CHECK(step->state.presetName == "Lead");
}

TEST_CASE_FIXTURE(HistoryFixture, "Счётчик ID не уходит назад: ID отменённого модуля не достаётся новому (D-036)") {
  const SynthModel before = *this->model;
  const ModuleId added = this->add("test.osc");
  SynthModel restored = before;

  restored.raiseNextId(this->model->getNextId());
  CHECK(restored.getNextId() == added + 1);

  // Вниз счётчик не идёт
  restored.raiseNextId(1);
  CHECK(restored.getNextId() == added + 1);

  this->storage = restored;
  this->model = &*this->storage;
  CHECK(this->add("test.osc") != added);
}
