#include "./undoHistory.h"

#include <utility>

namespace {
  /**
   * Пресет нужен только шагу загрузки: у остальных он не меняется, а копия модели загрузки стоит памяти
   */
  UndoStep makeStep(UndoState state, bool isReplacement) {
    if (!isReplacement) {
      state.loadedModel.reset();
      state.presetName.clear();
    }

    return { std::move(state), isReplacement };
  }
}

UndoHistory::UndoHistory(size_t limit) : limit(limit) {}

void UndoHistory::push(UndoState before, bool isReplacement) {
  this->redoSteps.clear();
  this->undoSteps.push_back(makeStep(std::move(before), isReplacement));

  if (this->undoSteps.size() > this->limit) {
    this->undoSteps.erase(this->undoSteps.begin());
  }
}

std::optional<UndoStep> UndoHistory::undo(UndoState current) {
  return move(this->undoSteps, this->redoSteps, std::move(current));
}

std::optional<UndoStep> UndoHistory::redo(UndoState current) {
  return move(this->redoSteps, this->undoSteps, std::move(current));
}

void UndoHistory::clear() {
  this->undoSteps.clear();
  this->redoSteps.clear();
}

size_t UndoHistory::getUndoCount() const {
  return this->undoSteps.size();
}

size_t UndoHistory::getRedoCount() const {
  return this->redoSteps.size();
}

/**
 * Снимает шаг с одной стопки, а текущее состояние кладёт на другую с тем же способом перехода:
 * отмена загрузки пресета возвращается тоже затуханием
 */
std::optional<UndoStep> UndoHistory::move(std::vector<UndoStep>& from, std::vector<UndoStep>& to, UndoState current) {
  if (from.empty()) {
    return std::nullopt;
  }

  UndoStep step = std::move(from.back());

  from.pop_back();
  to.push_back(makeStep(std::move(current), step.isReplacement));

  return step;
}
