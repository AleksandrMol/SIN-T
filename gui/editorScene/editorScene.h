#pragma once

#include <RmlUi/Core.h>

#include <map>
#include <optional>
#include <set>
#include <string>
#include <variant>
#include <vector>

#include "../../engine/modelTypes/modelTypes.h"
#include "../editorBackend/editorBackend.h"

class EnvScreen;
class LfoScreen;
class FilterScreen;
class DelayScreen;
class ReverbScreen;

struct ReverbScreenView {
  ModuleId module;
  ReverbScreen* screen;
  Rml::Element* balance;
  Rml::Element* modes;
};

struct DelayScreenView {
  ModuleId module;
  DelayScreen* screen;
  Rml::Element* body;
  Rml::Element* timeLabel;
  Rml::Element* left;
  Rml::Element* right;
  Rml::Element* mode;
  Rml::Element* sync;
};
class ParameterControl;
class WaveScreen;
class WireLayer;

using WireRef = std::variant<Connection, RouteKey>;

/**
 * Элемент параметра: ручка или поле (D-108). У поля ячейка — оно само
 */
struct KnobView {
  ParameterControl* knob;
  Rml::Element* cell;
  Rml::Element* valueText;
  ModuleId module;
  const ParameterDescriptor* parameter;
  std::string shownText;
  bool isShort = false; // Компактная запись для полей и ручек ENV
};

/**
 * Мини-экран блока (D-094): рисует форму по параметрам своего модуля
 */
struct ScreenView {
  WaveScreen* screen;
  ModuleId module;
  const ParameterDescriptor* wave;
  const ParameterDescriptor* phase;
};

/**
 * Экран фильтра (D-112) и переключатель крутизны: его прячут типы без крутизны (D-110)
 */
struct FilterScreenView {
  FilterScreen* screen;
  ModuleId module;
  Rml::Element* slopeSelect;
};

/**
 * Экран ENV (D-144): огибающая с узлами и ручками изгиба
 */
struct EnvScreenView {
  EnvScreen* screen;
  ModuleId module;
};

struct LfoScreenView {
  LfoScreen* screen;
  ModuleId module;
  Rml::Element* body;
  Rml::Element* modes;
  Rml::Element* polarity;
};

/**
 * Кнопка-переключатель ступенчатого параметра с двумя ступенями: Key track фильтра, BPM/MS у ENV. Включённая подсвечена
 */
struct ToggleView {
  Rml::Element* button;
  ModuleId module;
  const ParameterDescriptor* parameter;
};

/**
 * Строки матрицы (D-128, D-129): маршруты, у которых источник или цель в фокусе (пустой фокус — все),
 * по группам одного выхода источника. Группы по первому маршруту, внутри группы порядок модели
 */
std::vector<std::vector<ModRoute>> arrangeMatrix(const std::vector<ModRoute>& routes, const std::set<ModuleId>& focus);

struct RouteView {
  Rml::Element* row;
  Rml::Element* fill;
  Rml::Element* value;
  RouteKey key;
};

/**
 * Отображение модели в элементы, как render компонента: блоки, ручки, порты, провода, макросы и матрица.
 * Команд не отправляет и про мышь не знает. Какой граф показан, решает EditorView (ТЗ §8.2)
 */
class EditorScene final {
  public:
    EditorScene(Rml::ElementDocument* document, EditorBackend& backend);

    /**
     * Всё, что требует перестроить элементы. Значения параметров, глубины и положения сюда не входят:
     * они меняются на месте, поэтому ручка не пересоздаётся под мышью
     */
    std::string makeStructureKey(std::optional<ModuleId> graph) const;

    void rebuild(std::optional<ModuleId> graph);

    /**
     * Переносит значения модели на готовые элементы. heldModules ведёт мышь: их положение уйдёт в модель, когда их отпустят
     */
    void refresh(const std::set<ModuleId>& heldModules);

    /**
     * Живые указатели экранов модуляторов (D-136): только у модулей в фокусе, остальные экраны без указателя.
     * Возвращает true, если какой-то экран изменился: иначе кадр не нужен, и в простое их 0
     */
    bool refreshReadouts(const std::set<ModuleId>& focus);

    const std::vector<KnobView>& getKnobs() const;
    const std::vector<RouteView>& getRoutes() const;
    const std::map<ModuleId, Rml::Element*>& getBlocks() const;
    const std::vector<Rml::Element*>& getPorts() const;
    const std::vector<WireRef>& getWireRefs() const;

