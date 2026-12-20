#include "./editorView.h"

#include <algorithm>
#include <cmath>
#include <limits>

#include "../../engine/preset/preset.h"
#include "../lfoScreen/lfoScreen.h"

#include "../elementTools/elementTools.h"
#include "../graphLayout/graphLayout.h"
#include "../knob/knob.h"
#include "../wireLayer/wireLayer.h"

namespace {
  // Custom доступен только после первой правки узлов Classic.
  float controlMaximum(const ModuleInstance& module, const ParameterDescriptor& parameter) {
    if (module.descriptor->type == "lfo" && parameter.key == "wave" && module.lfoShape.empty()) {
      return (float)LFO_WAVE::FLAT;
    }

    return parameter.maxValue;
  }

  constexpr float KNOB_DRAG_RANGE = 220.0f; // Столько точек мышью проходит вся шкала
  constexpr float FINE_FACTOR = 0.1f;
  constexpr int LEFT_BUTTON = 0;
  constexpr int RIGHT_BUTTON = 1;
  constexpr float WIRE_TOLERANCE = 6.0f;
  constexpr float NEW_ROUTE_DEPTH = 0.5f;
  constexpr float ENV_PICK_DISTANCE = 2.0f; // Столько dp мышь проходит, прежде чем выбрать одну из ручек на одном месте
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

  bool isFixedModule(const ModuleInstance& module) {
    return module.descriptor->role == MODULE_ROLE::OUTPUT || module.descriptor->role == MODULE_ROLE::MACROS;
  }
}

EditorView::EditorView(Rml::ElementDocument* document, EditorBackend& backend, std::function<void()> requestKeyboard)
  : document(document), backend(backend), scene(document, backend), overlays(document, requestKeyboard),
    camera(document), focus(document, this->scene, this->camera), requestKeyboard(std::move(requestKeyboard)) {
  this->canvas = document->GetElementById("canvas");
  this->world = document->GetElementById("world");
  this->presetButton = document->GetElementById("preset-button");
  this->wireRemove = document->GetElementById("wire-remove");
  this->wires = dynamic_cast<WireLayer*>(document->GetElementById("wires"));
  this->draft = dynamic_cast<WireLayer*>(document->GetElementById("draft"));

  for (const Rml::EventId id : LISTENED_EVENTS) {
    document->AddEventListener(id, this);
  }

  // Поле ввода забирает Enter себе, поэтому клавиши слушаются до него, как с capture в DOM
  document->AddEventListener(Rml::EventId::Keydown, this, true);
  document->AddEventListener(Rml::EventId::Keyup, this, true);

  this->backend.setBeforeStateReplace([this] {
    this->endDrag(false);
  });
}

EditorView::~EditorView() {
  this->backend.setBeforeStateReplace({});
  this->endDrag(false);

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
  this->camera.setGraph(graph);
  this->seenStructure.clear();
  this->seenRevision = UINT64_MAX;
  this->selectedWire.reset();
  this->focus.set({});
}

const std::set<ModuleId>& EditorView::getFocused() const {
  return this->focus.get();
}

void EditorView::setFocused(std::set<ModuleId> modules) {
  this->focus.set(std::move(modules));
}

std::string EditorView::getMessage() const {
  return this->overlays.getMessage();
}

const EditorScene& EditorView::getScene() const {
  return this->scene;
}

float EditorView::getZoom() const {
  return this->camera.getZoom();
}

void EditorView::zoomCanvas(int steps) {
  this->camera.zoomSteps(this->camera.getCenter(), (float)steps);
  this->selectWire(std::nullopt);
}

