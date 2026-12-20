#include <algorithm>
#include <numeric>
#include <string>
#include <vector>

#include <nlohmann/json.hpp>

#include "../engine/preset/preset.h"
#include "../engine/sessionState/sessionState.h"
#include "../engine/slotTable/slotInbox.h"
#include "../engine/slotTable/slotOutbox.h"
#include "../engine/slotTable/slotTable.h"
#include "./modelFixture.h"

namespace {
  /**
   * Первый слот пула
   */
  constexpr uint32_t FIRST_POOL_SLOT = MACRO_COUNT;

  uint32_t countBound(const SlotTable& table) {
    uint32_t count = 0;

    for (uint32_t slot = 0; slot < SLOT_COUNT; slot++) {
      count += table.find(slot) ? 1 : 0;
    }

    return count;
  }

  struct SlotFixture : Fixture {
    SlotTable table;

    void sync() {
      this->table.sync(*this->model);
    }

    /**
     * Номер слота параметра или SLOT_COUNT, если параметр не экспортирован
     */
    uint32_t findSlot(ModuleId module, const std::string& parameter) const {
      const auto& descriptors = this->model->findModule(module)->descriptor->parameters;
      const auto index = (uint32_t)(std::ranges::find_if(descriptors, [&parameter](const ParameterDescriptor& descriptor) {
        return descriptor.key == parameter;
      }) - descriptors.begin());

      for (uint32_t slot = 0; slot < SLOT_COUNT; slot++) {
        const SlotInfo* info = this->table.find(slot);

        if (info && info->target.module == module && info->target.parameter == index) {
          return slot;
        }
      }

      return SLOT_COUNT;
    }
  };
}

TEST_CASE("Список хоста постоянный: 8 макросов и пул из 1024 слотов (D-011)") {
  // Числа менять нельзя: от них зависят проекты пользователей
  CHECK(MACRO_COUNT == 8);
  CHECK(POOL_SLOT_COUNT == 1024);
  CHECK(SLOT_COUNT == 1032);
}

TEST_CASE_FIXTURE(SlotFixture, "Макросы занимают первые слоты всегда, даже без модулей") {
  this->sync();

  CHECK(countBound(this->table) == MACRO_COUNT);

  for (uint32_t slot = 0; slot < MACRO_COUNT; slot++) {
    const SlotInfo* info = this->table.find(slot);

    REQUIRE(info != nullptr);
    CHECK(info->target.module == MACROS_MODULE_ID);
    CHECK(info->target.parameter == slot);
    CHECK(info->name == "Macro " + std::to_string(slot + 1));
    CHECK(info->path == "Macros");
  }
}

TEST_CASE_FIXTURE(SlotFixture, "Параметр занимает слот при создании модуля и освобождает при удалении (D-011)") {
  const ModuleId filter = this->add("test.filter");

  this->sync();

  CHECK(this->findSlot(filter, "cutoff") == FIRST_POOL_SLOT);
  CHECK(this->findSlot(filter, "drive") == FIRST_POOL_SLOT + 1);

  const SlotTable before = this->table;

  REQUIRE(this->model->apply(RemoveModule{ filter }).has_value());
  this->sync();

  CHECK(this->table.find(FIRST_POOL_SLOT) == nullptr);
  CHECK(this->table.find(FIRST_POOL_SLOT + 1) == nullptr);
  CHECK(this->table.findReplaced(before) == std::vector<uint32_t>{ FIRST_POOL_SLOT, FIRST_POOL_SLOT + 1 });
}

TEST_CASE_FIXTURE(SlotFixture, "Занятые слоты не меняются при добавлении и удалении других модулей") {
  const ModuleId first = this->add("test.filter");
  const ModuleId second = this->add("test.filter");

  this->sync();

  const uint32_t kept = this->findSlot(second, "cutoff");

  REQUIRE(this->model->apply(RemoveModule{ first }).has_value());
  this->sync();
  this->add("test.lfo");
  this->sync();

  CHECK(this->findSlot(second, "cutoff") == kept);
}

TEST_CASE_FIXTURE(SlotFixture, "Освобождённый слот не выдаётся сразу: новый параметр идёт дальше по кольцу (D-087)") {
  const ModuleId first = this->add("test.filter");

  this->add("test.filter");
  this->sync();

  REQUIRE(this->model->apply(RemoveModule{ first }).has_value());
  this->sync();

  const ModuleId lfo = this->add("test.lfo");

  this->sync();

  CHECK(this->findSlot(lfo, "rate") == FIRST_POOL_SLOT + 4);
  CHECK(this->table.find(FIRST_POOL_SLOT) == nullptr);
  CHECK(this->table.find(FIRST_POOL_SLOT + 1) == nullptr);
}

