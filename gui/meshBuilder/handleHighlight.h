#pragma once

#include "../colorTools/colorTools.h"
#include "./meshBuilder.h"

/** Одинаковая подсветка узлов и ручек изгиба в ENV и Classic LFO. */
inline void drawHandleHighlight(MeshBuilder& builder, Rml::Vector2f center, float scale) {
  const auto halo = single(withAlpha(ACCENT_COLOR, 90));
  const auto lit = single(Rml::Colourb(230, 240, 255));
  builder.addRing({ .center = center, .outerRadius = 7.5f * scale, .feather = 3.0f * scale, .steps = 24 }, halo, halo);
  builder.addRing({ .center = center, .outerRadius = 4.5f * scale, .steps = 24 }, lit, lit);
}
