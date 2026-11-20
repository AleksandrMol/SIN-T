#include <doctest/doctest.h>

#include <algorithm>
#include <set>
#include <string>

#include <nlohmann/json.hpp>

#include "../engine/preset/preset.h"
#include "../engine/presetMigration/presetMigration.h"
#include "./modelFixture.h"

namespace {
  using json = nlohmann::json;

  const ModSource MACRO_1 = { MACROS_MODULE_ID, "macro1" };

  /**
   * Главный граф: lfo модулирует filter, макрос тоже, filter -> output.
   * Генератор: osc -> localFilter -> выход голоса, localLfo модулирует localFilter
   */
  struct PasteFixture : Fixture {
    ModuleId generator = 0;
    ModuleId osc = 0;
    ModuleId localFilter = 0;
    ModuleId localLfo = 0;
    ModuleId filter = 0;
    ModuleId lfo = 0;

    PasteFixture() {
      this->generator = this->add("generator");
      this->osc = this->add("test.osc", this->generator);
      this->localFilter = this->add("test.filter", this->generator);
      this->localLfo = this->add("test.lfo", this->generator);
      this->filter = this->add("test.filter");
      this->lfo = this->add("test.lfo");

      for (const Command& command : std::initializer_list<Command>{
        wire(this->osc, this->localFilter),
        wire(this->localFilter, this->getVoiceOutput(this->generator)),
        wire(this->generator, this->filter),
        wire(this->filter, this->model->getOutputId()),
        SetParameter{ this->filter, "cutoff", 1200.0f },
        SetModulePosition{ this->filter, { 100.0f, 50.0f } },
        SetModuleEnabled{ this->filter, false },
        AddRoute{ route(this->lfo, this->filter, "cutoff", -0.7f) },
        AddRoute{ { MACRO_1, { this->filter, "cutoff" }, 0.3f } },
        AddRoute{ route(this->localLfo, this->localFilter, "cutoff", 0.25f) },
      }) {
        REQUIRE(this->model->apply(command).has_value());
      }
    }

    /**
     * Вставка, которая должна пройти. Возвращает первый новый ID
     */
    ModuleId paste(const ModelFragment& fragment, std::optional<ModuleId> owner = std::nullopt) {
      const CommandResult result = this->model->apply(PasteModules{ fragment, owner });

      REQUIRE_MESSAGE(result.has_value(), (result ? "" : result.error()));
      REQUIRE(result->has_value());

      return **result;
    }

    bool hasRoute(const ModSource& source, ModuleId target, const std::string& parameter) const {
      return std::ranges::any_of(this->model->getRoutes(), [&](const ModRoute& route) {
        return route.source == source && route.target == ModTarget{ target, parameter };
      });
    }

    bool hasWire(ModuleId from, ModuleId to) const {
      return std::ranges::any_of(this->model->getConnections(), [&](const Connection& connection) {
        return connection.fromModule == from && connection.toModule == to;
      });
    }

    size_t countRoutesTo(ModuleId target) const {
      return (size_t)std::ranges::count_if(this->model->getRoutes(), [&](const ModRoute& route) {
        return route.target.module == target;
      });
    }
  };
}

TEST_CASE_FIXTURE(PasteFixture, "Копия модуля со значениями и входящей модуляцией, без проводов наружу (D-126)") {
  const ModuleId copy = this->paste(copyFragment(*this->model, { this->filter }));
  const ModuleInstance* pasted = this->model->findModule(copy);

  REQUIRE(pasted != nullptr);
  CHECK(copy != this->filter);
  CHECK(pasted->descriptor == &TEST_FILTER);
  CHECK_FALSE(pasted->owner.has_value());
  CHECK(pasted->parameters.at("cutoff") == 1200.0f);
  CHECK_FALSE(pasted->enabled);
  CHECK(pasted->position == ModulePosition{ 100.0f, 50.0f });

  // Модуляция извне сохраняется: от макроса и от невыделенного LFO той же модели
  CHECK(this->hasRoute(MACRO_1, copy, "cutoff"));
  CHECK(this->hasRoute({ this->lfo, "out" }, copy, "cutoff"));

  // Провода к невыделенным модулям не копируются: копия не меняет звук схемы
  CHECK_FALSE(this->hasWire(this->generator, copy));
  CHECK_FALSE(this->hasWire(copy, this->model->getOutputId()));
}

TEST_CASE_FIXTURE(PasteFixture, "Модуляция из копии наружу не копируется (D-126)") {
  const ModuleId copy = this->paste(copyFragment(*this->model, { this->lfo }));

  CHECK(this->countRoutesTo(this->filter) == 2);
  CHECK_FALSE(std::ranges::any_of(this->model->getRoutes(), [copy](const ModRoute& route) {
    return route.source.module == copy;
  }));
}

