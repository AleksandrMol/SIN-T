#include "./editorView.h"

#include <algorithm>
#include <cmath>

#include "../elementTools/elementTools.h"
#include "../graphLayout/graphLayout.h"
#include "../gridDecorator/gridDecorator.h"
#include "../knob/knob.h"
#include "../wireLayer/wireLayer.h"

namespace {
  constexpr float KNOB_DRAG_RANGE = 220.0f; // Столько точек мышью проходит вся шкала
  constexpr float FINE_FACTOR = 0.1f;
  constexpr float PAN_WHEEL_STEP = 40.0f;
  constexpr float MIN_ZOOM = 0.3f;
  constexpr float MAX_ZOOM = 2.0f;
  constexpr float ZOOM_STEP = 1.1f;
  constexpr int LEFT_BUTTON = 0;
  constexpr int RIGHT_BUTTON = 1;
  constexpr int MIDDLE_BUTTON = 2;
  constexpr float WIRE_TOLERANCE = 6.0f;
  constexpr float NEW_ROUTE_DEPTH = 0.5f;
  constexpr float FREE_POSITION_STEP = 28.0f;

  constexpr Rml::EventId LISTENED_EVENTS[] = {
    Rml::EventId::Mousedown,
    Rml::EventId::Mousemove,
    Rml::EventId::Mouseup,
    Rml::EventId::Click,
    Rml::EventId::Dblclick,
    Rml::EventId::Dragstart,
    Rml::EventId::Drag,
    Rml::EventId::Dragdrop,
    Rml::EventId::Dragend,
    Rml::EventId::Mousescroll,
  };

  bool isModulator(const ModuleInstance& module) {
    return !module.descriptor->modOutputs.empty();
  }
}

EditorView::EditorView(Rml::ElementDocument* document, EditorBackend& backend, std::function<void()> requestKeyboard)
  : document(document), backend(backend), scene(document, backend), overlays(document, requestKeyboard), requestKeyboard(std::move(requestKeyboard)) {
  this->canvas = document->GetElementById("canvas");
  this->grid = document->GetElementById("grid");
  this->world = document->GetElementById("world");
  this->presetButton = document->GetElementById("preset-button");
  this->wireRemove = document->GetElementById("wire-remove");
  this->marquee = document->GetElementById("marquee");
  this->wires = dynamic_cast<WireLayer*>(document->GetElementById("wires"));
  this->draft = dynamic_cast<WireLayer*>(document->GetElementById("draft"));

  for (const Rml::EventId id : LISTENED_EVENTS) {
    document->AddEventListener(id, this);
  }

  // Поле ввода забирает Enter себе, поэтому клавиши слушаются до него, как с capture в DOM
  document->AddEventListener(Rml::EventId::Keydown, this, true);
  document->AddEventListener(Rml::EventId::Keyup, this, true);
}

EditorView::~EditorView() {
  // Окно закрыли посреди перетаскивания: незакрытый шаг заблокировал бы отмену
  this->closeAction();

  for (const Rml::EventId id : LISTENED_EVENTS) {
    this->document->RemoveEventListener(id, this);
  }

  this->document->RemoveEventListener(Rml::EventId::Keydown, this, true);
  this->document->RemoveEventListener(Rml::EventId::Keyup, this, true);
}

std::optional<ModuleId> EditorView::getGraph() const {
  return this->graph;
}

void EditorView::openGraph(std::optional<ModuleId> graph) {
  this->graph = graph;
  this->seenStructure.clear();
  this->seenRevision = UINT64_MAX;
  this->selectedWire.reset();
  this->focused.clear();
}

const std::set<ModuleId>& EditorView::getFocused() const {
  return this->focused;
}

std::string EditorView::getMessage() const {
  return this->overlays.getMessage();
}

const EditorScene& EditorView::getScene() const {
  return this->scene;
}

float EditorView::getZoom() const {
  const auto found = this->zooms.find(this->graph);

  return found == this->zooms.end() ? 1.0f : found->second;
}

void EditorView::zoomCanvas(int steps) {
  const Rml::Vector2f middle = this->canvas->GetAbsoluteOffset(Rml::BoxArea::Border) + this->canvas->GetBox().GetSize(Rml::BoxArea::Border) * 0.5f;

  this->zoomAt(middle, std::pow(ZOOM_STEP, (float)steps));
}

void EditorView::releaseKeys() {
  this->isSpaceHeld = false;
}

float EditorView::getScale() const {
  return this->document->GetContext()->GetDensityIndependentPixelRatio();
}

Rml::Vector2f EditorView::readMouse(const Rml::Event& event) const {
  return { event.GetParameter("mouse_x", 0.0f), event.GetParameter("mouse_y", 0.0f) };
}

// /////////////////////////////
// // Синхронизация с моделью //
// /////////////////////////////