TEST_CASE_FIXTURE(SlotFixture, "Номер возвращается только после полного круга по пулу (D-087)") {
  std::vector<uint32_t> issued;

  // По два параметра за раз: 512 модулей проходят пул ровно один раз
  for (uint32_t index = 0; index < POOL_SLOT_COUNT / 2; index++) {
    const ModuleId filter = this->add("test.filter");

    this->sync();
    issued.push_back(this->findSlot(filter, "cutoff"));
    issued.push_back(this->findSlot(filter, "drive"));

    REQUIRE(this->model->apply(RemoveModule{ filter }).has_value());
    this->sync();
  }

  std::vector<uint32_t> expected(POOL_SLOT_COUNT);

  std::ranges::iota(expected, FIRST_POOL_SLOT);
  CHECK(issued == expected);

  const ModuleId filter = this->add("test.filter");

  this->sync();

  CHECK(this->findSlot(filter, "cutoff") == FIRST_POOL_SLOT);
}

TEST_CASE_FIXTURE(SlotFixture, "Кольцо переходит через конец пула и пропускает занятые слоты (D-087)") {
  const ModuleId kept = this->add("test.filter");

  this->sync();

  REQUIRE(this->findSlot(kept, "cutoff") == FIRST_POOL_SLOT);
  REQUIRE(this->findSlot(kept, "drive") == FIRST_POOL_SLOT + 1);
  REQUIRE(this->table.restoreNextSlot(SLOT_COUNT - 1));

  const ModuleId filter = this->add("test.filter");

  this->sync();

  CHECK(this->findSlot(filter, "cutoff") == SLOT_COUNT - 1);
  CHECK(this->findSlot(filter, "drive") == FIRST_POOL_SLOT + 2);
  CHECK(this->table.getNextSlot() == FIRST_POOL_SLOT + 3);
}

TEST_CASE_FIXTURE(SlotFixture, "Заполненный пул не сдвигает счётчик: следующая выдача идёт с того же места (D-087)") {
  std::vector<ModuleId> filters;

  for (uint32_t index = 0; index < POOL_SLOT_COUNT / 2 + 1; index++) {
    filters.push_back(this->add("test.filter"));
  }

  REQUIRE(this->table.restoreNextSlot(FIRST_POOL_SLOT + 100));
  this->sync();

  CHECK(this->table.getNextSlot() == FIRST_POOL_SLOT + 100);
  CHECK(countBound(this->table) == SLOT_COUNT);

  const uint32_t freed = this->findSlot(filters[60], "cutoff");

  REQUIRE(this->model->apply(RemoveModule{ filters[60] }).has_value());
  this->sync();

  // Весь пул занят, поэтому остаётся только что освобождённый номер, хоть он и не прошёл круг
  CHECK(this->findSlot(filters.back(), "cutoff") == freed);
}

TEST_CASE_FIXTURE(SlotFixture, "Единственный свободный слот находится, даже если он прямо позади счётчика (D-087)") {
  const ModuleId first = this->add("test.lfo");

  for (uint32_t index = 1; index < POOL_SLOT_COUNT; index++) {
    this->add("test.lfo");
  }

  const ModuleId extra = this->add("test.lfo");

  this->sync();

  REQUIRE(this->findSlot(extra, "rate") == SLOT_COUNT);

  const uint32_t freed = this->findSlot(first, "rate");

  REQUIRE(this->model->apply(RemoveModule{ first }).has_value());
  REQUIRE(this->table.restoreNextSlot(freed + 1));
  this->sync();

  CHECK(this->findSlot(extra, "rate") == freed);
}

TEST_CASE_FIXTURE(SlotFixture, "Параметры без слота работают, но не экспортируются, и получают освободившийся слот (D-011)") {
  std::vector<ModuleId> filters;

  // По два параметра у каждого: два последних параметра слота не получат
  for (uint32_t index = 0; index < POOL_SLOT_COUNT / 2 + 1; index++) {
    filters.push_back(this->add("test.filter"));
  }

  this->sync();

  const ModuleId last = filters.back();

  CHECK(countBound(this->table) == SLOT_COUNT);
  CHECK(this->findSlot(last, "cutoff") == SLOT_COUNT);

  REQUIRE(this->model->apply(RemoveModule{ filters.front() }).has_value());
  this->sync();

  CHECK(this->findSlot(last, "cutoff") == FIRST_POOL_SLOT);
  CHECK(this->findSlot(last, "drive") == FIRST_POOL_SLOT + 1);
}

