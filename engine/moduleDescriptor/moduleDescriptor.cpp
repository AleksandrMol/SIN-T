#include "./moduleDescriptor.h"

#include <set>
#include <string_view>

namespace {
  /**
   * Ключи внутри одного списка должны быть непустыми и неповторяющимися
   */
  template <typename T>
  std::expected<void, std::string> validateKeys(const std::vector<T>& items, std::string_view listName) {
    std::set<std::string_view> keys;

    for (const T& item : items) {
      if (item.key.empty()) {
        return std::unexpected("пустой ключ в списке " + std::string(listName));
      }

      if (!keys.insert(item.key).second) {
        return std::unexpected("ключ \"" + item.key + "\" повторяется в списке " + std::string(listName));
      }
    }

    return {};
  }
}

std::expected<void, std::string> validateModule(const ModuleDescriptor& module) {
  if (module.type.empty()) {
    return std::unexpected("у модуля пустой тип");
  }

  const auto withLabel = [&module](const std::string& error) {
    return std::unexpected("модуль \"" + module.type + "\": " + error);
  };

  if (module.name.empty()) {
    return withLabel("пустое имя");
  }

  if (module.typeVersion == 0) {
    return withLabel("версия типа начинается с 1");
  }

  // Иначе старый файл молча потерял бы настройки: проверка срабатывает уже при регистрации модуля
  if (module.migrations.size() != module.typeVersion - 1) {
    return withLabel("на каждую версию типа после первой нужна одна миграция");
  }

  for (const ModuleMigration migration : module.migrations) {
    if (migration == nullptr) {
      return withLabel("пустая миграция");
    }
  }

  for (const auto& result : {
    validateKeys(module.inputs, "inputs"),
    validateKeys(module.outputs, "outputs"),
    validateKeys(module.modOutputs, "modOutputs"),
    validateKeys(module.parameters, "parameters"),
    validateKeys(module.readouts, "readouts"),
  }) {
    if (!result) {
      return withLabel(result.error());
    }
  }

  // Ячейки выделяются заранее, а модуль пишет в них по номеру
  if (module.readouts.size() > MAX_MODULE_READOUTS) {
    return withLabel("показаний больше " + std::to_string(MAX_MODULE_READOUTS));
  }

  for (const ParameterDescriptor& parameter : module.parameters) {
    if (const auto result = validateParameter(parameter); !result) {
      return withLabel(result.error());
    }

    if (parameter.timeScale) {
      const ParameterDescriptor* sync = findByKey(module.parameters, parameter.timeScale->syncKey);

      if (!sync || !sync->isStepped || sync->minValue != 0.0f || sync->maxValue != 1.0f) {
        return withLabel("параметр \"" + parameter.key + "\": переключатель BPM/ms должен быть ступенчатым параметром 0..1 того же модуля");
      }
    }
  }

  return {};
}

bool isTimeSynced(const ParameterDescriptor& parameter, const ParameterValues& values) {
  if (!parameter.timeScale) {
    return false;
  }

  const auto sync = values.find(parameter.timeScale->syncKey);

  return sync != values.end() && sync->second > 0.5f;
}

bool isTimeSyncSwitch(const ModuleDescriptor& module, std::string_view key) {
  return std::ranges::any_of(module.parameters, [key](const ParameterDescriptor& parameter) {
    return parameter.timeScale && parameter.timeScale->syncKey == key;
  });
}