bool EditorView::update() {
  bool isChanged = std::exchange(this->isViewChanged, false);

  if (this->overlays.expireMessage()) {
    isChanged = true;
  }

  const uint64_t revision = this->backend.getRevision();

  if (revision == this->seenRevision) {
    return isChanged;
  }

  this->seenRevision = revision;

  const SynthModel& model = this->backend.getModel();

  // Генератор могли удалить: новый проект, другой пресет
  if (this->graph && !model.findModule(*this->graph)) {
    this->graph.reset();
  }

  std::string structure = this->scene.makeStructureKey(this->graph);

  if (structure != this->seenStructure) {
    this->seenStructure = std::move(structure);
    this->rebuild();
  }

  std::set<ModuleId> held;

  for (const HeldBlock& block : this->drag.blocks) {
    held.insert(block.module);
  }

  this->scene.refresh(held);

  return true;
}

void EditorView::rebuild() {
  // Перестройка уничтожает элементы: начатое действие продолжать не с чем
  if (this->drag.kind != DRAG_KIND::NONE && this->drag.kind != DRAG_KIND::MARQUEE) {
    if (this->drag.kind == DRAG_KIND::KNOB) {
      this->backend.endGesture(this->drag.knob.module, this->drag.knob.parameter);
    }

    this->drag = {};
    this->draft->clearDraft();
    this->closeAction();
  }

  this->scene.rebuild(this->graph);
  this->restoreSelectedWire();
  this->setWorldOffset();

  // Блоки построены заново: фокус переносится на новые, исчезнувшие модули из него выпадают
  this->setFocused(std::move(this->focused));
}

void EditorView::setWorldOffset() {
  const Rml::Vector2f pan = this->pans[this->graph];
  const float zoom = this->getZoom();

  this->world->SetProperty(Rml::PropertyId::Left, makeLength(pan.x));
  this->world->SetProperty(Rml::PropertyId::Top, makeLength(pan.y));

  // Схема в rem, а rem — размер шрифта документа: в dp он сам идёт за масштабом окна (D-120).
  // Числом, а не текстом стиля: RmlUi разбирал бы дробь по локали хоста (D-069)
  if (zoom != this->grid->GetAttribute<float>(GRID_ZOOM_ATTRIBUTE, 1.0f)) {
    this->document->SetProperty(Rml::PropertyId::FontSize, makeLength(zoom));

    // Отступ слоя сетки — её период: с новым размером слоя сетка строится заново под новый шаг
    const float period = GRID_PERIOD_DP * zoom;

    this->grid->SetAttribute(GRID_ZOOM_ATTRIBUTE, zoom);
    this->grid->SetProperty(Rml::PropertyId::PaddingRight, makeLength(period));
    this->grid->SetProperty(Rml::PropertyId::PaddingBottom, makeLength(period));
  }

  const Rml::Vector2f gridOffset = getGridOffset(pan, zoom);

  this->grid->SetProperty(Rml::PropertyId::Left, makeLength(gridOffset.x));
  this->grid->SetProperty(Rml::PropertyId::Top, makeLength(gridOffset.y));
}

Rml::Vector2f EditorView::toWorld(Rml::Vector2f point) const {
  // Угол схемы из прокрутки, а не из раскладки: несколько щелчков колеса приходят до неё, и раскладка ещё старая
  const auto pan = this->pans.find(this->graph);
  const Rml::Vector2f origin = this->canvas->GetAbsoluteOffset(Rml::BoxArea::Padding)
    + (pan == this->pans.end() ? Rml::Vector2f(0.0f, 0.0f) : pan->second) * this->getScale();

  return (point - origin) / (this->getScale() * this->getZoom());
}

void EditorView::zoomAt(Rml::Vector2f point, float factor) {
  const float before = this->getZoom();
  const float zoom = std::clamp(before * factor, MIN_ZOOM, MAX_ZOOM);
  const Rml::Vector2f fixed = this->toWorld(point);

  // Точка схемы под курсором остаётся под ним: разница уходит в прокрутку
  this->zooms[this->graph] = zoom;
  this->panBy(fixed * (before - zoom));
  this->selectWire(std::nullopt);
}

/**
 * Записывает авторасстановку в модель: блоки, которые не двигали, не должны прыгать, когда схема изменится
 */
void EditorView::freezeLayout() {
  const SynthModel& model = this->backend.getModel();
  std::vector<SetModulePosition> commands;

  for (const auto& [id, position] : computeLayout(model, this->graph)) {
    if (!model.findModule(id)->position) {
      commands.push_back({ id, position });
    }
  }

  for (const SetModulePosition& command : commands) {
    this->report(this->backend.apply(command));
  }
}

ModulePosition EditorView::findFreePosition(ModulePosition start) const {
  const SynthModel& model = this->backend.getModel();
  ModulePosition position = start;

  const auto isTaken = [&model, &position, this] {
    return std::ranges::any_of(model.getModules(), [&position, this](const auto& entry) {
      const ModuleInstance& module = entry.second;

      return module.owner == this->graph
        && module.position
        && std::fabs(module.position->x - position.x) < 8.0f
        && std::fabs(module.position->y - position.y) < 8.0f;
    });
  };

  while (isTaken()) {
    position.x += FREE_POSITION_STEP;
    position.y += FREE_POSITION_STEP;
  }

  return position;
}

// /////////////
// // События //
// /////////////