void EditorView::releaseKeys() {
  this->camera.setSpaceHeld(false);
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

  // Матрица идёт за фокусом (D-129). Пока тянут ползунок глубины, его строка должна остаться на месте
  if (this->drag.kind != DRAG_KIND::DEPTH && this->scene.showMatrixFor(this->focus.get())) {
    isChanged = true;
  }

  // Указатели идут за звуком, а не за моделью, поэтому сверяются каждый тик. Перерисовка — только если указатель сдвинулся
  if (this->scene.refreshReadouts(this->focus.get())) {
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
    this->camera.setGraph(std::nullopt);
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
  // Перестройка уничтожает элементы: начатое действие продолжать не с чем. Рамка держится за холст, он остаётся
  if (this->drag.kind != DRAG_KIND::NONE && this->drag.kind != DRAG_KIND::MARQUEE) {
    this->endDrag(false);
  }

  this->scene.rebuild(this->graph);
  this->restoreSelectedWire();
  this->camera.apply();
  this->focus.refresh();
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

/**
 * Стоит ли в этой точке блок показанного графа
 */
bool EditorView::isPositionTaken(ModulePosition position) const {
  return std::ranges::any_of(this->backend.getModel().getModules(), [&position, this](const auto& entry) {
    const ModuleInstance& module = entry.second;

    return module.owner == this->graph
      && module.position
      && std::fabs(module.position->x - position.x) < 8.0f
      && std::fabs(module.position->y - position.y) < 8.0f;
  });
}

ModulePosition EditorView::findFreePosition(ModulePosition start) const {
  ModulePosition position = start;

  while (this->isPositionTaken(position)) {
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
      this->isViewChanged |= this->handleKey(event);
      return;
    case Rml::EventId::Keyup:
      this->isViewChanged |= this->handleKeyUp(event);
      return;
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

  if (this->camera.isPanning()) {
    return;
  }

  this->isPanGesture = this->camera.pressPan(button, mouse);

  if (this->isPanGesture) {
    return;
  }

  const bool isCanvas = target == this->canvas || target == this->world;

  if (button == LEFT_BUTTON) {
    this->pressPoint = mouse;
    this->focusOnPress(target, event.GetParameter("shift_key", 0) != 0);

    if (isCanvas) {
      const auto wire = this->wires->findWire(mouse, WIRE_TOLERANCE * this->camera.getScale());

      this->selectWire(wire ? std::optional(this->scene.getWireRefs()[*wire]) : std::nullopt);
    }

    return;
  }

  if (button == RIGHT_BUTTON) {
    this->handleRightClick(target, mouse);
  }
}

void EditorView::handleRightClick(Rml::Element* target, Rml::Vector2f mouse) {
  if (Rml::Element* cell = findClosest(target, "data-parameter")) {
    if (const KnobView* view = this->scene.findKnobByCell(cell)) {
      this->showParameterMenu(mouse, *view);
      return;
    }
  }

  if (const std::optional<ModuleId> module = this->findBlockModule(target)) {
    this->showModuleActions(mouse, *module);
    return;
  }

  if (target == this->canvas || target == this->world) {
    this->showCanvasMenu(mouse);
  }
}

void EditorView::handleMouseMove(Rml::Event& event) {
  this->mouse = this->readMouse(event);

  if (this->camera.isPanning()) {
    this->camera.movePan(this->mouse);
  } else if (this->drag.kind == DRAG_KIND::NONE) {
    this->hoverEnv(event.GetTargetElement());
    this->scene.hoverLfo(event.GetTargetElement(), this->mouse);
  }
}

void EditorView::handleMouseUp(Rml::Event& event) {
  const int button = event.GetParameter("button", 0);

  this->camera.releasePan(button);

  if (button == LEFT_BUTTON) {
    this->focus.release();
  }
}

/**
 * Фокус по ЛКМ (D-117, D-121). Shift+ЛКМ по модулю только выделяет: ручки, кнопки и перенос не срабатывают
 */
void EditorView::focusOnPress(Rml::Element* target, bool isShift) {
  this->isSelectGesture = false;
  this->focus.keepGroup();

  if (!this->canvas->Contains(target)) {
    return;
  }

  const std::optional<ModuleId> module = this->findBlockModule(target);

  this->isSelectGesture = module && isShift;
  this->focus.press(module, isShift);
}

std::optional<ModuleId> EditorView::findBlockModule(Rml::Element* element) const {
  for (Rml::Element* current = element; current && current != this->world; current = current->GetParentNode()) {
    if (current->IsClassSet("block")) {
      return readModule(current);
    }
  }

  return std::nullopt;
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

  if (auto* screen = dynamic_cast<LfoScreen*>(target)) {
    if (event.GetParameter("button", 0) == 0) {
      this->applyLfoShape(screen, screen->doubleClick(this->readMouse(event)));
    }

    return;
  }

  // Ручка изгиба на экране ENV возвращает прямую (D-144)
  if (const EnvScreenView* env = this->scene.findEnvScreen(target)) {
    const ModuleInstance* module = this->backend.getModel().findModule(env->module);

    for (const ENV_HANDLE handle : env->screen->findHandles(this->readMouse(event))) {
      const ParameterDescriptor* parameter = module ? findByKey(module->descriptor->parameters, getEnvHandleParameter(handle)) : nullptr;

      if (parameter && isEnvCurveHandle(handle)) {
        this->setParameterOnce(env->module, parameter->key, this->backend.getDefaultValue(env->module, *parameter));
        break;
      }
    }

    return;
  }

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
  } else if (action == "choose-parameter") {
    this->setParameterOnce(module, readText(element, "data-key"), element->GetAttribute<int>("data-value", 0));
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
    const Rml::Vector2f center = this->camera.toWorld(this->camera.getCenter());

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
  this->focus.keepGroup();

  // Space+ЛКМ и Shift+ЛКМ: перетаскивание RmlUi всё равно начнётся, но блок и ручка не двигаются
  if (this->camera.isPanning() || this->isSelectGesture) {
    return;
  }

  this->drag.element = element;
  this->drag.start = mouse;
  this->drag.lastMouse = mouse;
  this->selectWire(std::nullopt);

  if (kind == "canvas") {
    this->drag.kind = DRAG_KIND::MARQUEE;
    this->focus.startMarquee(mouse);
  } else if (kind == "block") {
    this->startBlockDrag();
  } else if (kind == "knob") {
    if (const KnobView* view = this->scene.findKnob(element)) {
      this->drag.action.emplace(this->backend);
      this->drag.kind = DRAG_KIND::KNOB;
      this->drag.knob = { view->module, view->parameter->key };
      this->drag.value = view->knob->getValue();
      this->backend.beginGesture(view->module, view->parameter->key);
    }
  } else if (kind == "lfo") {
    this->drag.lfoOriginal = static_cast<LfoScreen*>(element)->getShape();

    if (!this->drag.lfoOriginal.empty()) {
      this->drag.action.emplace(this->backend);
      this->drag.kind = DRAG_KIND::LFO;
      this->handleDrag(event);
    }
  } else if (kind == "env") {
    this->startEnvDrag(element);

    // Путь от нажатия до начала перетаскивания тоже считается: короткий рывок не теряется
    if (this->drag.kind == DRAG_KIND::ENV) {
      this->drag.lastMouse = this->pressPoint;
      this->handleDrag(event);
    }
  } else if (kind == "wire") {
    this->startWireDrag(element);
  } else if (kind == "depth") {
    if (const RouteView* view = this->scene.findRoute(element)) {
      this->drag.action.emplace(this->backend);
      this->drag.kind = DRAG_KIND::DEPTH;
      this->drag.route = view->key;
      this->setDepthFromMouse(mouse.x);
    }
  }
}

/**
 * Берёт за мышью все выделенные блоки показанного графа: нажатие уже поставило фокус на этот блок
 */
void EditorView::startBlockDrag() {
  // Запись авторасстановки и перенос всех блоков — один шаг
  this->drag.action.emplace(this->backend);
  this->freezeLayout();
  this->drag.kind = DRAG_KIND::BLOCK;

  const auto& blocks = this->scene.getBlocks();
  const ModuleId grabbed = readModule(this->drag.element);

  if (!this->focus.get().contains(grabbed)) {
    this->focus.set({ grabbed });
  }

  for (const ModuleId module : this->focus.get()) {
    if (const auto found = blocks.find(module); found != blocks.end()) {
      this->drag.blocks.push_back({ module, found->second, this->camera.toWorld(found->second->GetAbsoluteOffset(Rml::BoxArea::Border)) });
    }
  }
}

void EditorView::handleDrag(Rml::Event& event) {
  const Rml::Vector2f mouse = this->readMouse(event);
  const Rml::Vector2f delta = mouse - this->drag.lastMouse;
  const float scale = this->camera.getScale();

  this->drag.lastMouse = mouse;

  switch (this->drag.kind) {
    case DRAG_KIND::MARQUEE:
      this->focus.moveMarquee(mouse);
      break;

    case DRAG_KIND::BLOCK: {
      const Rml::Vector2f shift = this->camera.toWorld(mouse) - this->camera.toWorld(this->drag.start);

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

    case DRAG_KIND::LFO: {
      auto* screen = static_cast<LfoScreen*>(this->drag.element);
      this->applyLfoShape(screen, screen->moveHandle(this->drag.lfoOriginal, this->pressPoint, mouse));
      break;
    }

    case DRAG_KIND::ENV:
      if (!this->drag.envHandle) {
        const Rml::Vector2f moved = mouse - this->pressPoint;

        if (std::max(std::fabs(moved.x), std::fabs(moved.y)) < ENV_PICK_DISTANCE * scale) {
          break;
        }

        // Ctrl берёт более поздний из узлов на одном месте: так Hold вытягивается из нуля
        this->takeEnvHandle(pickEnvHandle(this->drag.envCandidates, moved, event.GetParameter("ctrl_key", 0) != 0));
      }

      this->moveEnvHandle(mouse, delta, event.GetParameter("ctrl_key", 0) != 0);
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
  this->endDrag(true);
}

void EditorView::endDrag(bool isCommit) {
  switch (this->drag.kind) {
    case DRAG_KIND::BLOCK:
      // Каждый блок — своя команда, все они в шаге перетаскивания. Оборванный перенос не записывается
      if (isCommit) {
        for (const HeldBlock& block : this->drag.blocks) {
          const Rml::Vector2f offset = this->camera.toWorld(block.element->GetAbsoluteOffset(Rml::BoxArea::Border));

          this->report(this->backend.apply(SetModulePosition{ block.module, { offset.x, offset.y } }));
        }
      }

      break;

    case DRAG_KIND::MARQUEE:
      this->focus.endMarquee();
      break;

    case DRAG_KIND::KNOB:
      this->backend.endGesture(this->drag.knob.module, this->drag.knob.parameter);
      break;

    case DRAG_KIND::WIRE:
      this->clearLegalTargets();
      this->draft->clearDraft();
      break;

    case DRAG_KIND::ENV:
      for (const std::string& parameter : this->drag.envGestures) {
        this->backend.endGesture(this->drag.envModule, parameter);
      }

      if (const EnvScreenView* view = this->scene.findEnvScreen(this->drag.envModule)) {
        view->screen->setFrozen(false);
        view->screen->setHighlight(std::nullopt);
      }

      break;

    case DRAG_KIND::LFO:
      this->scene.hoverLfo(nullptr, this->mouse);
      break;

    case DRAG_KIND::DEPTH:
    case DRAG_KIND::NONE:
      break;
  }

  this->drag = {};
}

void EditorView::handleScroll(Rml::Event& event) {
  // Колесо над ручкой тоже двигает холст, ручка колесом не крутится (D-117)
  if (this->canvas->Contains(event.GetTargetElement())) {
    const float wheel = event.GetParameter("wheel_delta_y", 0.0f);

    if (event.GetParameter("ctrl_key", 0) != 0) {
      // Колесо от себя приближает, как в браузере
      this->camera.zoomSteps(this->readMouse(event), -wheel);
    } else {
      const float wheelX = event.GetParameter("wheel_delta_x", 0.0f);
      const bool isSideways = event.GetParameter("shift_key", 0) != 0;

      this->camera.scroll(isSideways ? Rml::Vector2f(wheel, wheelX) : Rml::Vector2f(wheelX, wheel));
    }

    // Крестик провода стоит в точках экрана и за схемой не едет
    this->selectWire(std::nullopt);
  }
}

bool EditorView::handleKey(Rml::Event& event) {
  const int key = event.GetParameter("key_identifier", 0);
  const bool isPromptOpen = this->overlays.isPromptOpen();

  if (key == Rml::Input::KI_ESCAPE) {
    // Сначала закрывается открытое, следующий Esc снимает фокус (D-117)
    if (this->overlays.isMenuOpen() || isPromptOpen) {
      this->overlays.hideMenu();
      this->overlays.hidePrompt();
    } else {
      this->focus.set({});
      this->selectWire(std::nullopt);
    }

    return true;
  }

  // Остальные клавиши, пока открыт ввод, принадлежат ему: текст в поле меняется
  if (isPromptOpen) {
    if (key == Rml::Input::KI_RETURN) {
      this->overlays.acceptPrompt();
    }

    return true;
  }

  // Посреди перетаскивания схема меняется под рукой: удаление и вставка ждут отпускания
  const bool isIdle = this->drag.kind == DRAG_KIND::NONE;

  if (key == Rml::Input::KI_DELETE || key == Rml::Input::KI_BACK) {
    if (isIdle) {
      this->removeSelection();
    }

    return true;
  }

  // Space только готовит сдвиг следующим нажатием мыши, на экране ничего не меняется
  if (key == Rml::Input::KI_SPACE) {
    this->camera.setSpaceHeld(true);
    return false;
  }

  if (event.GetParameter("ctrl_key", 0) == 0) {
    return false;
  }

  if (key == Rml::Input::KI_Z || key == Rml::Input::KI_Y) {
    // Ctrl+Z назад, Ctrl+Shift+Z и Ctrl+Y вперёд (D-122). Посреди перетаскивания шаг ещё не записан
    const bool isRedo = key == Rml::Input::KI_Y || event.GetParameter("shift_key", 0) != 0;

    if (!this->drag.action) {
      this->overlays.hideMenu();
      isRedo ? this->backend.redo() : this->backend.undo();
    }
  } else if (key == Rml::Input::KI_OEM_PLUS || key == Rml::Input::KI_ADD) {
    this->zoomCanvas(1);
  } else if (key == Rml::Input::KI_OEM_MINUS || key == Rml::Input::KI_SUBTRACT) {
    this->zoomCanvas(-1);
  } else if (!isIdle) {
    return false;
  } else if (key == Rml::Input::KI_C) {
    this->copyModules(this->focus.get());
  } else if (key == Rml::Input::KI_V) {
    this->overlays.hideMenu();
    this->pasteModules(this->getPastePoint());
  } else if (key == Rml::Input::KI_D) {
    // Ctrl+D удаляет, а не дублирует: так решил пользователь (D-117)
    this->removeSelection();
  } else if (key == Rml::Input::KI_A) {
    // Ctrl+A открывает меню добавления, а не выделяет всё (D-117)
    this->showAddMenuAtMouse();
  } else {
    // Ctrl+G группирует, когда появится модуль группы (D-117)
    return false;
  }

  return true;
}

bool EditorView::handleKeyUp(Rml::Event& event) {
  if (event.GetParameter("key_identifier", 0) == Rml::Input::KI_SPACE) {
    this->camera.setSpaceHeld(false);
  }

  // Отпускание меняет только текст в поле ввода, если оно открыто
  return this->overlays.isPromptOpen();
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
  const Rml::Vector2f middle = this->camera.toCanvas(this->wires->findMiddle(index));

  this->wires->selectWire(index);
  this->wireRemove->SetProperty(Rml::PropertyId::Left, makeLength(middle.x - 10.0f));
  this->wireRemove->SetProperty(Rml::PropertyId::Top, makeLength(middle.y - 10.0f));
  this->wireRemove->SetClass("hidden", false);
}

void EditorView::removeSelection() {
  if (this->selectedWire) {
    this->removeSelectedWire();
  } else {
    this->removeModules(this->focus.get());
  }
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
  const auto* module = this->backend.getModel().findModule(view.module);

  if (module) {
    const float real = std::min(toReal(*view.parameter, position), controlMaximum(*module, *view.parameter));
    this->report(this->backend.apply(SetParameter{ view.module, view.parameter->key, real }));
  }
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
    const ModuleInstance* instance = this->backend.getModel().findModule(module);
    const auto value = parseParameter(*parameter, text, instance && isTimeSynced(*parameter, instance->parameters));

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
  const int count = (int)std::lround(controlMaximum(*instance, descriptor) - descriptor.minValue) + 1;
  const int index = (int)std::lround(real - descriptor.minValue);
  const int next = ((index + step) % count + count) % count;

  this->setParameterOnce(module, parameter, descriptor.minValue + (float)next);
}

/**
 * Нажатие на экран ENV: ручки под мышью. Пусто — перетаскивания нет, блок тоже не едет
 */
void EditorView::startEnvDrag(Rml::Element* element) {
  const EnvScreenView* view = this->scene.findEnvScreen(element);

  if (!view) {
    return;
  }

  std::vector<ENV_HANDLE> candidates = view->screen->findHandles(this->pressPoint);

  if (candidates.empty()) {
    return;
  }

  // Перетаскивание — один шаг отмены, даже когда узел меняет и Decay, и Sustain
  this->drag.action.emplace(this->backend);
  this->drag.kind = DRAG_KIND::ENV;
  this->drag.envModule = view->module;
  this->drag.envCandidates = std::move(candidates);
  view->screen->setFrozen(true);

  if (this->drag.envCandidates.size() == 1) {
    this->takeEnvHandle(this->drag.envCandidates.front());
  }
}

void EditorView::takeEnvHandle(ENV_HANDLE handle) {
  const ModuleInstance* module = this->backend.getModel().findModule(this->drag.envModule);
  const ParameterDescriptor* parameter = module ? findByKey(module->descriptor->parameters, getEnvHandleParameter(handle)) : nullptr;

  if (!parameter) {
    return;
  }

  this->drag.envHandle = handle;
  this->drag.value = toNormalized(*parameter, module->parameters.at(parameter->key));
  this->drag.envGestures.push_back(parameter->key);

  if (handle == ENV_HANDLE::DECAY) {
    this->drag.envGestures.push_back("sustain");
  }

  for (const std::string& key : this->drag.envGestures) {
    this->backend.beginGesture(this->drag.envModule, key);
  }

  if (const EnvScreenView* view = this->scene.findEnvScreen(this->drag.envModule)) {
    view->screen->setHighlight(handle);
  }
}

/**
 * Узел идёт за мышью: время стадии из его места на экране, в режиме BPM ближайшая ступень (D-144).
 * Ручка изгиба копит сдвиг мыши, как ручка параметра: вверх и вниз, с Ctrl тоньше
 */
void EditorView::moveEnvHandle(Rml::Vector2f mouse, Rml::Vector2f delta, bool isFine) {
  const ModuleInstance* module = this->backend.getModel().findModule(this->drag.envModule);
  const EnvScreenView* view = this->scene.findEnvScreen(this->drag.envModule);

  if (!module || !view || !this->drag.envHandle) {
    return;
  }

  const ENV_HANDLE handle = *this->drag.envHandle;
  const ModuleId id = module->id;
  const ParameterDescriptor& parameter = *findByKey(module->descriptor->parameters, getEnvHandleParameter(handle));

  if (isEnvCurveHandle(handle)) {
    const float change = -delta.y / this->camera.getScale() / KNOB_DRAG_RANGE * getEnvCurveDirection(handle);
    const float position = std::clamp(this->drag.value + change * (isFine ? FINE_FACTOR : 1.0f), 0.0f, 1.0f);

    if (position != this->drag.value) {
      this->drag.value = position;
      this->report(this->backend.apply(SetParameter{ id, parameter.key, toReal(parameter, position) }));
    }

    return;
  }

  const EnvShape shape = readEnvShape(module->parameters, ENV_SCREEN_TEMPO);
  const Rml::Vector2f point = view->screen->toScreen(mouse);
  // Правее экрана время растёт дальше: узел утягивают за край, после отпускания масштаб покажет всё
  const float seconds = findEnvStageTime(shape, view->screen->getSpan(), handle, std::max(point.x, 0.0f));
  const float time = findTimePosition(*parameter.timeScale, seconds, shape.isSynced, ENV_SCREEN_TEMPO);
  const float sustain = std::clamp(point.y, 0.0f, 1.0f);
  const bool isTimeChanged = time != module->parameters.at(parameter.key);
  const bool isSustainChanged = handle == ENV_HANDLE::DECAY && sustain != module->parameters.at("sustain");

  if (isTimeChanged) {
    this->report(this->backend.apply(SetParameter{ id, parameter.key, time }));
  }

  if (isSustainChanged) {
    this->report(this->backend.apply(SetParameter{ id, "sustain", sustain }));
  }
}

/**
 * Подсветка ручки под мышью: видно, что её можно взять. С ушедшего экрана подсветка снимается
 */
void EditorView::hoverEnv(Rml::Element* target) {
  const EnvScreenView* view = this->scene.findEnvScreen(target);

  if (this->hoveredEnv && (!view || view->module != *this->hoveredEnv)) {
    if (const EnvScreenView* left = this->scene.findEnvScreen(*this->hoveredEnv)) {
      left->screen->setHighlight(std::nullopt);
    }

    this->hoveredEnv.reset();
  }

  if (view) {
    const std::vector<ENV_HANDLE> handles = view->screen->findHandles(this->mouse);

    view->screen->setHighlight(handles.empty() ? std::nullopt : std::optional(handles.front()));
    this->hoveredEnv = view->module;
  }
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

void EditorView::showCanvasMenu(Rml::Vector2f position) {
  MenuItems items;

  items.push_back({ "Add", [this, position] {
    const Rml::Vector2f offset = this->camera.toWorld(position);

    this->showModuleMenu(position, { offset.x, offset.y });
  }, "Ctrl+A" });

  if (auto paste = this->makePasteItem(position)) {
    items.push_back(std::move(*paste));
  }

  this->overlays.showMenu(position, std::move(items));
}

/**
 * Модуль в фокусе — действие над всеми в фокусе, иначе только над ним (D-117). ПКМ фокус не меняет
 */
void EditorView::showModuleActions(Rml::Vector2f position, ModuleId module) {
  const ModuleInstance* instance = this->backend.getModel().findModule(module);

  if (!instance) {
    return;
  }

  const bool isGroup = this->focus.get().contains(module);
  const std::set<ModuleId> modules = isGroup ? this->focus.get() : std::set<ModuleId>{ module };

  // Выход графа не копируется и не удаляется: в фокусе с ним действия касаются остальных
  const bool canEdit = std::ranges::any_of(modules, [this](ModuleId id) {
    const ModuleInstance* found = this->backend.getModel().findModule(id);

    return found && !isFixedModule(*found);
  });

  MenuItems items;

  if (isGroup) {
    items.push_back({ "Group", nullptr, "Ctrl+G", true });
  }

  items.push_back({ "Copy", [this, modules] { this->copyModules(modules); }, "Ctrl+C", !canEdit });

  if (isGroup) {
    if (auto paste = this->makePasteItem(position)) {
      items.push_back(std::move(*paste));
    }
  }

  items.push_back({ "Delete", [this, modules] { this->removeModules(modules); }, "Del", !canEdit });

  this->overlays.showMenu(position, std::move(items));
}

/**
 * Ввод числом нужен, когда мышью не попасть в значение. Сброс — к значению при загрузке (D-061)
 */
void EditorView::showParameterMenu(Rml::Vector2f position, const KnobView& view) {
  const ModuleId module = view.module;
  const ParameterDescriptor* parameter = view.parameter;
  MenuItems items;

  items.push_back({ parameter->name, nullptr });
  items.push_back({ "Enter value...", [this, module, parameter] {
    if (const KnobView* found = this->scene.findKnob(ModTarget{ module, parameter->key })) {
      this->promptKnobValue(*found);
    }
  } });
  items.push_back({ "Reset", [this, module, parameter] {
    this->setParameterOnce(module, parameter->key, this->backend.getDefaultValue(module, *parameter));
  }, "Double-click" });

  this->overlays.showMenu(position, std::move(items));
}

std::optional<MenuItem> EditorView::makePasteItem(Rml::Vector2f position) {
  const std::optional<ModelFragment> fragment = this->readClipboard();

  if (!fragment) {
    return std::nullopt;
  }

  const bool isAllowed = this->canPaste(*fragment);

  return MenuItem{ "Paste", isAllowed ? std::function<void()>([this, position] { this->pasteModules(position); }) : nullptr, "Ctrl+V", !isAllowed };
}

void EditorView::showAddMenuAtMouse() {
  const Rml::Vector2f point = this->getPastePoint();
  const Rml::Vector2f offset = this->camera.toWorld(point);

  this->showModuleMenu(point, { offset.x, offset.y });
}

bool EditorView::isOverCanvas(Rml::Vector2f point) const {
  const Rml::Vector2f corner = this->canvas->GetAbsoluteOffset(Rml::BoxArea::Border);
  const Rml::Vector2f size = this->canvas->GetBox().GetSize(Rml::BoxArea::Border);

  return point.x >= corner.x && point.y >= corner.y && point.x < corner.x + size.x && point.y < corner.y + size.y;
}

Rml::Vector2f EditorView::getPastePoint() const {
  return this->isOverCanvas(this->mouse) ? this->mouse : this->camera.getCenter();
}

// //////////////////////////////////
// // Копирование, вставка, удаление //
// //////////////////////////////////

void EditorView::copyModules(const std::set<ModuleId>& modules) {
  const SynthModel& model = this->backend.getModel();
  ModelFragment fragment = copyFragment(model, modules);

  if (fragment.modules.empty()) {
    return;
  }

  // Блок, который ставит авторасстановка, копируется на том месте, где его видно
  const auto layout = computeLayout(model, this->graph);

  for (ModuleInstance& module : fragment.modules) {
    if (!module.owner && !module.position) {
      if (const auto found = layout.find(module.id); found != layout.end()) {
        module.position = found->second;
      }
    }
  }

  this->backend.setClipboard(saveFragment(fragment));
}

std::optional<ModelFragment> EditorView::readClipboard() {
  const std::string text = this->backend.getClipboard();

  if (text.empty()) {
    return std::nullopt;
  }

  auto fragment = loadFragment(&this->backend.getRegistry(), text);

  if (!fragment || fragment->modules.empty()) {
    return std::nullopt;
  }

  return std::move(*fragment);
}

bool EditorView::canPaste(const ModelFragment& fragment) const {
  // Вложенные генераторы запрещены (D-004, D-127)
  return !this->graph || std::ranges::all_of(fragment.modules, [](const ModuleInstance& module) {
    return module.owner || module.descriptor->isAllowedInPoly;
  });
}

void EditorView::pasteModules(Rml::Vector2f point) {
  std::optional<ModelFragment> fragment = this->readClipboard();

  if (!fragment || !this->canPaste(*fragment)) {
    return;
  }

  // Левый верхний угол группы встаёт в точку, а если там уже лежит прошлая копия, группа сдвигается (D-125)
  std::vector<ModulePosition*> placed;
  ModulePosition corner = { std::numeric_limits<float>::max(), std::numeric_limits<float>::max() };

  for (ModuleInstance& module : fragment->modules) {
    if (!module.owner && module.position) {
      placed.push_back(&*module.position);
      corner = { std::min(corner.x, module.position->x), std::min(corner.y, module.position->y) };
    }
  }

  const Rml::Vector2f world = this->camera.toWorld(point);
  ModulePosition origin = { world.x, world.y };

  const auto isOccupied = [&] {
    return std::ranges::any_of(placed, [&](const ModulePosition* position) {
      return this->isPositionTaken({ origin.x + position->x - corner.x, origin.y + position->y - corner.y });
    });
  };

  while (isOccupied()) {
    origin.x += FREE_POSITION_STEP;
    origin.y += FREE_POSITION_STEP;
  }

  for (ModulePosition* position : placed) {
    *position = { origin.x + position->x - corner.x, origin.y + position->y - corner.y };
  }

  const size_t count = fragment->modules.size();
  CommandResult result;

  {
    // Запись авторасстановки и вставка — один шаг отмены
    const ActionScope action(this->backend);

    this->freezeLayout();
    result = this->backend.apply(PasteModules{ std::move(*fragment), this->graph });
  }

  if (!result || !*result) {
    this->report(result);
    return;
  }

  // Новые ID идут подряд: фокус получают модули показанного графа, когда у них появятся блоки
  std::set<ModuleId> pasted;

  for (ModuleId id = **result; id < **result + (ModuleId)count; id++) {
    const ModuleInstance* module = this->backend.getModel().findModule(id);

    if (module && module->owner == this->graph) {
      pasted.insert(id);
    }
  }

  this->selectWire(std::nullopt);
  this->update();
  this->focus.set(std::move(pasted));
}

void EditorView::removeModules(const std::set<ModuleId>& modules) {
  // Удаление группы — один шаг отмены (D-122). Выход графа остаётся
  const ActionScope action(this->backend);

  for (const ModuleId id : modules) {
    const ModuleInstance* module = this->backend.getModel().findModule(id);

    if (module && !isFixedModule(*module)) {
      this->report(this->backend.apply(RemoveModule{ id }));
    }
  }
}

void EditorView::addModule(const std::string& type, ModulePosition place) {
  // Запись авторасстановки, модуль и его место — один шаг отмены
  const ActionScope action(this->backend);

  this->freezeLayout();

  const CommandResult result = this->backend.apply(AddModule{ type, this->graph });

  if (result) {
    this->report(this->backend.apply(SetModulePosition{ **result, this->findFreePosition(place) }));
  } else {
    this->report(result);
  }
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

void EditorView::applyLfoShape(LfoScreen* screen, LfoShape shape) {
  if (!shape.empty() && shape != screen->getShape()) {
    this->report(this->backend.apply(SetLfoShape{ readModule(screen), std::move(shape) }));
  }
}
