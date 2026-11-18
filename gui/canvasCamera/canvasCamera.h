#pragma once

#include <RmlUi/Core.h>

#include <map>
#include <optional>

#include "../../engine/modelTypes/modelTypes.h"

/**
 * Куда смотрит холст: сдвиг и масштаб у каждого графа свои (D-116, D-119), как прокрутка у каждой вкладки браузера.
 * Ставит схему и сетку под ними и переводит точки экрана в координаты схемы. О модели и командах не знает
 */
class CanvasCamera final {
  public:
    explicit CanvasCamera(Rml::ElementDocument* document);

    /**
     * Показанный граф: генератор или главный, если пусто. Схема встаёт на его место при apply
     */
    void setGraph(std::optional<ModuleId> graph);

    /**
     * Ставит схему на сдвиг показанного графа, а сетку под ней — на остаток от сдвига
     */
    void apply();

    float getZoom() const;

    /**
     * Сколько пикселей в dp
     */
    float getScale() const;

    /**
     * Центр холста на экране, px
     */
    Rml::Vector2f getCenter() const;

    /**
     * Точка экрана от угла холста, dp: так ставятся рамка выделения и крестик провода, они не масштабируются
     */
    Rml::Vector2f toCanvas(Rml::Vector2f point) const;

    /**
     * Точка экрана в координатах схемы, dp
     */
    Rml::Vector2f toWorld(Rml::Vector2f point) const;

    void panBy(Rml::Vector2f delta);

    /**
     * Колесо без Ctrl, в щелчках. Как прокрутка страницы: вниз и вправо показывает то, что ниже и правее
     */
    void scroll(Rml::Vector2f wheel);

    /**
     * Меняет масштаб в factor раз так, что точка экрана point остаётся над той же точкой схемы
     */
    void zoomAt(Rml::Vector2f point, float factor);

    /**
     * Шаги масштаба вокруг точки: steps > 0 приближает. Щелчок колеса и Ctrl+= — один шаг
     */
    void zoomSteps(Rml::Vector2f point, float steps);

    /**
     * Нажатие кнопки мыши. Средняя или Space+ЛКМ начинают сдвиг с любой точки, даже с блока или ручки (D-117).
     * true, если нажатие ушло в сдвиг
     */
    bool pressPan(int button, Rml::Vector2f mouse);
    void movePan(Rml::Vector2f mouse);
    void releasePan(int button);

    /**
     * Идёт сдвиг мышью: остальные жесты в это время не начинаются
     */
    bool isPanning() const;

    /**
     * Зажат ли Space: с ним ЛКМ двигает холст
     */
    void setSpaceHeld(bool isHeld);

  private:
    struct Viewport {
      Rml::Vector2f pan{};
      float zoom = 1.0f;
    };

    /**
     * Сдвиг мышью идёт мимо перетаскивания RmlUi: оно знает только левую кнопку и начало бы перенос блока или ручки
     */
    struct Pan {
      int button = 0;
      Rml::Vector2f lastMouse{};
    };

    Rml::ElementDocument* document;
    Rml::Element* canvas;
    Rml::Element* grid;
    Rml::Element* world;

    std::optional<ModuleId> graph;
    std::map<std::optional<ModuleId>, Viewport> viewports;

    std::optional<Pan> pan;
    bool isSpaceHeld = false;

    Viewport getViewport() const;
};