void EditorView::ProcessEvent(Rml::Event& event) {
  switch (event.GetId()) {
    case Rml::EventId::Mousedown:
      this->handleMouseDown(event);
      break;
    case Rml::EventId::Mousemove:
      this->handleMouseMove(event);
      break;
    case Rml::EventId::Mouseup:
      this->handleMouseUp(event);
      break;
    case Rml::EventId::Click:
      this->handleClick(event);
      break;
    case Rml::EventId::Dblclick:
      this->handleDoubleClick(event);
      break;
    case Rml::EventId::Dragstart:
      this->handleDragStart(event);
      break;
    case Rml::EventId::Drag:
      this->handleDrag(event);
      break;
    case Rml::EventId::Dragdrop:
      this->handleDrop(event);
      break;
    case Rml::EventId::Dragend:
      this->handleDragEnd();
      break;
    case Rml::EventId::Mousescroll:
      this->handleScroll(event);
      break;
    case Rml::EventId::Keydown:
      this->handleKey(event);
      break;
    case Rml::EventId::Keyup:
      this->handleKeyUp(event);
      break;
    default:
      break;
  }

  this->isViewChanged = true;
}

void EditorView::handleMouseDown(Rml::Event& event) {
  Rml::Element* target = event.GetTargetElement();
  const int button = event.GetParameter("button", 0);
  const Rml::Vector2f mouse = this->readMouse(event);

  // Клавиши редактора работают после любого нажатия в окне (D-116)
  this->requestKeyboard();
  this->overlays.hideMenuOutside(target);

  if (this->pan) {
    return;
  }

  this->isPanGesture = button == MIDDLE_BUTTON || (button == LEFT_BUTTON && this->isSpaceHeld);

  // Сдвиг холста с любой точки, даже с блока или ручки (D-117)
  if (this->isPanGesture) {
    this->pan = Pan{ .button = button, .lastMouse = mouse };
    return;
  }

  const bool isCanvas = target == this->canvas || target == this->world;

  if (button == LEFT_BUTTON) {
    this->focusOnPress(target, event.GetParameter("shift_key", 0) != 0);
  }

  if (button == LEFT_BUTTON && isCanvas) {
    const auto wire = this->wires->findWire(mouse, WIRE_TOLERANCE * this->getScale());

    this->selectWire(wire ? std::optional(this->scene.getWireRefs()[*wire]) : std::nullopt);
    return;
  }

  if (button != RIGHT_BUTTON) {
    return;
  }

  if (isCanvas) {
    const Rml::Vector2f offset = this->toWorld(mouse);

    this->showModuleMenu(mouse, { offset.x, offset.y });
    return;
  }

  // Параметр можно ввести числом: мышью не всегда попасть в нужное значение
  if (Rml::Element* cell = findClosest(target, "data-parameter")) {
    if (const KnobView* view = this->scene.findKnobByCell(cell)) {
      this->promptKnobValue(*view);
    }
  }
}

void EditorView::handleMouseMove(Rml::Event& event) {
  if (!this->pan) {
    return;
  }

  const Rml::Vector2f mouse = this->readMouse(event);

  this->panBy((mouse - this->pan->lastMouse) / this->getScale());
  this->pan->lastMouse = mouse;
}

void EditorView::handleMouseUp(Rml::Event& event) {
  const int button = event.GetParameter("button", 0);

  if (this->pan && button == this->pan->button) {
    this->pan.reset();
  }

  // Нажали на модуль из группы и отпустили без движения: это выбор одного модуля
  if (button == LEFT_BUTTON && this->soleOnRelease) {
    this->setFocused({ *std::exchange(this->soleOnRelease, std::nullopt) });
  }
}

/**
 * Фокус по ЛКМ (D-117, D-121): Shift переключает модуль и больше ничего не делает,
 * пустой холст снимает фокус, а модуль из группы её сохраняет, чтобы группу можно было перенести
 */
void EditorView::focusOnPress(Rml::Element* target, bool isShift) {
  this->isSelectGesture = false;
  this->soleOnRelease.reset();

  if (!this->canvas->Contains(target)) {
    return;
  }

  const std::optional<ModuleId> module = this->findBlockModule(target);

  if (!module) {
    if (!isShift) {
      this->setFocused({});
    }

    return;
  }

  std::set<ModuleId> modules = this->focused;

  if (isShift) {
    this->isSelectGesture = true;

    if (!modules.erase(*module)) {
      modules.insert(*module);
    }

    this->setFocused(std::move(modules));
  } else if (!modules.contains(*module)) {
    this->setFocused({ *module });
  } else if (modules.size() > 1) {
    this->soleOnRelease = *module;
  }
}

void EditorView::setFocused(std::set<ModuleId> modules) {
  const auto& blocks = this->scene.getBlocks();

  std::erase_if(modules, [&blocks](ModuleId module) {
    return !blocks.contains(module);
  });

  for (const auto& [id, block] : blocks) {
    block->SetClass("focused", modules.contains(id));
  }

  this->focused = std::move(modules);
}

std::optional<ModuleId> EditorView::findBlockModule(Rml::Element* element) const {
  for (Rml::Element* current = element; current && current != this->world; current = current->GetParentNode()) {
    if (current->IsClassSet("block")) {
      return readModule(current);
    }
  }

  return std::nullopt;
}

