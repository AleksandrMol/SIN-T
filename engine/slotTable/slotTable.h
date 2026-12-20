#pragma once

#include <cstdint>
#include <map>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "../builtinModules/builtinModules.h"
#include "../modelTypes/modelTypes.h"
#include "../synthModel/synthModel.h"

// Список для хоста постоянный: макросы и пул. Пул можно только увеличивать (D-011)
constexpr uint32_t POOL_SLOT_COUNT = 1024;
constexpr uint32_t SLOT_COUNT = MACRO_COUNT + POOL_SLOT_COUNT;

/**
 * Что занимает слот. Это данные состояния проекта: ключи постоянные, индексов и указателей нет.
 * Тип нужен, потому что в другом пресете под тем же ID может оказаться другой модуль
 */
struct SlotBinding {
  ModuleId module;
  std::string type;
  std::string parameter;

  bool operator==(const SlotBinding&) const = default;
};

/**
 * Занятый слот так, как его видит хост
 */
struct SlotInfo {
  const ParameterDescriptor* descriptor;
  SlotTarget target;
  std::string name;
  std::string path;

  bool operator==(const SlotInfo&) const = default;
};

/**
 * Имя параметра для человека, с модулем и генератором: «G1 Filter 1 Cutoff» (D-057)
 */
std::string makeParameterName(const SynthModel& model, const ModuleInstance& module, const ParameterDescriptor& parameter);

/**
 * Таблица «слот → модуль и параметр» (D-011). Хост видит постоянный список из SLOT_COUNT
 * параметров, таблица решает, что сейчас стоит за каждым номером. Номер слота — это clap_id.
 * Используется только на главном потоке, аудиопоток видит копию адресов в плане
 */
class SlotTable {
  public:
    SlotTable();

    /**
     * Приводит таблицу в соответствие с моделью: слоты исчезнувших параметров освобождаются,
     * новые параметры получают слоты по кольцу (D-087). Параметр, которому слота не хватило,
     * работает, но не экспортируется. Заглушки сохраняют ранее занятые номера без SlotInfo
     * и без адреса параметра в плане. Новые слоты им не выдаются (D-160).
     */
    void sync(const SynthModel& model);

    /**
     * Занимает слот пула сохранённой записью. Перед использованием нужен sync: он уберёт
     * записи, которых нет в модели. Возвращает false, если номер не из пула или уже занят
     */
    bool restore(uint32_t slot, SlotBinding binding);

    /**
     * Ставит начало следующей выдачи из сохранённого состояния. Пусто, если в файле этого поля нет:
     * выдача пойдёт сразу за последним занятым слотом. Возвращает false, если номер не из пула
     */
    bool restoreNextSlot(std::optional<uint32_t> slot);

    /**
     * Активный слот. Для свободного номера и резерва заглушки возвращает nullptr
     */
    const SlotInfo* find(uint32_t slot) const;

    /**
     * Слот параметра. Пусто, если слота не хватило: параметр работает, но хост его не видит (D-011)
     */
    std::optional<uint32_t> findSlot(ModuleId module, std::string_view parameter) const;

    /**
     * Привязки пула для сохранения проекта, включая резерв заглушек. Макросы постоянны
     */
    std::map<uint32_t, SlotBinding> getPoolBindings() const;

    /**
     * С какого слота начнётся следующая выдача: это тоже часть состояния проекта (D-087)
     */
    uint32_t getNextSlot() const;

    /**
     * Адреса всех слотов для плана
     */
    std::vector<SlotTarget> getTargets() const;

    /**
     * Слоты, которые раньше занимал другой параметр: их автоматизация в хосте больше не относится к делу
     */
    std::vector<uint32_t> findReplaced(const SlotTable& previous) const;

    bool operator==(const SlotTable&) const = default;

  private:
    /**
     * Ближайший свободный слот начиная с nextSlot, счётчик уходит за него. Пусто, если пул заполнен
     */
    std::optional<uint32_t> takeFreeSlot();

    std::map<uint32_t, SlotBinding> bindings;
    std::map<uint32_t, SlotInfo> infos;
    uint32_t nextSlot = MACRO_COUNT;
};
