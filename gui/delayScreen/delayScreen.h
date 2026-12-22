#pragma once

#include "../meshElement/meshElement.h"

struct DelayShape {
  float left;
  float right;
  float feedback;
  bool pingPong;

  bool operator==(const DelayShape&) const = default;
};

class DelayScreen : public MeshElement {
  public:
    using MeshElement::MeshElement;
    bool setShape(DelayShape shape, float minSeconds, float maxSeconds);
    float getWindowSeconds() const;

  protected:
    void build(MeshBuilder& builder, Rml::Vector2f size, float scale) override;

  private:
    DelayShape shape{};
    float windowSeconds = 0;
};
