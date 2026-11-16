#pragma once

#include <RmlUi/Core.h>

#include <string>

#include "../../engine/modelTypes/modelTypes.h"

/**
 * Ближайший предок с атрибутом, начиная с самого элемента. Как closest() в DOM
 */
Rml::Element* findClosest(Rml::Element* element, const char* attribute);

/**
 * Атрибут с масштабом холста у #world (D-119)
 */
inline constexpr const char* ZOOM_ATTRIBUTE = "data-zoom";

/**
 * Рамка элемента на экране, px
 */
struct ScreenBox {
  Rml::Vector2f offset;
  Rml::Vector2f size;
  float zoom = 1.0f;
};

/**
 * RmlUi отдаёт положение и размер без transform, поэтому масштаб холста (D-119) учитывается здесь:
 * рамка растягивается от угла ближайшего предка с ZOOM_ATTRIBUTE
 */
ScreenBox findScreenBox(Rml::Element* element);

std::string readText(Rml::Element* element, const char* attribute);
ModuleId readModule(Rml::Element* element);

/**
 * Длина числом: не нужно собирать текст, который RmlUi тут же разбирал бы обратно
 */
Rml::Property makeLength(float value);

Rml::Element* addElement(Rml::Element* parent, const std::string& tag, const std::string& className, const std::string& text = "");
void clearChildren(Rml::Element* element);
