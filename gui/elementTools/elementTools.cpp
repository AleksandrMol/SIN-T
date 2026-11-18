#include "./elementTools.h"

#include <RmlUi/Core/ElementUtilities.h>

Rml::Element* findClosest(Rml::Element* element, const char* attribute) {
  for (Rml::Element* current = element; current; current = current->GetParentNode()) {
    if (current->HasAttribute(attribute)) {
      return current;
    }
  }

  return nullptr;
}

float getUnitScale(Rml::Element* element) {
  Rml::ElementDocument* document = element->GetOwnerDocument();

  // rem — размер шрифта документа
  if (document && findClosest(element, CANVAS_ATTRIBUTE)) {
    return document->GetComputedValues().font_size();
  }

  return Rml::ElementUtilities::GetDensityIndependentPixelRatio(element);
}

Rml::Vector2f findCenter(Rml::Element* element) {
  return element->GetAbsoluteOffset(Rml::BoxArea::Border) + element->GetBox().GetSize(Rml::BoxArea::Border) * 0.5f;
}

std::string readText(Rml::Element* element, const char* attribute) {
  return element->GetAttribute<Rml::String>(attribute, "");
}

ModuleId readModule(Rml::Element* element) {
  return (ModuleId)element->GetAttribute<int>("data-module", 0);
}

Rml::Property makeLength(float value) {
  return Rml::Property(value, Rml::Unit::DP);
}

Rml::Property makeCanvasLength(float value) {
  return Rml::Property(value, Rml::Unit::REM);
}

Rml::Element* addElement(Rml::Element* parent, const std::string& tag, const std::string& className, const std::string& text) {
  Rml::Element* element = parent->AppendChild(parent->GetOwnerDocument()->CreateElement(tag));

  if (!className.empty()) {
    element->SetAttribute("class", className);
  }

  if (!text.empty()) {
    element->SetInnerRML(Rml::StringUtilities::EncodeRml(text));
  }

  return element;
}

void clearChildren(Rml::Element* element) {
  while (Rml::Element* child = element->GetFirstChild()) {
    element->RemoveChild(child);
  }
}