TEST_CASE_FIXTURE(SlotFixture, "Имена показывают модуль и генератор: Reaper видит только имя (D-057)") {
  const ModuleId generator = this->add("generator");
  const ModuleId first = this->add("test.filter", generator);
  const ModuleId second = this->add("test.filter", generator);
  const ModuleId lfo = this->add("test.lfo");

  const ModuleId otherGenerator = this->add("generator");
  const ModuleId otherFilter = this->add("test.filter", otherGenerator);

  this->sync();

  const auto info = [this](ModuleId module, const std::string& parameter) {
    const SlotInfo* found = this->table.find(this->findSlot(module, parameter));

    REQUIRE(found != nullptr);

    return std::pair(found->name, found->path);
  };

  CHECK(info(generator, "polyphony") == std::pair<std::string, std::string>("G1 Polyphony", "Generator 1"));
  CHECK(info(first, "cutoff") == std::pair<std::string, std::string>("G1 Test filter 1 Cutoff", "Generator 1/Test filter 1"));
  CHECK(info(second, "cutoff") == std::pair<std::string, std::string>("G1 Test filter 2 Cutoff", "Generator 1/Test filter 2"));
  CHECK(info(otherFilter, "cutoff") == std::pair<std::string, std::string>("G2 Test filter 1 Cutoff", "Generator 2/Test filter 1"));
  CHECK(info(lfo, "rate") == std::pair<std::string, std::string>("Test LFO 1 Rate", "Test LFO 1"));
}

TEST_CASE_FIXTURE(SlotFixture, "Нумерация сдвигается за удалённым модулем, слот остаётся") {
  const ModuleId first = this->add("test.filter");
  const ModuleId second = this->add("test.filter");

  this->sync();

  const uint32_t slot = this->findSlot(second, "cutoff");
  const SlotTable before = this->table;

  REQUIRE(this->model->apply(RemoveModule{ first }).has_value());
  this->sync();

  REQUIRE(this->table.find(slot) != nullptr);
  CHECK(this->table.find(slot)->name == "Test filter 1 Cutoff");
  CHECK_FALSE(std::ranges::contains(this->table.findReplaced(before), slot));
}

TEST_CASE_FIXTURE(SlotFixture, "Адреса слотов идут в порядке описания") {
  const ModuleId generator = this->add("generator");

  this->sync();

  const std::vector<SlotTarget> targets = this->table.getTargets();

  REQUIRE(targets.size() == SLOT_COUNT);
  CHECK(targets[0] == SlotTarget{ MACROS_MODULE_ID, 0 });
  CHECK(targets[FIRST_POOL_SLOT] == SlotTarget{ generator, 0 });
  CHECK(targets[FIRST_POOL_SLOT + 1] == SlotTarget{ generator, 1 });
  CHECK(targets[FIRST_POOL_SLOT + 2].parameter == NO_PARAMETER);
}

TEST_CASE_FIXTURE(SlotFixture, "Модуль другого типа под тем же ID получает слот заново") {
  const ModuleId filter = this->add("test.filter");

  this->sync();

  // Как при смене пресета: таблица та же, в модели под этим ID другой модуль
  SlotTable restored;

  REQUIRE(restored.restore(FIRST_POOL_SLOT + 10, { filter, "test.lfo", "cutoff" }));
  restored.sync(*this->model);

  CHECK(restored.find(FIRST_POOL_SLOT + 10) == nullptr);
  CHECK(restored.find(FIRST_POOL_SLOT) != nullptr);
}

TEST_CASE_FIXTURE(SlotFixture, "Сохранённая таблица принимает только свободные слоты пула") {
  const ModuleId filter = this->add("test.filter");
  SlotTable restored;

  CHECK_FALSE(restored.restore(0, { filter, "test.filter", "cutoff" }));
  CHECK_FALSE(restored.restore(MACRO_COUNT - 1, { filter, "test.filter", "cutoff" }));
  CHECK_FALSE(restored.restore(SLOT_COUNT, { filter, "test.filter", "cutoff" }));
  CHECK(restored.restore(SLOT_COUNT - 1, { filter, "test.filter", "cutoff" }));
  CHECK_FALSE(restored.restore(SLOT_COUNT - 1, { filter, "test.filter", "drive" }));
}