void EditorView::panBy(Rml::Vector2f delta) {
  this->pans[this->graph] = this->pans[this->graph] + delta;
  this->setWorldOffset();
}

void EditorView::handleClick(Rml::Event& event) {
  if (this->isPanGesture || this->isSelectGesture) {
    return;
  }

  if (Rml::Element* element = findClosest(event.GetTargetElement(), "data-action")) {
    this->runAction(readText(element, "data-action"), element);
  }
}

void EditorView::handleDoubleClick(Rml::Event& event) {
  if (this->isPanGesture || this->isSelectGesture) {
    return;
  }

  Rml::Element* target = event.GetTargetElement();

  if (const KnobView* view = this->scene.findKnob(target)) {
    this->setParameterOnce(view->module, view->parameter->key, this->backend.getDefaultValue(view->module, *view->parameter));
    return;
  }

  if (findClosest(target, "data-action")) {
    return;
  }

  // Вход в генератор (D-063)
  if (Rml::Element* block = findClosest(target, "data-drag"); block && block->IsClassSet("block")) {
    const ModuleInstance* module = this->backend.getModel().findModule(readModule(block));

    if (module && module->descriptor->role == MODULE_ROLE::GENERATOR) {
      this->openGraph(module->id);
    }
  }
}

void EditorView::runAction(const std::string& action, Rml::Element* element) {
  const ModuleId module = readModule(element);
  const Rml::Vector2f below = element->GetAbsoluteOffset(Rml::BoxArea::Border) + Rml::Vector2f(0.0f, element->GetBox().GetSize(Rml::BoxArea::Border).y + 2.0f);

  if (action == "toggle") {
    const ModuleInstance* instance = this->backend.getModel().findModule(module);

    if (instance) {
      this->report(this->backend.apply(SetModuleEnabled{ module, !instance->enabled }));
    }
  } else if (action == "remove") {
    this->report(this->backend.apply(RemoveModule{ module }));
  } else if (action == "step-parameter") {
    this->stepParameter(module, readText(element, "data-key"), element->GetAttribute<int>("data-step", 0));
  } else if (action == "open") {
    this->openGraph(module);
  } else if (action == "close-graph") {
    this->openGraph(std::nullopt);
  } else if (action == "remove-wire") {
    this->removeSelectedWire();
  } else if (action == "remove-route") {
    if (const RouteView* view = this->scene.findRoute(element)) {
      this->report(this->backend.apply(RemoveRoute{ view->key.first, view->key.second }));
    }
  } else if (action == "menu") {
    this->overlays.runMenuItem((size_t)element->GetAttribute<int>("data-item", 0));
  } else if (action == "presets") {
    this->showPresetMenu();
  } else if (action == "save") {
    this->savePreset();
  } else if (action == "save-as") {
    this->savePresetAs();
  } else if (action == "add-module") {
    const Rml::Vector2f center = this->toWorld(this->canvas->GetAbsoluteOffset(Rml::BoxArea::Border) + this->canvas->GetBox().GetSize(Rml::BoxArea::Border) * 0.5f);

    this->showModuleMenu(below, { center.x - 126.0f, center.y - 60.0f });
  } else if (action == "add-route") {
    this->showRouteSourceMenu(below);
  } else if (action == "prompt-accept") {
    this->overlays.acceptPrompt();
  } else if (action == "prompt-cancel") {
    this->overlays.hidePrompt();
  }
}

void EditorView::handleDragStart(Rml::Event& event) {
  Rml::Element* element = event.GetTargetElement();
  const std::string kind = readText(element, "data-drag");
  const Rml::Vector2f mouse = this->readMouse(event);

  this->drag = {};
  this->soleOnRelease.reset();

  // Space+ЛКМ и Shift+ЛКМ: перетаскивание RmlUi всё равно начнётся, но блок и ручка не двигаются
  if (this->pan || this->isSelectGesture) {
    return;
  }

  this->drag.element = element;
  this->drag.start = mouse;
  this->drag.lastMouse = mouse;
  this->selectWire(std::nullopt);

  if (kind == "canvas") {
    this->drag.kind = DRAG_KIND::MARQUEE;
    this->drag.marqueeBase = this->focused;
    this->updateMarquee(mouse);
    this->marquee->SetClass("hidden", false);
  } else if (kind == "block") {
    this->startBlockDrag(mouse);
  } else if (kind == "knob") {
    if (const KnobView* view = this->scene.findKnob(element)) {
      this->openAction();
      this->drag.kind = DRAG_KIND::KNOB;
      this->drag.knob = { view->module, view->parameter->key };
      this->drag.value = view->knob->getValue();
      this->backend.beginGesture(view->module, view->parameter->key);
    }
  } else if (kind == "wire") {
    this->startWireDrag(element);
  } else if (kind == "depth") {
    if (const RouteView* view = this->scene.findRoute(element)) {
      this->openAction();
      this->drag.kind = DRAG_KIND::DEPTH;
      this->drag.route = view->key;
      this->setDepthFromMouse(mouse.x);
    }
  }
}

