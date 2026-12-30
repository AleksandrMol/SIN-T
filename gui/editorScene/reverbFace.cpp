#include "./editorScene.h"

#include "../elementTools/elementTools.h"
#include "../reverbScreen/reverbScreen.h"

void EditorScene::buildReverbFace(Rml::Element* body, const ModuleInstance& module) {
  body->SetClass("reverb-face", true);
  auto* display = addElement(body, "div", "reverb-display");
  auto* modes = addElement(display, "div", "reverb-modes");
  // Пока есть только Hall, переключатель не создаёт команд и параметров автоматизации.
  addElement(modes, "div", "reverb-mode is-on", "Hall");
  for (const char* mode : { "Room", "Shimmer", "Spring" }) {
    addElement(modes, "div", "reverb-mode", mode);
  }
  auto* frame = addElement(display, "div", "face-screen");
  this->reverbScreens[module.id] = dynamic_cast<ReverbScreen*>(addElement(frame, "reverb-screen", "reverb-screen"));

  const auto knobs = [&](Rml::Element* row, std::initializer_list<const char*> keys) {
    for (const char* key : keys) {
      this->buildKnob(row, module, *findByKey(module.descriptor->parameters, key));
    }
  };
  auto* controls = addElement(body, "div", "reverb-controls");
  knobs(addElement(controls, "div", "knob-row"), { "preDelay", "attack", "decay", "size" });
  knobs(addElement(controls, "div", "knob-row"), { "diffusion", "damping", "modRate", "modDepth" });
  addElement(body, "div", "knob-divider");
  knobs(addElement(body, "div", "effect-output"), { "mix", "pan", "level" });
}