TEST_CASE_FIXTURE(SlotFixture, "Параметр с двумя слотами в испорченном состоянии оставляет первый") {
  const ModuleId filter = this->add("test.filter");
  SlotTable restored;

  REQUIRE(restored.restore(FIRST_POOL_SLOT + 5, { filter, "test.filter", "cutoff" }));
  REQUIRE(restored.restore(FIRST_POOL_SLOT + 6, { filter, "test.filter", "cutoff" }));

  restored.sync(*this->model);

  CHECK(restored.find(FIRST_POOL_SLOT + 5) != nullptr);
  CHECK(restored.find(FIRST_POOL_SLOT + 6) == nullptr);

  // Иначе лишняя запись заняла бы слот навсегда и ушла в следующее сохранение
  CHECK(restored.getPoolBindings().size() == 2);
}

TEST_CASE_FIXTURE(SlotFixture, "Заглушка не получает новых слотов даже для параметра с маршрутом (D-160)") {
  const std::string text = R"({
    "version": 1, "nextModuleId": 5,
    "modules": [
      { "id": 1, "type": "output", "typeVersion": 1 },
      { "id": 2, "type": "unknown.module", "typeVersion": 1, "parameters": { "x": 1 } }
    ],
    "connections": [], "routes": [
      { "source": { "module": 2, "output": "out" }, "target": { "module": 2, "parameter": "x" }, "depth": 0.5 }
    ]
  })";

  const auto loaded = loadModel(&this->registry, text);

  REQUIRE_MESSAGE(loaded.has_value(), loaded.error());

  this->table.sync(*loaded);

  CHECK(countBound(this->table) == MACRO_COUNT);
  CHECK(this->table.getPoolBindings().empty());
}

TEST_CASE_FIXTURE(SlotFixture, "После пересохранения без фильтра его автоматизация возвращается на прежние слоты (D-160)") {
  const ModuleId filter = this->add("test.filter");
  REQUIRE(this->table.restoreNextSlot(FIRST_POOL_SLOT + 40));
  this->sync();

  ModuleRegistry reduced;
  REQUIRE(addBuiltinModules(reduced).has_value());
  const auto missing = loadSession(&reduced, saveSession(*this->model, this->table, "Filter"));

  REQUIRE(missing.has_value());
  REQUIRE(missing->model.findModule(filter) != nullptr);
  REQUIRE(missing->model.findModule(filter)->isStub());
  const uint32_t cutoff = this->findSlot(filter, "cutoff");
  REQUIRE(cutoff < SLOT_COUNT);
  CHECK(missing->slots.find(cutoff) == nullptr);
  CHECK_FALSE(missing->slots.findSlot(filter, "cutoff").has_value());
  CHECK(missing->slots.getTargets()[cutoff].parameter == NO_PARAMETER);
  CHECK(missing->slots.getPoolBindings() == this->table.getPoolBindings());
  CHECK(missing->slots.findReplaced(this->table).empty());

  const auto restored = loadSession(&this->registry, saveSession(missing->model, missing->slots, missing->presetName));

  REQUIRE(restored.has_value());
  CHECK(restored->model == *this->model);
  CHECK(restored->slots == this->table);
}

TEST_CASE_FIXTURE(SlotFixture, "При полном пуле новый параметр ждёт удаления заглушки (D-160)") {
  const ModuleId osc = this->add("test.osc");
  this->sync();

  ModuleRegistry reduced;
  REQUIRE(addBuiltinModules(reduced).has_value());
  REQUIRE(reduced.add(&TEST_LFO).has_value());
  auto state = loadSession(&reduced, saveSession(*this->model, this->table, ""));

  REQUIRE(state.has_value());
  for (uint32_t index = 1; index < POOL_SLOT_COUNT; ++index) {
    REQUIRE(state->model.apply(AddModule{ "test.lfo" }).has_value());
  }

  state->slots.sync(state->model);
  const auto waiting = state->model.apply(AddModule{ "test.lfo" });
  REQUIRE(waiting.has_value());
  state->slots.sync(state->model);
  CHECK_FALSE(state->slots.findSlot(**waiting, "rate").has_value());
  CHECK(state->slots.getNextSlot() == FIRST_POOL_SLOT);

  const SlotTable before = state->slots;
  REQUIRE(state->model.apply(RemoveModule{ osc }).has_value());
  state->slots.sync(state->model);
  CHECK(state->slots.findSlot(**waiting, "rate") == FIRST_POOL_SLOT);
  CHECK(state->slots.findReplaced(before) == std::vector<uint32_t>{ FIRST_POOL_SLOT });
}

