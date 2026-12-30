#pragma once

#include "../../engine/modelTypes/modelTypes.h"
#include "../meshElement/meshElement.h"

// Нормированные положения ручек. Все координаты отсчитываются от левого края.
struct ReverbShape {
  float preDelay, attack, decay, size, diffusion, damping;

  bool operator==(const ReverbShape&) const = default;
  float start() const { return 0.18f * preDelay; }
  float peak() const { return start() + 0.12f * attack; }
  float end() const { return peak() + 0.12f + 0.58f * decay; }
};

class ReverbScreen : public MeshElement {
  public:
    using MeshElement::MeshElement;
    void refresh(const ModuleInstance& module);
    const ReverbShape& getShape() const { return this->shape; }

  protected:
    void build(MeshBuilder& builder, Rml::Vector2f size, float scale) override;

  private:
    ReverbShape shape{};
};
