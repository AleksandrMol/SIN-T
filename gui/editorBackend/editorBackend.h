#pragma once

#include <cstdint>
#include <expected>
#include <functional>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "../../engine/command/command.h"
#include "../../engine/moduleRegistry/moduleRegistry.h"
#include "../../engine/parameterDescriptor/parameterDescriptor.h"
#include "../../engine/presetLibrary/presetLibrary.h"
#include "../../engine/synthModel/synthModel.h"

/**
 * Всё, что редактор знает о плагине (D-015): читает снимок модели и шлёт команды, к DSP доступа нет.
 * Как контракт между фронтендом и API: редактор можно заменить, не трогая движок.
 * Всё вызывается на главном потоке
 */
class EditorBackend {
  public:
    virtual ~EditorBackend() = default;

    /**
     * Текущая модель. Ссылка действительна до следующего вызова команды
     */
    virtual const SynthModel& getModel() = 0;

    /**
     * Растёт с каждым изменением модели, откуда бы оно ни пришло: от редактора, хоста или проекта
     */
    virtual uint64_t getRevision() = 0;

    /**
     * Перед заменой состояния хостом редактор завершает жесты по прежним адресам.
     * Пустая функция снимает подписку при закрытии редактора
     */
    virtual void setBeforeStateReplace(std::function<void()> callback) = 0;

    virtual const ModuleRegistry& getRegistry() = 0;
    virtual CommandResult apply(const Command& command) = 0;

    /**
     * Начало и конец движения ручки: хост записывает между ними автоматизацию
     */
    virtual void beginGesture(ModuleId module, const std::string& parameter) = 0;
    virtual void endGesture(ModuleId module, const std::string& parameter) = 0;

    /**
     * Действие из нескольких команд — один шаг отмены: ручка от нажатия до отпускания, перенос группы (D-122)
     */
    virtual void beginAction() = 0;
    virtual void endAction() = 0;

    /**
     * Отмена и возврат. false, если идти некуда
     */
    virtual bool undo() = 0;
    virtual bool redo() = 0;

    /**
     * Значение, к которому возвращается сброс ручки (D-061)
     */
    virtual float getDefaultValue(ModuleId module, const ParameterDescriptor& parameter) = 0;

    /**
     * Виден ли параметр хосту. Если слотов не хватило, он работает, но не автоматизируется (D-011)
     */
    virtual bool isExported(ModuleId module, const std::string& parameter) = 0;

    virtual float getTempo() const { return 120.0f; }

    /**
     * Показание модуля от звука (D-145): указатель ENV, уровень метра. Пусто, если у модуля такого нет.
     * Показание PEAK чтение забирает, поэтому одно показание читает одно место редактора
     */
    virtual std::optional<float> readReadout(ModuleId module, std::string_view key) = 0;
    virtual std::optional<std::vector<float>> readHistory(ModuleId module, std::string_view key) = 0;

    /**
     * Буфер копирования модулей: текст части схемы (D-124). Пусто — копировать ещё нечего
     */
    virtual std::string getClipboard() = 0;
    virtual void setClipboard(std::string text) = 0;

    virtual std::string getPresetName() = 0;
    virtual std::vector<std::string> listPresets() = 0;
    virtual std::expected<void, std::string> loadPreset(const std::string& name) = 0;
    virtual std::expected<void, std::string> loadDefaultPreset() = 0;
    virtual std::expected<void, std::string> savePreset(const std::string& name, PRESET_WRITE mode) = 0;
};

/**
 * Шаг отмены на время жизни объекта (D-122), как std::lock_guard у мьютекса: закрывается сам на любом выходе.
 * Переносится, но не копируется: перетаскивание держит его, пока не отпустят мышь
 */
class ActionScope {
  public:
    explicit ActionScope(EditorBackend& backend) : backend(&backend) {
      backend.beginAction();
    }

    ~ActionScope() {
      this->close();
    }

    ActionScope(ActionScope&& other) noexcept : backend(std::exchange(other.backend, nullptr)) {}

    ActionScope& operator=(ActionScope&& other) noexcept {
      if (this != &other) {
        this->close();
        this->backend = std::exchange(other.backend, nullptr);
      }

      return *this;
    }

    ActionScope(const ActionScope&) = delete;
    ActionScope& operator=(const ActionScope&) = delete;

  private:
    EditorBackend* backend;

    void close() {
      if (this->backend) {
        std::exchange(this->backend, nullptr)->endAction();
      }
    }
};
