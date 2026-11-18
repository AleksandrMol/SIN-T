#include "./moduleFocus.h"

#include <algorithm>
#include <utility>

#include "../canvasCamera/canvasCamera.h"
#include "../editorScene/editorScene.h"
#include "../elementTools/elementTools.h"

ModuleFocus::ModuleFocus(Rml::ElementDocument* document, const EditorScene& scene, const CanvasCamera& camera)
  : scene(scene), camera(camera), marquee(document->GetElementById("marquee")) {}

const std::set<ModuleId>& ModuleFocus::get() const {
  return this->focused;
}

void ModuleFocus::set(std::set<ModuleId> modules) {
  const auto& blocks = this->scene.getBlocks();

  std::erase_if(modules, [&blocks](ModuleId module) {
    return !blocks.contains(module);
  });

  for (const auto& [id, block] : blocks) {
    block->SetClass("focused", modules.contains(id));
  }

  this->focused = std::move(modules);
}

void ModuleFocus::refresh() {
  this->set(std::move(this->focused));
}

void ModuleFocus::press(std::optional<ModuleId> module, bool isShift) {
  this->soleOnRelease.reset();

  if (!module) {
    if (!isShift) {
      this->set({});
    }

    return;
  }

  if (isShift) {
    std::set<ModuleId> modules = this->focused;

    if (!modules.erase(*module)) {
      modules.insert(*module);
    }

    this->set(std::move(modules));
  } else if (!this->focused.contains(*module)) {
    this->set({ *module });
  } else if (this->focused.size() > 1) {
    this->soleOnRelease = *module;
  }
}

void ModuleFocus::release() {
  if (this->soleOnRelease) {
    this->set({ *std::exchange(this->soleOnRelease, std::nullopt) });
  }
}

void ModuleFocus::keepGroup() {
  this->soleOnRelease.reset();
}

void ModuleFocus::startMarquee(Rml::Vector2f point) {
  this->marqueeStart = point;
  this->marqueeBase = this->focused;
  this->moveMarquee(point);
  this->marquee->SetClass("hidden", false);
}

void ModuleFocus::moveMarquee(Rml::Vector2f mouse) {
  const Rml::Vector2f from(std::min(this->marqueeStart.x, mouse.x), std::min(this->marqueeStart.y, mouse.y));
  const Rml::Vector2f to(std::max(this->marqueeStart.x, mouse.x), std::max(this->marqueeStart.y, mouse.y));

  // Рамка экранная, в dp: она не масштабируется вместе со схемой
  const Rml::Vector2f corner = this->camera.toCanvas(from);
  const Rml::Vector2f size = (to - from) / this->camera.getScale();
  std::set<ModuleId> modules = this->marqueeBase;

  this->marquee->SetProperty(Rml::PropertyId::Left, makeLength(corner.x));
  this->marquee->SetProperty(Rml::PropertyId::Top, makeLength(corner.y));
  this->marquee->SetProperty(Rml::PropertyId::Width, makeLength(size.x));
  this->marquee->SetProperty(Rml::PropertyId::Height, makeLength(size.y));

  for (const auto& [id, block] : this->scene.getBlocks()) {
    const Rml::Vector2f start = block->GetAbsoluteOffset(Rml::BoxArea::Border);
    const Rml::Vector2f end = start + block->GetBox().GetSize(Rml::BoxArea::Border);

    if (start.x <= to.x && end.x >= from.x && start.y <= to.y && end.y >= from.y) {
      modules.insert(id);
    }
  }

  this->set(std::move(modules));
}

void ModuleFocus::endMarquee() {
  this->marquee->SetClass("hidden", true);
}