TEST_CASE_FIXTURE(SlotFixture, "Состояние проекта: таблица и имя пресета возвращаются, пресет читается как состояние (D-020)") {
  const ModuleId first = this->add("test.filter");
  const ModuleId second = this->add("test.filter");

  this->sync();
  REQUIRE(this->model->apply(RemoveModule{ first }).has_value());
  this->sync();

  const auto loaded = loadSession(&this->registry, saveSession(*this->model, this->table, "Мой пресет"));

  REQUIRE_MESSAGE(loaded.has_value(), loaded.error());
  CHECK(loaded->model == *this->model);
  CHECK(loaded->slots == this->table);
  CHECK(loaded->presetName == "Мой пресет");
  CHECK(this->findSlot(second, "cutoff") == FIRST_POOL_SLOT + 2);

  // Старый проект и файл пресета: раздела нет, слоты выдаются заново
  const auto fresh = loadSession(&this->registry, saveModel(*this->model));

  REQUIRE_MESSAGE(fresh.has_value(), fresh.error());
  CHECK(fresh->model == *this->model);
  CHECK(fresh->presetName.empty());
  CHECK(fresh->slots.find(FIRST_POOL_SLOT) != nullptr);
  CHECK(fresh->slots.getPoolBindings().size() == 2);

  // Состояние читается и как обычный пресет
  const auto asPreset = loadModel(&this->registry, saveSession(*this->model, this->table, ""));

  REQUIRE_MESSAGE(asPreset.has_value(), asPreset.error());
  CHECK(*asPreset == *this->model);
}

TEST_CASE_FIXTURE(SlotFixture, "Счётчик выдачи переживает сохранение: освобождённый слот не вернётся после переоткрытия (D-087)") {
  const ModuleId filter = this->add("test.filter");

  this->sync();
  REQUIRE(this->model->apply(RemoveModule{ filter }).has_value());
  this->sync();

  auto loaded = loadSession(&this->registry, saveSession(*this->model, this->table, ""));

  REQUIRE_MESSAGE(loaded.has_value(), loaded.error());
  CHECK(loaded->slots.getNextSlot() == FIRST_POOL_SLOT + 2);

  const auto lfo = loaded->model.apply(AddModule{ "test.lfo" });

  REQUIRE(lfo.has_value());
  loaded->slots.sync(loaded->model);

  CHECK(loaded->slots.findSlot(**lfo, "rate") == FIRST_POOL_SLOT + 2);
}

TEST_CASE_FIXTURE(SlotFixture, "Проект без счётчика: выдача идёт за последним слотом из файла (D-087)") {
  const ModuleId filter = this->add("test.filter");

  this->sync();

  nlohmann::json file = nlohmann::json::parse(saveSession(*this->model, this->table, ""));

  file["session"].erase("nextSlot");

  const auto load = [this, &file] {
    const auto loaded = loadSession(&this->registry, file.dump());

    REQUIRE_MESSAGE(loaded.has_value(), loaded.error());

    return *loaded;
  };

  SUBCASE("Последний слот занят параметром модели") {
    const SessionState loaded = load();

    CHECK(loaded.slots.getNextSlot() == FIRST_POOL_SLOT + 2);
    CHECK(loaded.slots.findSlot(filter, "cutoff") == FIRST_POOL_SLOT);
  }

  SUBCASE("Запись без модуля тоже считается: её огибающая могла остаться в проекте") {
    file["session"]["slots"].push_back({ { "slot", 300 }, { "module", 999 }, { "type", "test.filter" }, { "parameter", "cutoff" } });

    const SessionState loaded = load();

    CHECK(loaded.slots.getPoolBindings().size() == 2);
    CHECK(loaded.slots.getNextSlot() == 301);
  }

  SUBCASE("За последним слотом пула выдача идёт с начала") {
    file["session"]["slots"].push_back({ { "slot", SLOT_COUNT - 1 }, { "module", 999 }, { "type", "test.filter" }, { "parameter", "cutoff" } });

    CHECK(load().slots.getNextSlot() == FIRST_POOL_SLOT);
  }
}

