#pragma once

#include "../../engine/modelTypes/modelTypes.h"
#include "../meshElement/meshElement.h"

// Нормированные положения ручек. Все координаты отсчитываются от левого края.
struct ReverbShape {
  float preDelay, attack, decay, size, diffusion, damping;

  bool room = false;
  float balance = 1;

  bool operator==(const ReverbShape&) const = default;
  float start() const { return 0.18f * preDelay; }
  float earlyWidth() const { return room ? .22f + .2f * size : 0; }
  float lateStart() const { return start() + earlyWidth(); }
  float peak() const { return lateStart() + 0.12f * attack; }
  float end() const { return peak() + 0.12f + (0.58f - earlyWidth()) * decay; }
};

struct ReverbActivity {
  float light = 0, sweep = 0, motionA = 0, motionB = 0;
  float earlyLight = 0, earlySweep = 0;
  bool operator==(const ReverbActivity&) const = default;
};

class ReverbScreen : public MeshElement {
  public:
    using MeshElement::MeshElement;
    bool setActivity(ReverbActivity next);
    const ReverbActivity& getActivity() const { return this->activity; }
    void refresh(const ModuleInstance& module);
    const ReverbShape& getShape() const { return this->shape; }

  protected:
    void build(MeshBuilder& builder, Rml::Vector2f size, float scale) override;

  private:
    ReverbShape shape{};
    ReverbActivity activity{};
};
