#pragma once

#include <RmlUi/Core.h>

#include <cstdint>
#include <functional>
#include <map>
#include <optional>
#include <set>
#include <string>
#include <utility>
#include <vector>

#include "../../engine/modelTypes/modelTypes.h"
#include "../editorBackend/editorBackend.h"
#include "../editorOverlays/editorOverlays.h"
#include "../editorScene/editorScene.h"

class WireLayer;

/**
 * Редактор: показывает модель через EditorScene и переводит действия мыши в команды.
 * Состояние схемы хранится только в модели, здесь лишь её отображение (ТЗ §8.2): команда меняет модель,
 * а вид догоняет её в update, откуда бы изменение ни пришло. Как компонент, который рендерит store.
 * Окна и OpenGL не знает, поэтому проверяется тестами на пустой отрисовке
 */
class EditorView final : public Rml::EventListener {
  public:
    /**
     * requestKeyboard забирает клавиатуру у DAW: при любом нажатии кнопки мыши в окне и для ввода текста (D-116)
     */
    EditorView(Rml::ElementDocument* document, EditorBackend& backend, std::function<void()> requestKeyboard);
    ~EditorView() override;

    /**
     * Приводит вид в соответствие с моделью. Возвращает true, если кадр нужно перерисовать
     */
    bool update();

    void ProcessEvent(Rml::Event& event) override;

    /**
     * Какой граф показан: генератор или главный, если пусто
     */
    std::optional<ModuleId> getGraph() const;
    void openGraph(std::optional<ModuleId> graph);

    /**
     * Показанное сообщение об ошибке. Пусто, если его нет
     */
    std::string getMessage() const;

    const EditorScene& getScene() const;

    /**
     * Модули в фокусе (D-117): к ним применяются действия. Состояние вида, в модель не попадает
     */
    const std::set<ModuleId>& getFocused() const;

    /**
     * Ставит фокус на модули показанного графа, остальные отбрасываются
     */
    void setFocused(std::set<ModuleId> modules);

    /**
     * Масштаб показанного графа (D-119)
     */
    float getZoom() const;

    /**
     * Шаги масштаба вокруг центра холста, как Ctrl+= и Ctrl+-: steps > 0 приближает
     */
    void zoomCanvas(int steps);

    /**
     * Окно потеряло клавиатуру: отпускание клавиш уже не придёт, поэтому зажатые считаются отпущенными
     */
    void releaseKeys();

  private:
    enum class DRAG_KIND {
      NONE,
      MARQUEE,
      BLOCK,
      KNOB,
      WIRE,
      DEPTH,
    };

    /**
     * Откуда тянется провод: порт аудио либо выход модуляции
     */
    struct WireDrag {
      ModuleId module = 0;
      std::string port;
      bool isModulation = false;
      bool isInput = false;
    };

    /**
     * Блок, который переносится вместе с остальными выделенными
     */
    struct HeldBlock {
      ModuleId module = 0;
      Rml::Element* element = nullptr;
      Rml::Vector2f start{}; // в координатах схемы
    };

    struct Drag {
      DRAG_KIND kind = DRAG_KIND::NONE;
      Rml::Element* element = nullptr;
      Rml::Vector2f start{}; // начало в координатах экрана: от него рамка, а у блоков сдвиг
      Rml::Vector2f lastMouse{};
      std::vector<HeldBlock> blocks;
      std::set<ModuleId> marqueeBase; // Shift+рамка добавляет к тому, что было выделено
      float value = 0.0f; // Положение ручки: копится, чтобы тонкая настройка и ступени не терялись
      ModTarget knob{}; // Ссылки по ключу, а не номер в списке: номера меняются вместе со схемой
      RouteKey route{};
      WireDrag wire{};

      // Перетаскивание — один шаг отмены (D-122). Сброс перетаскивания закрывает шаг, в том числе когда окно закрыли посреди него
      std::optional<ActionScope> action;
    };

    Rml::ElementDocument* document;
    EditorBackend& backend;
    EditorScene scene;
    EditorOverlays overlays;

    Rml::Element* canvas;
    Rml::Element* grid;
    Rml::Element* world;
    Rml::Element* presetButton;
    Rml::Element* wireRemove;
    Rml::Element* marquee;
    WireLayer* wires;
    WireLayer* draft;

