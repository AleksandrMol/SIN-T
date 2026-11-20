#pragma once

#include <expected>
#include <string>
#include <string_view>

#include "../moduleRegistry/moduleRegistry.h"
#include "../synthModel/synthModel.h"

/**
 * Записывает модель в JSON (D-020). Значения параметров — в реальных единицах
 */
std::string saveModel(const SynthModel& model);

/**
 * Собирает новую модель из JSON. Файл проверяется целиком: при любой ошибке возвращается её текст,
 * а текущая модель остаётся нетронутой, потому что эта функция её не видит.
 * Файл и модули старых версий сначала проходят миграции (D-086).
 * Модуль неизвестного типа или более новой версии становится заглушкой (D-021).
 * Вызывается только на главном потоке
 */
std::expected<SynthModel, std::string> loadModel(const ModuleRegistry* registry, std::string_view text);

/**
 * Записывает часть схемы для буфера копирования (D-124): тот же формат, что у пресета, с пометкой kind
 */
std::string saveFragment(const ModelFragment& fragment);

/**
 * Читает часть схемы. Чужой текст и испорченный фрагмент дают ошибку.
 * Неизвестный модуль становится заглушкой, как при загрузке пресета (D-021)
 */
std::expected<ModelFragment, std::string> loadFragment(const ModuleRegistry* registry, std::string_view text);