/**
 * Берёт за мышью все выделенные блоки показанного графа: нажатие уже поставило фокус на этот блок
 */
void EditorView::startBlockDrag(Rml::Vector2f mouse) {
  // Запись авторасстановки и перенос всех блоков — один шаг
  this->openAction();
  this->freezeLayout();
  this->drag.kind = DRAG_KIND::BLOCK;

  const auto& blocks = this->scene.getBlocks();
  const ModuleId grabbed = readModule(this->drag.element);

  if (!this->focused.contains(grabbed)) {
    this->setFocused({ grabbed });
  }

  for (const ModuleId module : this->focused) {
    if (const auto found = blocks.find(module); found != blocks.end()) {
      this->drag.blocks.push_back({ module, found->second, this->toWorld(found->second->GetAbsoluteOffset(Rml::BoxArea::Border)) });
    }
  }

  this->drag.start = mouse;
}

/**
 * Рамка от точки нажатия до мыши: фокус у всех блоков, которых она касается, как на рабочем столе
 */
void EditorView::updateMarquee(Rml::Vector2f mouse) {
  const Rml::Vector2f from(std::min(this->drag.start.x, mouse.x), std::min(this->drag.start.y, mouse.y));
  const Rml::Vector2f to(std::max(this->drag.start.x, mouse.x), std::max(this->drag.start.y, mouse.y));
  const Rml::Vector2f corner = (from - this->canvas->GetAbsoluteOffset(Rml::BoxArea::Padding)) / this->getScale();
  const Rml::Vector2f size = (to - from) / this->getScale();
  std::set<ModuleId> modules = this->drag.marqueeBase;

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

  this->setFocused(std::move(modules));
}

void EditorView::handleDrag(Rml::Event& event) {
  const Rml::Vector2f mouse = this->readMouse(event);
  const Rml::Vector2f delta = mouse - this->drag.lastMouse;
  const float scale = this->getScale();

  this->drag.lastMouse = mouse;

  switch (this->drag.kind) {
    case DRAG_KIND::MARQUEE:
      this->updateMarquee(mouse);
      break;

    case DRAG_KIND::BLOCK: {
      const Rml::Vector2f shift = this->toWorld(mouse) - this->toWorld(this->drag.start);

      for (const HeldBlock& block : this->drag.blocks) {
        this->scene.setBlockPosition(block.element, { block.start.x + shift.x, block.start.y + shift.y });
      }

      break;
    }

    // Shift занят выделением, поэтому тонкая настройка на Ctrl (D-121)
    case DRAG_KIND::KNOB:
      if (const KnobView* view = this->scene.findKnob(this->drag.knob)) {
        this->changeKnob(*view, -delta.y / scale / KNOB_DRAG_RANGE, event.GetParameter("ctrl_key", 0) != 0);
      }

      break;

    case DRAG_KIND::WIRE:
      this->draft->moveDraft(mouse);
      break;

    case DRAG_KIND::DEPTH:
      this->setDepthFromMouse(mouse.x);
      break;

    case DRAG_KIND::NONE:
      break;
  }
}

void EditorView::handleDrop(Rml::Event& event) {
  if (this->drag.kind == DRAG_KIND::WIRE) {
    this->finishWireDrag(event.GetTargetElement());
  }
}

void EditorView::handleDragEnd() {
  switch (this->drag.kind) {
    case DRAG_KIND::BLOCK: {
      // Блоки отпускаются по очереди: каждый — своя команда, модель меняется после всех
      const std::vector<HeldBlock> blocks = std::move(this->drag.blocks);

      this->drag.blocks.clear();

      for (const HeldBlock& block : blocks) {
        const Rml::Vector2f offset = this->toWorld(block.element->GetAbsoluteOffset(Rml::BoxArea::Border));

        this->report(this->backend.apply(SetModulePosition{ block.module, { offset.x, offset.y } }));
      }

      break;
    }

    case DRAG_KIND::MARQUEE:
      this->marquee->SetClass("hidden", true);
      break;

    case DRAG_KIND::KNOB:
      this->backend.endGesture(this->drag.knob.module, this->drag.knob.parameter);
      break;

    case DRAG_KIND::WIRE:
      this->clearLegalTargets();
      this->draft->clearDraft();
      break;

    default:
      break;
  }

  this->drag = {};
  this->closeAction();
}

void EditorView::openAction() {
  if (!this->isActionOpen) {
    this->backend.beginAction();
    this->isActionOpen = true;
  }
}

void EditorView::closeAction() {
  if (this->isActionOpen) {
    this->isActionOpen = false;
    this->backend.endAction();
  }
}

void EditorView::handleScroll(Rml::Event& event) {
  // Колесо над ручкой тоже двигает холст, ручка колесом не крутится (D-117)
  if (this->canvas->Contains(event.GetTargetElement())) {
    const float wheel = event.GetParameter("wheel_delta_y", 0.0f);

    if (event.GetParameter("ctrl_key", 0) != 0) {
      // Колесо от себя приближает, как в браузере
      this->zoomAt(this->readMouse(event), std::pow(ZOOM_STEP, -wheel));
      return;
    }

    const float wheelX = event.GetParameter("wheel_delta_x", 0.0f);
    const bool isSideways = event.GetParameter("shift_key", 0) != 0;
    const Rml::Vector2f delta = isSideways ? Rml::Vector2f(wheel, wheelX) : Rml::Vector2f(wheelX, wheel);

    // Как прокрутка страницы: колесо вниз и вправо показывает то, что ниже и правее
    this->panBy(-delta * PAN_WHEEL_STEP);
    this->selectWire(std::nullopt);
  }
}

