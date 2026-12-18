#pragma once

#include <map>
#include <memory>
#include <optional>
#include <string_view>

#include "../modelTypes/modelTypes.h"
#include "../readout/readout.h"
#include "../synthModel/synthModel.h"

class PlanExchange;

/**
 * Ячейки показаний всех модулей (D-136, D-145). Как SharedArrayBuffer между воркером и страницей: память
 * выделена заранее, звук пишет в неё атомарно, редактор читает, и никто никого не ждёт.
 * Таблицу меняет и читает только главный поток, аудиопоток получает адреса ячеек через план
 */
class ReadoutTable {
  public:
    /**
     * Ячейки модуля: на каждое показание его описания по одной. Модуль один раз получает их и держит, пока
     * не исчезнет или не сменит тип. Освобождает exchange: на ячейки могут ссылаться уже собранные планы
     */
    void sync(const SynthModel& model, PlanExchange* exchange);

    /**
     * Ячейки модуля или nullptr, если показаний у него нет
     */
    ReadoutCell* find(ModuleId module) const;

    /**
     * Показание модуля по ключу. Пусто, если такого модуля или показания нет. Вызывается на главном потоке
     */
    std::optional<float> read(ModuleId module, std::string_view key);

    /**
     * Ставит всем показаниям LAST значения покоя. Вызывается на главном потоке, когда звука нет
     */
    void writeIdle() const;

    std::optional<std::vector<float>> readHistory(ModuleId module, std::string_view key) const;

    /**
     * Ячейки всех модулей с показаниями
     */
    std::vector<ReadoutTarget> listTargets() const;

  private:
    ReadoutCell* findCell(ModuleId module, std::string_view key, READOUT_KIND& kind) const;

    struct Entry {
      const ModuleDescriptor* descriptor;
      std::unique_ptr<ReadoutCell[]> cells;
    };

    std::map<ModuleId, Entry> entries;
};
