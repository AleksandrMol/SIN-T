#include "./editorScene.h"

#include "../elementTools/elementTools.h"
#include "../reverbScreen/reverbScreen.h"

void EditorScene::buildReverbFace(Rml::Element* body, const ModuleInstance& module) {
  body->SetClass("reverb-face", true);
  auto* display = addElement(body, "div", "reverb-display");
  auto* modes = addElement(display, "div", "reverb-modes");
  const auto& types = findByKey(module.descriptor->parameters, "type")->choices;
  for (const auto& name : types) {
    const int value = modes->GetNumChildren();
    auto* button = addElement(modes, "div", "reverb-mode available", name);
    button->SetAttribute("data-action", "choose-parameter");
    button->SetAttribute("data-module", (int)module.id);
    button->SetAttribute("data-key", "type");
    button->SetAttribute("data-value", value);
  }
  for (const char* mode : { "Shimmer", "Spring" }) {
    addElement(modes, "div", "reverb-mode", mode);
  }
  auto* frame = addElement(display, "div", "face-screen");
  auto* screen = dynamic_cast<ReverbScreen*>(addElement(frame, "reverb-screen", "reverb-screen"));

  const auto knobs = [&](Rml::Element* row, std::initializer_list<const char*> keys) {
    for (const char* key : keys) {
      this->buildKnob(row, module, *findByKey(module.descriptor->parameters, key));
    }
  };
  auto* controls = addElement(body, "div", "reverb-controls");
  knobs(addElement(controls, "div", "knob-row"), { "preDelay", "attack", "decay", "size", "erBalance" });
  this->reverbScreens.push_back({ module.id, screen, this->knobs.back().cell, modes });
  knobs(addElement(controls, "div", "knob-row"), { "diffusion", "damping", "modRate", "modDepth" });
  addElement(body, "div", "knob-divider");
  knobs(addElement(body, "div", "effect-output"), { "mix", "pan", "level" });
}
