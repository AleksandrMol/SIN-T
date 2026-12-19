#pragma once

#include <optional>

#include "../../engine/modelTypes/modelTypes.h"
#include "../meshElement/meshElement.h"

/**
 * Форма Classic и сетка LFO. Узлы хранятся в координатах 0..1 при обеих полярностях.
 */
class LfoScreen : public MeshElement {
  public:
    using MeshElement::MeshElement;

    struct Highlight {
      size_t index;
      bool curve;
      bool operator==(const Highlight&) const = default;
    };

    void hover(std::optional<Rml::Vector2f> mouse);
    std::optional<Highlight> getHighlight() const;
    bool setHistory(std::vector<float> values);
    const std::vector<float>& getHistory() const;
    bool setPointer(std::optional<float> pointer);
    std::optional<float> getPointer() const;
    void refresh(const ModuleInstance& module);
    LfoShape doubleClick(Rml::Vector2f mouse);
    const LfoShape& getShape() const;
    LfoShape moveHandle(const LfoShape& original, Rml::Vector2f press, Rml::Vector2f mouse);

  protected:
    void build(MeshBuilder& builder, Rml::Vector2f size, float scale) override;

  private:
    std::optional<Highlight> highlight;
    std::vector<float> history;
    std::optional<float> pointer;
    bool snap = false;
    LfoNode position(Rml::Vector2f mouse);
    LfoShape shape;
    int columns = 0;
    int rows = 0;
    bool unipolar = false;
};
