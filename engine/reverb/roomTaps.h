#pragma once

#include <array>

namespace RoomTaps {
  struct Reflection {
    float ms, left, right;
  };

  // Времена при Size 100 %. Первая четвёрка слышна и при Diffusion 0.
  inline constexpr std::array<Reflection, 16> reflections{{
    { 4.3f,  .275f,  .075f }, { 6.7f,  .085f,  .245f },
    { 9.1f, -.195f, -.140f }, {13.6f,  .110f,  .192f },
    { 7.8f, -.151f, -.054f }, {11.3f,  .038f,  .159f },
    {15.9f,  .132f,  .067f }, {18.2f, -.074f, -.121f },
    {21.7f,  .100f,  .058f }, {23.1f, -.030f, -.107f },
    {26.4f, -.094f, -.039f }, {29.9f,  .053f,  .085f },
    {33.7f,  .074f,  .031f }, {38.3f, -.042f, -.065f },
    {43.1f, -.057f, -.024f }, {48.7f,  .017f,  .051f }
  }};
}
