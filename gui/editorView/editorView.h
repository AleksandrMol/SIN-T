#pragma once

#include <RmlUi/Core.h>

#include <cstdint>
#include <functional>
#include <optional>
#include <set>
#include <string>
#include <utility>
#include <vector>

#include "../../engine/modelTypes/modelTypes.h"
#include "../canvasCamera/canvasCamera.h"
#include "../editorBackend/editorBackend.h"
#include "../editorOverlays/editorOverlays.h"
#include "../editorScene/editorScene.h"
#include "../envScreen/envScreen.h"
#include "../moduleFocus/moduleFocus.h"

class WireLayer;

/**
 * Редактор: показывает модель через EditorScene и переводит действия мыши в команды.
 * Куда смотрит холст, знает CanvasCamera, что в фокусе — ModuleFocus.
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
     * Модули в фокусе (D-117): к ним применяются действия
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
      ENV,
      LFO,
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
      Rml::Vector2f start{}; // начало в координатах экрана: от него сдвиг блоков
      Rml::Vector2f lastMouse{};
      std::vector<HeldBlock> blocks;
      float value = 0.0f; // Положение ручки: копится, чтобы тонкая настройка и ступени не терялись
      ModTarget knob{}; // Ссылки по ключу, а не номер в списке: номера меняются вместе со схемой
      RouteKey route{};
      WireDrag wire{};

      LfoShape lfoOriginal; // Форма на момент захвата узла или участка

      // Экран ENV (D-144): модуль, ручки под мышью при нажатии и та, что взята. Пока ручки несколько, выбор ждёт первого движения
      ModuleId envModule = 0;
      std::vector<ENV_HANDLE> envCandidates;
      std::optional<ENV_HANDLE> envHandle;
      std::vector<std::string> envGestures; // Параметры, у которых открыт жест хоста

      // Перетаскивание — один шаг отмены (D-122). Сброс перетаскивания закрывает шаг, в том числе когда окно закрыли посреди него
      std::optional<ActionScope> action;
    };

    Rml::ElementDocument* document;
    EditorBackend& backend;
    EditorScene scene;
    EditorOverlays overlays;
    CanvasCamera camera;
    ModuleFocus focus;

    Rml::Element* canvas;
    Rml::Element* world;
    Rml::Element* presetButton;
    Rml::Element* wireRemove;
    WireLayer* wires;
    WireLayer* draft;

    std::optional<ModuleId> graph;

    uint64_t seenRevision = UINT64_MAX;
    std::string seenStructure;
    bool isViewChanged = false;

    std::optional<WireRef> selectedWire;

    Drag drag;
    std::function<void()> requestKeyboard;
    Rml::Vector2f mouse{}; // Последнее положение мыши: Ctrl+V и Ctrl+A работают под курсором (D-125)
    Rml::Vector2f pressPoint{}; // Где нажали ЛКМ: перетаскивание RmlUi начинается уже после сдвига
    std::optional<ModuleId> hoveredEnv; // Экран ENV, на котором подсвечена ручка под мышью

    bool isPanGesture = false; // Нажатие ушло в сдвиг: клик по кнопке под мышью не срабатывает
    bool isSelectGesture = false; // Shift+ЛКМ только выделяет: ручки, кнопки и перенос не срабатывают (D-117)

    Rml::Vector2f readMouse(const Rml::Event& event) const;

    void rebuild();
    void freezeLayout();
    bool isPositionTaken(ModulePosition position) const;
    ModulePosition findFreePosition(ModulePosition start) const;

    void handleMouseDown(Rml::Event& event);

    /**
     * ПКМ открывает меню по месту (D-117): параметр, модуль или пустой холст. Фокус не меняется
     */
    void handleRightClick(Rml::Element* target, Rml::Vector2f mouse);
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
    void handleMouseMove(Rml::Event& event);
    void handleMouseUp(Rml::Event& event);
    void handleClick(Rml::Event& event);
    void handleDoubleClick(Rml::Event& event);
    void handleDragStart(Rml::Event& event);
    void handleDrag(Rml::Event& event);
    void handleDrop(Rml::Event& event);
    void handleDragEnd();
    void handleScroll(Rml::Event& event);
    /**
     * Клавиши возвращают true, если что-то могло измениться на экране: иначе кадр не нужен
     */
    bool handleKey(Rml::Event& event);
    bool handleKeyUp(Rml::Event& event);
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

    void applyLfoShape(LfoScreen* screen, LfoShape shape);

    /**
     * Ручки экрана ENV (D-144): взять ручку, подвинуть её за мышью, подсветить ручку под мышью
     */
    void startEnvDrag(Rml::Element* element);
    void takeEnvHandle(ENV_HANDLE handle);
    void moveEnvHandle(Rml::Vector2f mouse, Rml::Vector2f delta, bool isFine);
    void hoverEnv(Rml::Element* target);

    void showModuleMenu(Rml::Vector2f position, ModulePosition place);
    void showCanvasMenu(Rml::Vector2f position);
    void showModuleActions(Rml::Vector2f position, ModuleId module);
    void showParameterMenu(Rml::Vector2f position, const KnobView& view);

    /**
     * Пункт Paste. Пусто, если вставлять нечего (D-117), неактивен, если сюда вставить нельзя (D-127)
     */
    std::optional<MenuItem> makePasteItem(Rml::Vector2f position);

    /**
     * Меню добавления модуля под курсором, если он над холстом, иначе в центре холста
     */
    void showAddMenuAtMouse();

    bool isOverCanvas(Rml::Vector2f point) const;

    /**
     * Куда вставлять с клавиатуры (D-125): под курсор над холстом, иначе в центр видимой части
     */
    Rml::Vector2f getPastePoint() const;

    void copyModules(const std::set<ModuleId>& modules);

    /**
     * Часть схемы из буфера. Пусто, если буфер пуст или в нём не схема
     */
    std::optional<ModelFragment> readClipboard();
    bool canPaste(const ModelFragment& fragment) const;

    /**
     * Вставка одним шагом отмены (D-125–D-127): левый верхний угол группы в точку экрана point.
     * Вставленные модули получают фокус
     */
    void pasteModules(Rml::Vector2f point);
    void removeModules(const std::set<ModuleId>& modules);

    /**
     * Delete и Ctrl+D: выделенный провод, а если его нет, модули в фокусе. Провод и модули вместе не выделяются
     */
    void removeSelection();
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