void EditorView::handleKey(Rml::Event& event) {
  const int key = event.GetParameter("key_identifier", 0);
  const bool isPromptOpen = this->overlays.isPromptOpen();

  if (key == Rml::Input::KI_ESCAPE) {
    // Сначала закрывается открытое, следующий Esc снимает фокус (D-117)
    if (this->overlays.isMenuOpen() || isPromptOpen) {
      this->overlays.hideMenu();
      this->overlays.hidePrompt();
    } else {
      this->setFocused({});
      this->selectWire(std::nullopt);
    }
  } else if (key == Rml::Input::KI_RETURN && isPromptOpen) {
    this->overlays.acceptPrompt();
  } else if ((key == Rml::Input::KI_DELETE || key == Rml::Input::KI_BACK) && !isPromptOpen) {
    this->removeSelectedWire();
  } else if (key == Rml::Input::KI_SPACE && !isPromptOpen) {
    this->isSpaceHeld = true;
  } else if (event.GetParameter("ctrl_key", 0) != 0 && !isPromptOpen && (key == Rml::Input::KI_Z || key == Rml::Input::KI_Y)) {
    // Ctrl+Z назад, Ctrl+Shift+Z и Ctrl+Y вперёд (D-122). Посреди перетаскивания шаг ещё не записан
    const bool isRedo = key == Rml::Input::KI_Y || event.GetParameter("shift_key", 0) != 0;

    if (!this->isActionOpen) {
      this->overlays.hideMenu();
      isRedo ? this->backend.redo() : this->backend.undo();
    }
  } else if (event.GetParameter("ctrl_key", 0) != 0 && !isPromptOpen) {
    const bool isIn = key == Rml::Input::KI_OEM_PLUS || key == Rml::Input::KI_ADD;
    const bool isOut = key == Rml::Input::KI_OEM_MINUS || key == Rml::Input::KI_SUBTRACT;

    if (isIn || isOut) {
      this->zoomCanvas(isIn ? 1 : -1);
    }
  }
}

void EditorView::handleKeyUp(Rml::Event& event) {
  if (event.GetParameter("key_identifier", 0) == Rml::Input::KI_SPACE) {
    this->isSpaceHeld = false;
  }
}

// /////////////
// // Провода //
// /////////////

void EditorView::startWireDrag(Rml::Element* element) {
  this->drag.kind = DRAG_KIND::WIRE;
  this->drag.wire = {
    .module = readModule(element),
    .port = readText(element, "data-port"),
    .isModulation = element->IsClassSet("modulation"),
    .isInput = element->IsClassSet("input"),
  };
  this->draft->setDraft(element, this->drag.wire.isModulation ? WIRE_KIND::MODULATION : WIRE_KIND::AUDIO);
  this->markLegalTargets();
}

/**
 * Подсвечивает, куда провод можно отпустить: правила те же, что у команды, поэтому вид не расходится с моделью
 */
void EditorView::markLegalTargets() {
  const SynthModel& model = this->backend.getModel();
  const WireDrag& wire = this->drag.wire;

  if (wire.isModulation) {
    for (const KnobView& view : this->scene.getKnobs()) {
      view.cell->SetClass("legal", model.checkRoute({ wire.module, wire.port }, { view.module, view.parameter->key }).has_value());
    }

    return;
  }

  for (Rml::Element* port : this->scene.getPorts()) {
    if (port->IsClassSet("modulation") || port->IsClassSet("input") == wire.isInput) {
      continue;
    }

    const Connection connection = wire.isInput
      ? Connection{ readModule(port), readText(port, "data-port"), wire.module, wire.port }
      : Connection{ wire.module, wire.port, readModule(port), readText(port, "data-port") };

    port->SetClass("legal", model.checkConnection(connection).has_value());
  }
}

void EditorView::clearLegalTargets() {
  for (const KnobView& view : this->scene.getKnobs()) {
    view.cell->SetClass("legal", false);
  }

  for (Rml::Element* port : this->scene.getPorts()) {
    port->SetClass("legal", false);
  }
}

/**
 * Провод отпущен. Подсказка не обязательна: отпустить можно и на блок, если подходящий порт у него один
 */