    std::optional<ModuleId> graph;
    std::map<std::optional<ModuleId>, Rml::Vector2f> pans;
    std::map<std::optional<ModuleId>, float> zooms;

    uint64_t seenRevision = UINT64_MAX;
    std::string seenStructure;
    bool isViewChanged = false;

    std::optional<WireRef> selectedWire;

    Drag drag;
    std::function<void()> requestKeyboard;
    bool isSpaceHeld = false;

    /**
     * Сдвиг холста средней кнопкой или Space+ЛКМ (D-117): идёт мимо перетаскивания RmlUi,
     * которое знает только левую кнопку и начало бы перенос блока или ручки
     */
    struct Pan {
      int button = 0;
      Rml::Vector2f lastMouse{};
    };

    std::optional<Pan> pan;
    bool isPanGesture = false; // Нажатие ушло в сдвиг: клик по кнопке под мышью не срабатывает

    std::set<ModuleId> focused;
    bool isSelectGesture = false; // Shift+ЛКМ только выделяет: ручки, кнопки и перенос не срабатывают (D-117)
    std::optional<ModuleId> soleOnRelease; // Нажатие на модуль из группы: без движения в фокусе останется только он

    float getScale() const;
    Rml::Vector2f readMouse(const Rml::Event& event) const;

    void rebuild();

    /**
     * Сдвигает схему на прокрутку показанного графа, а сетку под ней — на остаток от прокрутки
     */
    void setWorldOffset();

    /**
     * Точка экрана от угла холста, dp: так ставятся рамка выделения и крестик провода, они не масштабируются
     */
    Rml::Vector2f toCanvas(Rml::Vector2f point) const;

    /**
     * Точка экрана в координатах схемы, dp
     */
    Rml::Vector2f toWorld(Rml::Vector2f point) const;

    /**
     * Меняет масштаб в factor раз так, что точка экрана point остаётся над той же точкой схемы
     */
    void zoomAt(Rml::Vector2f point, float factor);
    void freezeLayout();
    ModulePosition findFreePosition(ModulePosition start) const;

    void handleMouseDown(Rml::Event& event);
    void focusOnPress(Rml::Element* target, bool isShift);

    /**
     * Модуль, блоку которого принадлежит элемент
     */
    std::optional<ModuleId> findBlockModule(Rml::Element* element) const;
    void startBlockDrag();

    /**
     * Конец перетаскивания. isCommit — мышь отпустили, и перенос блоков записывается; иначе его оборвала перестройка
     */
    void endDrag(bool isCommit);
    void updateMarquee(Rml::Vector2f mouse);
    void handleMouseMove(Rml::Event& event);
    void handleMouseUp(Rml::Event& event);
    void handleClick(Rml::Event& event);
    void handleDoubleClick(Rml::Event& event);
    void handleDragStart(Rml::Event& event);
    void handleDrag(Rml::Event& event);
    void handleDrop(Rml::Event& event);
    void handleDragEnd();
    void handleScroll(Rml::Event& event);
    void handleKey(Rml::Event& event);
    void handleKeyUp(Rml::Event& event);
    void panBy(Rml::Vector2f delta);
    void runAction(const std::string& action, Rml::Element* element);

    void startWireDrag(Rml::Element* element);
    void markLegalTargets();
    void clearLegalTargets();
    void finishWireDrag(Rml::Element* target);

    void restoreSelectedWire();
    void selectWire(std::optional<WireRef> wire);
    void removeSelectedWire();

    void setKnobValue(const KnobView& view, float position);
    void setParameterOnce(ModuleId module, const std::string& parameter, float real);
    void changeKnob(const KnobView& view, float delta, bool isFine);
    void promptKnobValue(const KnobView& view);
    void stepParameter(ModuleId module, const std::string& parameter, int step);
    void setDepthFromMouse(float mouseX);

    void showModuleMenu(Rml::Vector2f position, ModulePosition place);
    void showPresetMenu();
    void showRouteSourceMenu(Rml::Vector2f position);
    void showRouteTargetMenu(Rml::Vector2f position, ModSource source);

    void addModule(const std::string& type, ModulePosition place);
    void savePreset();
    void savePresetAs();
    void report(const std::expected<void, std::string>& result);
    void report(const CommandResult& result);
    void showMessage(const std::string& text);
};
