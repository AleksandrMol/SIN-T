#pragma once

#include <RmlUi/Core.h>

#include <string>

#include "../../engine/modelTypes/modelTypes.h"

/**
 * Ближайший предок с атрибутом, начиная с самого элемента. Как closest() в DOM
 */
Rml::Element* findClosest(Rml::Element* element, const char* attribute);

/**
 * Атрибут у #world: внутри него размеры в единицах холста rem (D-120)
 */
inline constexpr const char* CANVAS_ATTRIBUTE = "data-canvas";

/**
 * Сколько пикселей в единице размеров элемента: на холсте rem, он растёт с масштабом (D-120), в панелях dp.
 * Нужно тем, кто рисует сам: декораторам, ручкам, проводам
 */
float getUnitScale(Rml::Element* element);

/**
 * Центр рамки элемента в координатах окна, px
 */
Rml::Vector2f findCenter(Rml::Element* element);

std::string readText(Rml::Element* element, const char* attribute);
ModuleId readModule(Rml::Element* element);

/**
 * Длина числом: не нужно собирать текст, который RmlUi тут же разбирал бы обратно
 */
Rml::Property makeLength(float value);

/**
 * Длина в единицах холста: для блоков и всего внутри них (D-120)
 */
Rml::Property makeCanvasLength(float value);

Rml::Element* addElement(Rml::Element* parent, const std::string& tag, const std::string& className, const std::string& text = "");
void clearChildren(Rml::Element* element);
