#pragma once

#include <expected>
#include <optional>
#include <string>
#include <variant>

#include "../modelTypes/modelTypes.h"

/**
 * Команды — единственный способ изменить модель (D-030). Это только данные, как action в Redux:
 * их можно записать, передать между потоками и повторить, на этом будет построен undo/redo
 */
struct AddModule {
  std::string type;
  std::optional<ModuleId> owner = std::nullopt; // Генератор, в подграф которого добавить модуль
};

struct RemoveModule {
  ModuleId id;
};

struct Connect {
  Connection connection;
};

struct Disconnect {
  Connection connection;
};

struct SetParameter {
  ModuleId module;
  std::string parameter;
  float value; // В реальных единицах. Значение вне диапазона ограничивается
  bool alreadyLinked = false; // Аудиопоток уже разрешил одновременные события Link и Time
};

/**
 * Переключает режим BPM/ms (D-138) и переводит время зависимых параметров по темпу, чтобы звук почти
 * не изменился (D-141). Без перевода переключатель меняется обычной SetParameter
 */
struct SetTimeSync {
  ModuleId module;
  std::string parameter; // Переключатель: на него ссылается TimeScale других параметров модуля
  float value;
  float tempo; // BPM хоста в момент переключения
};

struct SetLfoShape {
  ModuleId module;
  LfoShape shape;
};

struct SetModuleEnabled {
  ModuleId module;
  bool enabled;
};

struct SetModulePosition {
  ModuleId module;
  ModulePosition position;
};

struct AddRoute {
  ModRoute route;
};

struct RemoveRoute {
  ModSource source;
  ModTarget target;
};

struct SetRouteDepth {
  ModSource source;
  ModTarget target;
  float depth;
};

/**
 * Вставка части схемы (D-126, D-127). Проходит целиком или не проходит вовсе.
 * Модули получают новые ID подряд по порядку фрагмента, результат — первый из них.
 * Маршрут, источника которого нет или который запрещён правилами зон (D-004), отбрасывается
 */
struct PasteModules {
  ModelFragment fragment;
  std::optional<ModuleId> owner = std::nullopt; // Генератор, в подграф которого вставить
};

using Command = std::variant<
  AddModule,
  RemoveModule,
  Connect,
  Disconnect,
  SetParameter,
  SetTimeSync,
  SetLfoShape,
  SetModuleEnabled,
  SetModulePosition,
  AddRoute,
  RemoveRoute,
  SetRouteDepth,
  PasteModules
>;

// Успех: ID созданного модуля, если команда его создала. Ошибка: текст причины
using CommandResult = std::expected<std::optional<ModuleId>, std::string>;
