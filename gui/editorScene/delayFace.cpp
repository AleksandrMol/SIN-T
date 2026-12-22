#include "./editorScene.h"

#include <cmath>

#include "../../engine/delay/delayProcessor.h"
#include "../delayScreen/delayScreen.h"
#include "../elementTools/elementTools.h"

namespace {
  std::string timeText(const TimeScale& scale, float requested, DelayTime time, bool synced) {
    std::string text;
    if (synced) {
      if (requested != time.position) {
        text = formatTime(scale, requested, true) + " → ";
      }
      text += formatTime(scale, time.position, true) + " · ";
    }
    const auto tenths = std::lround(time.seconds * 10000);
    text += std::to_string(tenths < 1000 ? tenths / 10 : std::lround(time.seconds * 1000));
    if (tenths % 10 && tenths < 1000) {
      text += "." + std::to_string(tenths % 10);
    }
    return text + " ms";
  }

  bool setText(Rml::Element* element, const std::string& text) {
    if (element->GetInnerRML() == text) {
      return false;
    }
    element->SetInnerRML(text);
    return true;
  }
}

void EditorScene::buildDelayFace(Rml::Element* body, const ModuleInstance& module) {
  body->SetClass("delay-face", true);
  auto* display = addElement(body, "div", "face-screen delay-display");
  auto* left = addElement(display, "div", "delay-label");
  auto* screen = dynamic_cast<DelayScreen*>(addElement(display, "delay-screen", "delay-screen"));
  auto* right = addElement(display, "div", "delay-label");

  addElement(display, "div", "delay-lane delay-lane-left", "L");
  addElement(display, "div", "delay-lane delay-lane-right", "R");

  auto* controls = addElement(body, "div", "delay-controls");
  auto* options = addElement(controls, "div", "delay-options");
  const auto toggle = [&](const char* key, const char* text) {
    auto* button = addElement(options, "div", std::string("lfo-button delay-") + key, text);
    button->SetAttribute("data-action", "step-parameter");
    button->SetAttribute("data-module", (int)module.id);
    button->SetAttribute("data-key", key);
    button->SetAttribute("data-step", 1);
    this->toggles.push_back({ button, module.id, findByKey(module.descriptor->parameters, key) });
    return button;
  };
  auto* mode = toggle("pingPong", "Stereo");
  auto* sync = toggle("sync", "BPM");
  toggle("link", "Link");
  toggle("crossfade", "Xfade");

  const auto knob = [&](Rml::Element* row, const char* key) {
    this->buildKnob(row, module, *findByKey(module.descriptor->parameters, key));
    return this->knobs.back().cell;
  };
  auto* row = addElement(controls, "div", "knob-row");
  auto* times = addElement(row, "div", "delay-times");
  auto* label = knob(times, "timeL")->QuerySelector(".knob-name");
  knob(times, "timeR")->SetClass("delay-right", true);
  knob(row, "feedback");

  addElement(body, "div", "knob-divider");
  auto* common = addElement(body, "div", "effect-output");
  for (const char* key : { "mix", "pan", "level" }) {
    knob(common, key);
  }
  this->delayScreens.push_back({ module.id, screen, body, label, left, right, mode, sync });
}

bool EditorScene::refreshDelay(const DelayScreenView& view) {
  // При смене пресета опрос показаний может опередить перестройку сцены.
  const auto* module = this->backend.getModel().findModule(view.module);
  if (!module || module->isStub() || module->descriptor->type != "delay") {
    return false;
  }
  const auto& values = module->parameters;
  const bool linked = values.at("link") >= 0.5f;
  const bool synced = values.at("sync") >= 0.5f;
  const bool pingPong = values.at("pingPong") >= 0.5f;
  const auto read = [&](const char* key) {
    const auto live = this->backend.readReadout(view.module, key);
    return live && *live >= 0 ? *live : values.at(key);
  };
  const auto& scale = *findByKey(module->descriptor->parameters, "timeL")->timeScale;
  const float maximum = module->owner ? 1.0f : 12.0f;
  const float tempo = this->backend.getTempo();
  const float positionL = read("timeL");
  const float positionR = linked ? positionL : read("timeR");
  const auto resolve = [&](float position) {
    return resolveDelayTime(scale, position, synced, tempo, maximum);
  };
  const auto left = resolve(positionL);
  const auto right = linked ? left : resolve(positionR);
  bool changed = view.screen->setShape(
    { left.seconds, right.seconds, read("feedback") * 0.01f, pingPong },
    resolve(0).seconds,
    resolve(1).seconds
  );
  if (view.body->IsClassSet("linked") != linked) {
    view.body->SetClass("linked", linked);
    changed = true;
  }
  changed |= setText(view.timeLabel, linked ? "Time" : "Time L");
  changed |= setText(view.mode, pingPong ? "Ping-Pong" : "Stereo");
  changed |= setText(view.sync, synced ? "BPM" : "MS");
  changed |= setText(view.left, (linked ? "TIME   " : "L   ") + timeText(scale, positionL, left, synced));
  changed |= setText(view.right, linked ? "" : "R   " + timeText(scale, positionR, right, synced));
  return changed;
}