    const KnobView* findKnob(const Rml::Element* element) const;
    const KnobView* findKnob(const ModTarget& target) const;
    const KnobView* findKnobByCell(const Rml::Element* cell) const;

    /**
     * Экран ENV модуля или тот, которым является элемент. Пусто, если такого нет
     */
    void hoverLfo(Rml::Element* target, Rml::Vector2f mouse);
    const EnvScreenView* findEnvScreen(ModuleId module) const;
    const EnvScreenView* findEnvScreen(const Rml::Element* element) const;

    /**
     * Строка матрицы, в которой лежит элемент
     */
    const RouteView* findRoute(Rml::Element* element) const;

    void setBlockPosition(Rml::Element* block, ModulePosition position);

    /**
     * Матрица по фокусу (D-129): маршруты, у которых источник или цель в фокусе. Пусто — все.
     * Перестраивает только матрицу и только если фокус изменился. Возвращает true, если перестроила
     */
    bool showMatrixFor(const std::set<ModuleId>& focus);

    std::string makeSourceLabel(const ModSource& source) const;
    std::string makeTargetLabel(const ModTarget& target) const;

  private:
    EditorBackend& backend;

    Rml::Element* world;
    Rml::Element* breadcrumbs;
    Rml::Element* sources;
    Rml::Element* macroCells;
    Rml::Element* matrixRows;
    Rml::Element* matrixTitle;
    Rml::Element* presetButton;
    WireLayer* wires;

    std::optional<ModuleId> graph;
    std::string seenPresetName;

    std::map<ModuleId, ModulePosition> layout; // Авторасстановка зависит только от структуры, поэтому считается при перестройке
    std::vector<KnobView> knobs;
    std::vector<ScreenView> screens;
    std::vector<DelayScreenView> delayScreens;
    std::vector<ReverbScreenView> reverbScreens;
    std::vector<FilterScreenView> filterScreens;
    std::vector<EnvScreenView> envScreens;
    std::vector<LfoScreenView> lfoScreens;
    std::vector<ToggleView> toggles;
    std::vector<RouteView> routes;
    std::map<ModuleId, Rml::Element*> blocks;
    std::vector<Rml::Element*> ports;
    std::vector<WireRef> wireRefs;
    std::set<ModuleId> matrixFocus;

    void refreshKnob(KnobView& view);
    void refreshScreen(const ScreenView& view);
    void refreshFilterScreen(const FilterScreenView& view);
    void refreshEnvScreen(const EnvScreenView& view);
    void refreshToggle(const ToggleView& view);
    void refreshRoute(RouteView& view);

    void buildBreadcrumbs();
    void buildSources();
    void buildBlocks();
    void buildBlock(const ModuleInstance& module, ModulePosition position);
    void buildKnob(Rml::Element* parent, const ModuleInstance& module, const ParameterDescriptor& parameter, const std::string& label = {});
    void buildField(Rml::Element* parent, const ModuleInstance& module, const ParameterDescriptor& parameter, const std::string& icon, const std::string& label, const std::string& className);
    void addParameterMarks(Rml::Element* cell, const ModuleInstance& module, const ParameterDescriptor& parameter);
    void addStepButton(Rml::Element* parent, ModuleId module, const std::string& parameter, int step, const std::string& text);
    Rml::Element* buildStepSelect(Rml::Element* parent, const ModuleInstance& module, const std::string& key, std::set<std::string>& placed);
    void buildOscillatorFace(Rml::Element* body, const ModuleInstance& module);
    void buildDelayFace(Rml::Element* body, const ModuleInstance& module);
    void buildReverbFace(Rml::Element* body, const ModuleInstance& module);
    bool refreshDelay(const DelayScreenView& view);
    void buildFilterFace(Rml::Element* body, const ModuleInstance& module);
    void buildLfoFace(Rml::Element* body, const ModuleInstance& module);
    void buildEnvFace(Rml::Element* body, const ModuleInstance& module);
    void buildRemainingKnobs(Rml::Element* body, const ModuleInstance& module, const std::set<std::string>& placed);
    void buildPorts(Rml::Element* block, const ModuleInstance& module);
    Rml::Element* addPort(Rml::Element* parent, ModuleId module, const std::string& port, const std::string& className);
    void buildWires();
    void buildMacros();
    void buildMatrix();
    void buildRoute(Rml::Element* parent, const ModRoute& route, bool isLast);

    Rml::Element* findPort(ModuleId module, const std::string& port, bool isModulation, bool isInput) const;
    bool hasOffCanvasRoute(const ModuleInstance& target, const ParameterDescriptor& parameter) const;
};
