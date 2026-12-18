#pragma once

#include "../../engine/modelTypes/modelTypes.h"
#include "../meshElement/meshElement.h"

/**
 * Форма Classic и сетка LFO. Узлы хранятся в координатах 0..1 при обеих полярностях.
 */
class LfoScreen : public MeshElement {
  public:
    using MeshElement::MeshElement;

    void refresh(const ModuleInstance& module);

  protected:
    void build(MeshBuilder& builder, Rml::Vector2f size, float scale) override;

  private:
    LfoShape shape;
    int columns = 0;
    int rows = 0;
    bool unipolar = false;
};
