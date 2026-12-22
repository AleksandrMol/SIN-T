#pragma once

#include <array>
#include <vector>

/** Звуковой прототип. Настройка до запуска, на выходе только отражения. */
class Hall {
public:
  struct Settings {
    float preDelayMs = 18;
    float decaySeconds = 5;
    float size = 1;
    float attackMs = 85;
    float diffusion = 0.8f;
    float dampingHz = 6800;
    float modRateHz = 0.32f;
    float modDepthMs = 0.45f;
  };

  explicit Hall(float sampleRate, Settings settings);
  std::array<float, 2> process(float left, float right);

private:
  struct Line {
    std::vector<float> data;
    std::size_t cursor = 0;
    float push(float value);
    float read(float frames) const;
  };

  using Bus = std::array<float, 8>;
  std::array<Line, 2> input;
  std::array<std::array<Line, 8>, 4> scatter;
  std::array<Line, 8> tank;
  Bus lengths{}, gain{}, low{}, phase{}, speed{};
  float depth, pole, direct, cross;
};
