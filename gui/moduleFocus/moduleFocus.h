#pragma once

#include <RmlUi/Core.h>

#include <optional>
#include <set>

#include "../../engine/modelTypes/modelTypes.h"

class CanvasCamera;
class EditorScene;

/**
 * Модули в фокусе (D-117, D-121): к ним применяются действия. Как выделение файлов на рабочем столе:
 * клик, Shift+клик и рамка. Состояние вида, в модель не попадает. Блоки берёт у EditorScene
 */
class ModuleFocus final {
  public:
    ModuleFocus(Rml::ElementDocument* document, const EditorScene& scene, const CanvasCamera& camera);

    const std::set<ModuleId>& get() const;

    /**
     * Ставит фокус на модули показанного графа, остальные отбрасываются
     */
    void set(std::set<ModuleId> modules);

    /**
     * Блоки построены заново: фокус переносится на новые, исчезнувшие модули из него выпадают
     */
    void refresh();

    /**
     * ЛКМ по холсту: по блоку модуля или по пустому месту, если module пусто.
     * Shift переключает модуль, пустой холст снимает фокус, а модуль из группы её сохраняет, чтобы группу можно было перенести
     */
    void press(std::optional<ModuleId> module, bool isShift);

    /**
     * ЛКМ отпустили: если нажимали на модуль из группы и не двигали, в фокусе остаётся только он
     */
    void release();

    /**
     * Нажатие ушло в перенос или в другое нажатие: группа остаётся как есть
     */
    void keepGroup();

    /**
     * Рамка от точки экрана point: фокус у всех блоков, которых она касается. Shift+рамка добавляет к тому, что было
     */
    void startMarquee(Rml::Vector2f point);
    void moveMarquee(Rml::Vector2f mouse);
    void endMarquee();

  private:
    const EditorScene& scene;
    const CanvasCamera& camera;
    Rml::Element* marquee;

    std::set<ModuleId> focused;
    std::optional<ModuleId> soleOnRelease;
    Rml::Vector2f marqueeStart{};
    std::set<ModuleId> marqueeBase;
};