void EditorView::finishWireDrag(Rml::Element* target) {
  const WireDrag wire = this->drag.wire;

  if (wire.isModulation) {
    Rml::Element* cell = findClosest(target, "data-parameter");

    if (cell && cell->IsClassSet("legal")) {
      this->report(this->backend.apply(AddRoute{ { { wire.module, wire.port }, { readModule(cell), readText(cell, "data-parameter") }, NEW_ROUTE_DEPTH } }));
    }

    return;
  }

  Rml::Element* port = findClosest(target, "data-port");

  if (!port || !port->IsClassSet("legal")) {
    port = nullptr;

    if (Rml::Element* block = findClosest(target, "data-drag"); block) {
      const ModuleId module = readModule(block);
      std::vector<Rml::Element*> candidates;

      for (Rml::Element* candidate : this->scene.getPorts()) {
        if (candidate->IsClassSet("legal") && readModule(candidate) == module) {
          candidates.push_back(candidate);
        }
      }

      if (candidates.size() == 1) {
        port = candidates.front();
      }
    }
  }

  if (!port) {
    return;
  }

  const Connection connection = wire.isInput
    ? Connection{ readModule(port), readText(port, "data-port"), wire.module, wire.port }
    : Connection{ wire.module, wire.port, readModule(port), readText(port, "data-port") };

  this->report(this->backend.apply(Connect{ connection }));
}

/**
 * Перестройка заново раздала проводам номера: выделение ищется по ссылке, а если провода больше нет, снимается
 */
void EditorView::restoreSelectedWire() {
  const auto& refs = this->scene.getWireRefs();
  const auto selected = this->selectedWire ? std::ranges::find(refs, *this->selectedWire) : refs.end();

  if (selected == refs.end()) {
    this->selectWire(std::nullopt);
  } else {
    this->wires->selectWire((size_t)(selected - refs.begin()));
  }
}

void EditorView::selectWire(std::optional<WireRef> wire) {
  this->selectedWire = std::move(wire);

  const auto& refs = this->scene.getWireRefs();
  const auto found = this->selectedWire ? std::ranges::find(refs, *this->selectedWire) : refs.end();

  if (found == refs.end()) {
    this->selectedWire.reset();
    this->wires->selectWire(std::nullopt);
    this->wireRemove->SetClass("hidden", true);
    return;
  }

  const size_t index = (size_t)(found - refs.begin());
  const float scale = this->getScale();
  const Rml::Vector2f middle = (this->wires->findMiddle(index) - this->canvas->GetAbsoluteOffset(Rml::BoxArea::Border)) / scale;

  this->wires->selectWire(index);
  this->wireRemove->SetProperty(Rml::PropertyId::Left, makeLength(middle.x - 10.0f));
  this->wireRemove->SetProperty(Rml::PropertyId::Top, makeLength(middle.y - 10.0f));
  this->wireRemove->SetClass("hidden", false);
}

void EditorView::removeSelectedWire() {
  if (!this->selectedWire) {
    return;
  }

  if (const auto* connection = std::get_if<Connection>(&*this->selectedWire)) {
    this->report(this->backend.apply(Disconnect{ *connection }));
  } else {
    const RouteKey& route = std::get<RouteKey>(*this->selectedWire);

    this->report(this->backend.apply(RemoveRoute{ route.first, route.second }));
  }

  this->selectWire(std::nullopt);
}

// ///////////////
// // Параметры //
// ///////////////

void EditorView::setKnobValue(const KnobView& view, float position) {
  this->report(this->backend.apply(SetParameter{ view.module, view.parameter->key, toReal(*view.parameter, position) }));
}

/**
 * Разовая правка: хост видит её отдельным жестом, как короткое движение ручки (D-067)
 */
void EditorView::setParameterOnce(ModuleId module, const std::string& parameter, float real) {
  this->backend.beginGesture(module, parameter);
  this->report(this->backend.apply(SetParameter{ module, parameter, real }));
  this->backend.endGesture(module, parameter);
}

void EditorView::changeKnob(const KnobView& view, float delta, bool isFine) {
  const float position = std::clamp(this->drag.value + delta * (isFine ? FINE_FACTOR : 1.0f), 0.0f, 1.0f);

  // Движение вбок или упор в край: пересчёт положения в реальные единицы дал бы чуть другое число и лишний шаг отмены
  if (position == this->drag.value) {
    return;
  }

  this->drag.value = position;
  this->setKnobValue(view, position);
}

void EditorView::promptKnobValue(const KnobView& view) {
  const ModuleId module = view.module;
  const ParameterDescriptor* parameter = view.parameter;

  this->overlays.showPrompt(parameter->name, view.shownText, [this, module, parameter](const std::string& text) {
    const auto value = parseParameter(*parameter, text);

    if (!value) {
      this->showMessage("Не удалось прочитать значение: " + text);
      return;
    }

    this->setParameterOnce(module, parameter->key, *value);
  });
}

/**
 * Стрелка переключателя (D-108): соседняя ступень, после последней снова первая
 */
void EditorView::stepParameter(ModuleId module, const std::string& parameter, int step) {
  // Описание берётся у модуля, а не у ручки: у кнопки Key track ручки нет
  const ModuleInstance* instance = this->backend.getModel().findModule(module);
  const ParameterDescriptor* found = instance ? findByKey(instance->descriptor->parameters, parameter) : nullptr;

  if (!found || !found->isStepped) {
    return;
  }

  const ParameterDescriptor& descriptor = *found;
  const float real = instance->parameters.at(parameter);
  const int count = (int)std::lround(descriptor.maxValue - descriptor.minValue) + 1;
  const int index = (int)std::lround(real - descriptor.minValue);
  const int next = ((index + step) % count + count) % count;

  this->setParameterOnce(module, parameter, descriptor.minValue + (float)next);
}