TEST_CASE("Счётчик выдачи принимает только номера пула (D-087)") {
  SlotTable table;

  CHECK_FALSE(table.restoreNextSlot(MACRO_COUNT - 1));
  CHECK_FALSE(table.restoreNextSlot(SLOT_COUNT));
  CHECK(table.getNextSlot() == FIRST_POOL_SLOT);

  CHECK(table.restoreNextSlot(MACRO_COUNT));
  CHECK(table.restoreNextSlot(SLOT_COUNT - 1));
  CHECK(table.getNextSlot() == SLOT_COUNT - 1);
}

TEST_CASE_FIXTURE(SlotFixture, "Испорченный раздел session отклоняется целиком") {
  this->add("test.filter");
  this->sync();

  const std::string valid = saveSession(*this->model, this->table, "name");
  const auto replaceAll = [&valid](const std::string& from, const std::string& to) {
    std::string text = valid;
    const size_t position = text.find(from);

    REQUIRE(position != std::string::npos);

    return text.replace(position, from.size(), to);
  };

  CHECK_FALSE(loadSession(&this->registry, replaceAll("\"presetName\": \"name\"", "\"presetName\": 5")).has_value());
  CHECK_FALSE(loadSession(&this->registry, replaceAll("\"slot\": 8", "\"slot\": 3")).has_value());
  CHECK_FALSE(loadSession(&this->registry, replaceAll("\"slot\": 8", "\"slot\": 5000")).has_value());
  CHECK_FALSE(loadSession(&this->registry, replaceAll("\"slot\": 8", "\"slot\": \"x\"")).has_value());
  CHECK_FALSE(loadSession(&this->registry, replaceAll("\"slots\": [", "\"other\": [")).has_value());
  CHECK_FALSE(loadSession(&this->registry, replaceAll("\"nextSlot\": 10", "\"nextSlot\": 3")).has_value());
  CHECK_FALSE(loadSession(&this->registry, replaceAll("\"nextSlot\": 10", "\"nextSlot\": 5000")).has_value());
  CHECK_FALSE(loadSession(&this->registry, replaceAll("\"nextSlot\": 10", "\"nextSlot\": \"x\"")).has_value());
}

TEST_CASE("Ящик значений отдаёт только последнее значение каждого слота (D-056)") {
  SlotInbox inbox;
  std::vector<std::pair<uint32_t, float>> received;
  const auto receive = [&received](uint32_t slot, float value) {
    received.emplace_back(slot, value);
  };

  CHECK_FALSE(inbox.takeRequest());
  inbox.drain(receive);
  CHECK(received.empty());

  inbox.post(5, 0.25f);
  inbox.post(5, 0.75f);
  inbox.post(SLOT_COUNT - 1, 0.5f);

  CHECK(inbox.takeRequest());
  CHECK_FALSE(inbox.takeRequest());

  inbox.drain(receive);

  CHECK(received == std::vector<std::pair<uint32_t, float>>{ { 5, 0.75f }, { SLOT_COUNT - 1, 0.5f } });

  received.clear();
  inbox.drain(receive);
  CHECK(received.empty());
}

TEST_CASE_FIXTURE(SlotFixture, "Слот находится по модулю и ключу параметра") {
  const ModuleId filter = this->add("test.filter");

  this->sync();

  const auto slot = this->table.findSlot(filter, "cutoff");

  REQUIRE(slot.has_value());
  CHECK(this->table.find(*slot)->descriptor->key == "cutoff");
  CHECK(this->table.find(*slot)->target.module == filter);
  CHECK(this->table.findSlot(MACROS_MODULE_ID, "macro1") == 0u);
  CHECK_FALSE(this->table.findSlot(filter, "нет такого").has_value());
  CHECK_FALSE(this->table.findSlot(999, "cutoff").has_value());
}

namespace {
  struct OutboxEvent {
    uint32_t slot;
    OUTBOX_EVENT type;
    float value;

    bool operator==(const OutboxEvent&) const = default;
  };

  std::vector<OutboxEvent> drainOutbox(SlotOutbox& outbox) {
    std::vector<OutboxEvent> events;

    outbox.drain([&events](uint32_t slot, OUTBOX_EVENT type, float value) {
      events.push_back({ slot, type, value });
      return true;
    });

    return events;
  }
}

