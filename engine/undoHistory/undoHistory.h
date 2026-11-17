#pragma once

#include <cstddef>
#include <optional>
#include <string>
#include <vector>

#include "../synthModel/synthModel.h"

/**
 * Состояние, к которому возвращает отмена (D-122). Модель копируется целиком, как прошлые состояния в redux-undo
 */
struct UndoState {
  SynthModel model;
  std::optional<SynthModel> loadedModel; // Только у шага загрузки пресета: значения по умолчанию для хоста (D-061)
  std::string presetName; // Только у шага загрузки пресета
};

/**
 * Шаг отмены: куда вернуться и как туда идти. Переход к загруженному пресету идёт затуханием, как сама загрузка (D-123)
 */
struct UndoStep {
  UndoState state;
  bool isReplacement = false;
};

/**
 * История отмены и возврата (D-122). Только хранит состояния: применяет их плагин
 */
class UndoHistory {
  public:
    explicit UndoHistory(size_t limit);

    /**
     * Запоминает состояние до действия. Возврат отменённого после нового действия невозможен, как в любом редакторе
     */
    void push(UndoState before, bool isReplacement);

    /**
     * Шаг назад: current уходит в возврат. Пусто, если отменять нечего
     */
    std::optional<UndoStep> undo(UndoState current);

    /**
     * Шаг вперёд: current уходит в отмену. Пусто, если возвращать нечего
     */
    std::optional<UndoStep> redo(UndoState current);

    void clear();
    size_t getUndoCount() const;
    size_t getRedoCount() const;

  private:
    size_t limit;
    std::vector<UndoStep> undoSteps;
    std::vector<UndoStep> redoSteps;

    static std::optional<UndoStep> move(std::vector<UndoStep>& from, std::vector<UndoStep>& to, UndoState current);
};