TEST_CASE_FIXTURE(PasteFixture, "Провода и маршруты между скопированными модулями ведут к копиям") {
  const ModuleId first = this->paste(copyFragment(*this->model, { this->filter, this->lfo }));

  // Новые ID идут подряд в порядке фрагмента: модули выделения по возрастанию ID
  const ModuleId newFilter = first;
  const ModuleId newLfo = first + 1;

  CHECK(this->model->findModule(newFilter)->descriptor == &TEST_FILTER);
  CHECK(this->model->findModule(newLfo)->descriptor == &TEST_LFO);
  CHECK(this->hasRoute({ newLfo, "out" }, newFilter, "cutoff"));
  CHECK_FALSE(this->hasRoute({ this->lfo, "out" }, newFilter, "cutoff"));
  CHECK(this->model->getNextId() == newLfo + 1);
}

TEST_CASE_FIXTURE(PasteFixture, "Генератор копируется со своим подграфом") {
  const size_t before = this->model->getModules().size();
  const ModuleId copy = this->paste(copyFragment(*this->model, { this->generator }));

  // Генератор, осциллятор, фильтр, LFO и выход голоса
  CHECK(this->model->getModules().size() == before + 5);

  std::set<ModuleId> children;

  for (const auto& [id, module] : this->model->getModules()) {
    if (module.owner == copy) {
      children.insert(id);
    }
  }

  REQUIRE(children.size() == 4);

  // Подграф идёт за генератором в порядке ID оригинала: выход голоса создан вместе с генератором
  const ModuleId voiceOutput = this->getVoiceOutput(copy);
  const ModuleId newOsc = copy + 2;
  const ModuleId newFilter = copy + 3;
  const ModuleId newLfo = copy + 4;

  CHECK(voiceOutput == copy + 1);

  CHECK(this->hasWire(newOsc, newFilter));
  CHECK(this->hasWire(newFilter, voiceOutput));
  CHECK(this->hasRoute({ newLfo, "out" }, newFilter, "cutoff"));

  // Подграф оригинала не тронут
  CHECK(this->hasWire(this->osc, this->localFilter));
  CHECK(this->countRoutesTo(this->localFilter) == 1);
}

TEST_CASE_FIXTURE(PasteFixture, "Выход графа и макросы не копируются") {
  const ModelFragment fragment = copyFragment(*this->model, { this->model->getOutputId(), MACROS_MODULE_ID, this->getVoiceOutput(this->generator), this->lfo });

  REQUIRE(fragment.modules.size() == 1);
  CHECK(fragment.modules.front().id == this->lfo);
  CHECK(copyFragment(*this->model, { this->model->getOutputId() }).modules.empty());
}

TEST_CASE_FIXTURE(PasteFixture, "Модули из подграфа вставляются в главный граф и в другой генератор (D-127)") {
  const ModelFragment fragment = copyFragment(*this->model, { this->osc, this->localFilter });

  const ModuleId intoMain = this->paste(fragment);

  CHECK_FALSE(this->model->findModule(intoMain)->owner.has_value());
  CHECK(this->hasWire(intoMain, intoMain + 1));

  // LFO голоса первого генератора не может модулировать другой генератор (D-004): маршрут отброшен
  const ModuleId other = this->add("generator");
  const ModuleId intoOther = this->paste(fragment, other);

  CHECK(this->model->findModule(intoOther)->owner == other);
  CHECK(this->model->findModule(intoOther + 1)->owner == other);
  CHECK(this->countRoutesTo(intoOther + 1) == 0);

  // В главном графе маршрут от того же LFO разрешён: голосовой модулятор управляет глобальным параметром
  CHECK(this->hasRoute({ this->localLfo, "out" }, intoMain + 1, "cutoff"));
}

TEST_CASE_FIXTURE(PasteFixture, "Генератор не вставляется в подграф, вставка не проходит частично (D-127)") {
  const ModelFragment fragment = copyFragment(*this->model, { this->generator, this->filter });

  this->checkRejected(PasteModules{ fragment, this->generator });
  this->checkRejected(PasteModules{ copyFragment(*this->model, { this->add("test.reverb") }), this->generator });
}

TEST_CASE_FIXTURE(PasteFixture, "Неверная вставка отклоняется и не меняет модель") {
  const ModelFragment good = copyFragment(*this->model, { this->filter, this->lfo });

  this->checkRejected(PasteModules{ ModelFragment{}, std::nullopt });
  this->checkRejected(PasteModules{ good, this->filter });

  ModelFragment duplicate = good;
  duplicate.modules.push_back(good.modules.front());
  this->checkRejected(PasteModules{ duplicate, std::nullopt });

  ModelFragment outside = good;
  outside.connections.push_back({ this->filter, "out", this->model->getOutputId(), "in" });
  this->checkRejected(PasteModules{ outside, std::nullopt });

  // Подграф без выхода голоса
  ModelFragment generator = copyFragment(*this->model, { this->generator });
  const ModuleId voiceOutput = this->getVoiceOutput(this->generator);

  std::erase_if(generator.modules, [](const ModuleInstance& module) {
    return module.descriptor == &VOICE_OUTPUT_DESCRIPTOR;
  });
  std::erase_if(generator.connections, [voiceOutput](const Connection& connection) {
    return connection.toModule == voiceOutput;
  });
  this->checkRejected(PasteModules{ generator, std::nullopt });

  ModelFragment output = good;
  output.modules.push_back(*this->model->findModule(this->model->getOutputId()));
  this->checkRejected(PasteModules{ output, std::nullopt });
}