TEST_CASE("SlotOutbox: движение ручки приходит по порядку, важно только последнее значение (D-067)") {
  SlotOutbox outbox;

  CHECK(drainOutbox(outbox).empty());

  outbox.post(5, 0.1f);
  outbox.beginGesture(5);
  outbox.post(5, 0.2f);
  outbox.post(5, 0.3f);
  outbox.endGesture(5);
  outbox.post(9, 0.7f);

  CHECK(drainOutbox(outbox) == std::vector<OutboxEvent>{
    { 5, OUTBOX_EVENT::GESTURE_BEGIN, 0.0f },
    { 5, OUTBOX_EVENT::VALUE, 0.3f },
    { 5, OUTBOX_EVENT::GESTURE_END, 0.0f },
    { 9, OUTBOX_EVENT::VALUE, 0.7f },
  });

  CHECK(drainOutbox(outbox).empty());
}

TEST_CASE("SlotOutbox: движение, начатое до отправки конца прошлого, не закрывается раньше времени (D-067)") {
  SlotOutbox outbox;

  outbox.beginGesture(5);
  CHECK(drainOutbox(outbox).size() == 1);

  outbox.endGesture(5);
  outbox.beginGesture(5);
  outbox.post(5, 0.4f);

  CHECK(drainOutbox(outbox) == std::vector<OutboxEvent>{ { 5, OUTBOX_EVENT::VALUE, 0.4f } });

  outbox.endGesture(5);

  CHECK(drainOutbox(outbox) == std::vector<OutboxEvent>{ { 5, OUTBOX_EVENT::GESTURE_END, 0.0f } });
}

TEST_CASE("SlotOutbox: замена состояния разделяет жесты даже при повторном использовании слота") {
  SlotOutbox outbox;

  outbox.beginGesture(5);
  REQUIRE(drainOutbox(outbox).size() == 1);
  outbox.post(5, 0.1f);
  outbox.endGesture(5);
  outbox.post(9, 0.2f);
  outbox.reset();
  outbox.reset();
  outbox.beginGesture(5);
  outbox.post(5, 0.8f);
  outbox.endGesture(5);

  CHECK(drainOutbox(outbox) == std::vector<OutboxEvent>{
    { 5, OUTBOX_EVENT::GESTURE_END, 0.0f },
    { 5, OUTBOX_EVENT::GESTURE_BEGIN, 0.0f },
    { 5, OUTBOX_EVENT::VALUE, 0.8f },
    { 5, OUTBOX_EVENT::GESTURE_END, 0.0f },
  });
}

TEST_CASE("SlotOutbox: замена во время отправки начала жеста отменяет прежнее значение") {
  for (const bool accepted : { false, true }) {
    SlotOutbox outbox;
    std::vector<OutboxEvent> events;

    outbox.beginGesture(5);
    outbox.post(5, 0.1f);
    outbox.drain([&](uint32_t slot, OUTBOX_EVENT type, float value) {
      events.push_back({ slot, type, value });
      if (type == OUTBOX_EVENT::GESTURE_BEGIN) {
        outbox.reset();
        outbox.post(5, 0.8f);
      }

      return accepted;
    });

    CHECK(events == std::vector<OutboxEvent>{ { 5, OUTBOX_EVENT::GESTURE_BEGIN, 0.0f } });

    std::vector<OutboxEvent> expected;

    if (accepted) {
      expected.push_back({ 5, OUTBOX_EVENT::GESTURE_END, 0.0f });
    }

    expected.push_back({ 5, OUTBOX_EVENT::VALUE, 0.8f });
    CHECK(drainOutbox(outbox) == expected);
  }
}

TEST_CASE("SlotOutbox: повторная замена при отправке конца отменяет ещё не начатый жест") {
  SlotOutbox outbox;
  std::vector<OutboxEvent> events;

  outbox.beginGesture(5);
  REQUIRE(drainOutbox(outbox).size() == 1);
  outbox.reset();
  outbox.beginGesture(5);
  outbox.drain([&](uint32_t slot, OUTBOX_EVENT type, float value) {
    events.push_back({ slot, type, value });
    if (type == OUTBOX_EVENT::GESTURE_END) {
      outbox.reset();
    }

    return true;
  });

  CHECK(events == std::vector<OutboxEvent>{ { 5, OUTBOX_EVENT::GESTURE_END, 0.0f } });
  CHECK(drainOutbox(outbox).empty());
}
