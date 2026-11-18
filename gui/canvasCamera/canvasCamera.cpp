#include "./canvasCamera.h"

#include <algorithm>
#include <cmath>

#include "../elementTools/elementTools.h"
#include "../gridDecorator/gridDecorator.h"

namespace {
  constexpr float PAN_WHEEL_STEP = 40.0f;
  constexpr float MIN_ZOOM = 0.3f;
  constexpr float MAX_ZOOM = 2.0f;
  constexpr float ZOOM_STEP = 1.1f;
  constexpr int LEFT_BUTTON = 0;
  constexpr int MIDDLE_BUTTON = 2;
}

CanvasCamera::CanvasCamera(Rml::ElementDocument* document) : document(document) {
  this->canvas = document->GetElementById("canvas");
  this->grid = document->GetElementById("grid");
  this->world = document->GetElementById("world");
}

void CanvasCamera::setGraph(std::optional<ModuleId> graph) {
  this->graph = graph;
}

CanvasCamera::Viewport CanvasCamera::getViewport() const {
  const auto found = this->viewports.find(this->graph);

  return found == this->viewports.end() ? Viewport{} : found->second;
}

void CanvasCamera::apply() {
  const Viewport viewport = this->getViewport();

  this->world->SetProperty(Rml::PropertyId::Left, makeLength(viewport.pan.x));
  this->world->SetProperty(Rml::PropertyId::Top, makeLength(viewport.pan.y));

  // Схема в rem, а rem — размер шрифта документа: в dp он сам идёт за масштабом окна (D-120).
  // Числом, а не текстом стиля: RmlUi разбирал бы дробь по локали хоста (D-069)
  if (viewport.zoom != this->grid->GetAttribute<float>(GRID_ZOOM_ATTRIBUTE, 1.0f)) {
    this->document->SetProperty(Rml::PropertyId::FontSize, makeLength(viewport.zoom));

    // Отступ слоя сетки — её период: с новым размером слоя сетка строится заново под новый шаг
    const float period = getGridPeriod(viewport.zoom);

    this->grid->SetAttribute(GRID_ZOOM_ATTRIBUTE, viewport.zoom);
    this->grid->SetProperty(Rml::PropertyId::PaddingRight, makeLength(period));
    this->grid->SetProperty(Rml::PropertyId::PaddingBottom, makeLength(period));
  }

  const Rml::Vector2f gridOffset = getGridOffset(viewport.pan, viewport.zoom);

  this->grid->SetProperty(Rml::PropertyId::Left, makeLength(gridOffset.x));
  this->grid->SetProperty(Rml::PropertyId::Top, makeLength(gridOffset.y));
}

float CanvasCamera::getZoom() const {
  return this->getViewport().zoom;
}

float CanvasCamera::getScale() const {
  return this->document->GetContext()->GetDensityIndependentPixelRatio();
}

Rml::Vector2f CanvasCamera::getCenter() const {
  return findCenter(this->canvas);
}

Rml::Vector2f CanvasCamera::toCanvas(Rml::Vector2f point) const {
  return (point - this->canvas->GetAbsoluteOffset(Rml::BoxArea::Padding)) / this->getScale();
}

Rml::Vector2f CanvasCamera::toWorld(Rml::Vector2f point) const {
  // Угол схемы из сдвига, а не из раскладки: несколько щелчков колеса приходят до неё, и раскладка ещё старая
  const Viewport viewport = this->getViewport();

  return (this->toCanvas(point) - viewport.pan) / viewport.zoom;
}

void CanvasCamera::panBy(Rml::Vector2f delta) {
  Viewport& viewport = this->viewports[this->graph];

  viewport.pan = viewport.pan + delta;
  this->apply();
}

void CanvasCamera::scroll(Rml::Vector2f wheel) {
  this->panBy(-wheel * PAN_WHEEL_STEP);
}

void CanvasCamera::zoomAt(Rml::Vector2f point, float factor) {
  const float before = this->getZoom();
  const float zoom = std::clamp(before * factor, MIN_ZOOM, MAX_ZOOM);
  const Rml::Vector2f fixed = this->toWorld(point);

  // Точка схемы под курсором остаётся под ним: разница уходит в сдвиг
  this->viewports[this->graph].zoom = zoom;
  this->panBy(fixed * (before - zoom));
}

void CanvasCamera::zoomSteps(Rml::Vector2f point, float steps) {
  this->zoomAt(point, std::pow(ZOOM_STEP, steps));
}

bool CanvasCamera::pressPan(int button, Rml::Vector2f mouse) {
  if (button != MIDDLE_BUTTON && !(button == LEFT_BUTTON && this->isSpaceHeld)) {
    return false;
  }

  this->pan = Pan{ .button = button, .lastMouse = mouse };

  return true;
}

void CanvasCamera::movePan(Rml::Vector2f mouse) {
  if (!this->pan) {
    return;
  }

  this->panBy((mouse - this->pan->lastMouse) / this->getScale());
  this->pan->lastMouse = mouse;
}

void CanvasCamera::releasePan(int button) {
  if (this->pan && button == this->pan->button) {
    this->pan.reset();
  }
}

bool CanvasCamera::isPanning() const {
  return this->pan.has_value();
}

void CanvasCamera::setSpaceHeld(bool isHeld) {
  this->isSpaceHeld = isHeld;
}