TEST_CASE_FIXTURE(PasteFixture, "Отменённая вставка не отдаёт свои ID новым модулям (D-036)") {
  const SynthModel before = *this->model;
  const ModuleId copy = this->paste(copyFragment(*this->model, { this->filter }));

  SynthModel restored = before;
  restored.raiseNextId(this->model->getNextId());
  *this->model = restored;

  CHECK(this->add("test.lfo") > copy);
}

TEST_CASE_FIXTURE(PasteFixture, "Копия текстом: та же часть схемы после записи и чтения (D-124)") {
  const ModelFragment fragment = copyFragment(*this->model, { this->generator, this->filter, this->lfo });
  const auto loaded = loadFragment(&this->registry, saveFragment(fragment));

  REQUIRE(loaded.has_value());
  CHECK(*loaded == fragment);
}

TEST_CASE_FIXTURE(PasteFixture, "Вставка в другую модель: маршрут от макроса остаётся, от чужого LFO отбрасывается (D-126)") {
  const std::string text = saveFragment(copyFragment(*this->model, { this->filter }));

  SynthModel other(&this->registry);
  const auto fragment = loadFragment(&this->registry, text);

  REQUIRE(fragment.has_value());

  const CommandResult result = other.apply(PasteModules{ *fragment, std::nullopt });

  REQUIRE(result.has_value());

  const ModuleId copy = **result;

  REQUIRE(other.getRoutes().size() == 1);
  CHECK(other.getRoutes().front().source == MACRO_1);
  CHECK(other.getRoutes().front().target == ModTarget{ copy, "cutoff" });
}

TEST_CASE_FIXTURE(PasteFixture, "Чужой и испорченный текст не читается как копия") {
  CHECK_FALSE(loadFragment(&this->registry, "").has_value());
  CHECK_FALSE(loadFragment(&this->registry, "просто текст").has_value());
  CHECK_FALSE(loadFragment(&this->registry, saveModel(*this->model)).has_value());

  json file = json::parse(saveFragment(copyFragment(*this->model, { this->filter })));
  file["modules"][0].erase("id");
  CHECK_FALSE(loadFragment(&this->registry, file.dump()).has_value());

  file = json::parse(saveFragment(copyFragment(*this->model, { this->filter })));
  file["version"] = CURRENT_PRESET_VERSION + 1;
  CHECK_FALSE(loadFragment(&this->registry, file.dump()).has_value());
}

TEST_CASE_FIXTURE(PasteFixture, "Значения из текста проходят ограничения параметра") {
  json file = json::parse(saveFragment(copyFragment(*this->model, { this->filter })));
  file["modules"][0]["parameters"]["cutoff"] = 1e9;

  const auto fragment = loadFragment(&this->registry, file.dump());

  REQUIRE(fragment.has_value());
  CHECK(fragment->modules.front().parameters.at("cutoff") == 20000.0f);
}

TEST_CASE_FIXTURE(PasteFixture, "Заглушка копируется и сохраняется с новым ID (D-021)") {
  json file = json::parse(saveModel(*this->model));

  for (json& module : file.at("modules")) {
    if (module.at("id") == this->lfo) {
      module["type"] = "future.chorus";
      module["customData"] = { 1, 2, 3 };
    }
  }

  auto loaded = loadModel(&this->registry, file.dump());

  REQUIRE(loaded.has_value());

  const auto fragment = loadFragment(&this->registry, saveFragment(copyFragment(*loaded, { this->lfo })));

  REQUIRE(fragment.has_value());
  REQUIRE(fragment->modules.front().isStub());

  const CommandResult result = loaded->apply(PasteModules{ *fragment, std::nullopt });

  REQUIRE(result.has_value());

  const ModuleId copy = **result;
  const json saved = json::parse(saveModel(*loaded));
  const auto entry = std::ranges::find_if(saved.at("modules"), [copy](const json& module) {
    return module.at("id") == copy;
  });

  REQUIRE(entry != saved.at("modules").end());
  CHECK(entry->at("type") == "future.chorus");
  CHECK(entry->at("customData") == json({ 1, 2, 3 }));

  // Пересохранённый файл читается: ID не повторяются
  CHECK(loadModel(&this->registry, saved.dump()).has_value());
}