void EditorView::setDepthFromMouse(float mouseX) {
  const auto& list = this->backend.getModel().getRoutes();
  const auto [source, target] = this->drag.route;

  // Маршрут могли удалить из хоста, а вид об этом ещё не знает
  const bool isAlive = std::ranges::any_of(list, [&source, &target](const ModRoute& route) {
    return route.source == source && route.target == target;
  });

  if (!isAlive) {
    return;
  }

  const float left = this->drag.element->GetAbsoluteOffset(Rml::BoxArea::Border).x;
  const float width = this->drag.element->GetBox().GetSize(Rml::BoxArea::Border).x;
  const float depth = std::clamp((mouseX - left) / width * 2.0f - 1.0f, -1.0f, 1.0f);

  this->report(this->backend.apply(SetRouteDepth{ source, target, depth }));
}

// //////////
// // Меню //
// //////////

void EditorView::showModuleMenu(Rml::Vector2f position, ModulePosition place) {
  MenuItems items;

  for (const ModuleDescriptor* descriptor : this->backend.getRegistry().getAll()) {
    const bool isUserModule = descriptor->role == MODULE_ROLE::REGULAR || descriptor->role == MODULE_ROLE::GENERATOR;

    // Вложенные генераторы запрещены (D-004), а для остальных правила описаны в самом модуле
    if (!isUserModule || (this->graph && !descriptor->isAllowedInPoly)) {
      continue;
    }

    items.emplace_back(descriptor->name, [this, type = descriptor->type, place] {
      this->addModule(type, place);
    });
  }

  this->overlays.showMenu(position, std::move(items));
}

void EditorView::addModule(const std::string& type, ModulePosition place) {
  // Запись авторасстановки, модуль и его место — один шаг отмены
  this->backend.beginAction();
  this->freezeLayout();

  const CommandResult result = this->backend.apply(AddModule{ type, this->graph });

  if (result) {
    this->report(this->backend.apply(SetModulePosition{ **result, this->findFreePosition(place) }));
  } else {
    this->report(result);
  }

  this->backend.endAction();
}

void EditorView::showPresetMenu() {
  MenuItems items;

  items.emplace_back("Init", [this] {
    this->report(this->backend.loadDefaultPreset());
  });

  for (const std::string& name : this->backend.listPresets()) {
    items.emplace_back(name, [this, name] {
      this->report(this->backend.loadPreset(name));
    });
  }

  const Rml::Vector2f offset = this->presetButton->GetAbsoluteOffset(Rml::BoxArea::Border);

  this->overlays.showMenu(offset + Rml::Vector2f(0.0f, this->presetButton->GetBox().GetSize(Rml::BoxArea::Border).y + 2.0f), std::move(items));
}

void EditorView::showRouteSourceMenu(Rml::Vector2f position) {
  const SynthModel& model = this->backend.getModel();
  MenuItems items;

  items.emplace_back("Source", nullptr);

  for (const auto& [id, module] : model.getModules()) {
    if (!isModulator(module) || module.isStub()) {
      continue;
    }

    for (const ModOutputDescriptor& output : module.descriptor->modOutputs) {
      const ModSource source = { id, output.key };

      items.emplace_back(this->scene.makeSourceLabel(source), [this, source, position] {
        this->showRouteTargetMenu(position, source);
      });
    }
  }

  this->overlays.showMenu(position, std::move(items));
}

void EditorView::showRouteTargetMenu(Rml::Vector2f position, ModSource source) {
  const SynthModel& model = this->backend.getModel();
  MenuItems items;

  items.emplace_back("Target of " + this->scene.makeSourceLabel(source), nullptr);

  for (const auto& [id, module] : model.getModules()) {
    if (module.isStub()) {
      continue;
    }

    for (const ParameterDescriptor& parameter : module.descriptor->parameters) {
      const ModTarget target = { id, parameter.key };

      if (model.checkRoute(source, target)) {
        items.emplace_back(this->scene.makeTargetLabel(target), [this, source, target] {
          this->report(this->backend.apply(AddRoute{ { source, target, NEW_ROUTE_DEPTH } }));
        });
      }
    }
  }

  this->overlays.showMenu(position, std::move(items));
}

void EditorView::savePreset() {
  const std::string name = this->backend.getPresetName();

  if (name.empty()) {
    this->savePresetAs();
    return;
  }

  this->report(this->backend.savePreset(name, PRESET_WRITE::OVERWRITE));
}

void EditorView::savePresetAs() {
  this->overlays.showPrompt("Preset name", this->backend.getPresetName(), [this](const std::string& name) {
    this->report(this->backend.savePreset(name, PRESET_WRITE::CREATE));
  });
}

void EditorView::report(const std::expected<void, std::string>& result) {
  if (!result) {
    this->showMessage(result.error());
  }
}

void EditorView::report(const CommandResult& result) {
  if (!result) {
    this->showMessage(result.error());
  }
}

void EditorView::showMessage(const std::string& text) {
  this->overlays.showMessage(text);
  this->isViewChanged = true;
}
