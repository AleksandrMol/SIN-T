#pragma once

#include <array>
#include <vector>

struct AudioBuffer;

/** Память резервируется при создании, на выходе только отражения. */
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
    bool operator==(const Settings&) const = default;
  };

  explicit Hall(float sampleRate, Settings settings);
  void reset();
  /** Обрабатывает до MAX_CHUNK_FRAMES внутренних кадров на месте. */
  void processBlock(AudioBuffer& audio, unsigned frames);
  void configure(Settings settings);
  // Смещение двух линий петли в миллисекундах для экрана Reverb.
  std::array<float, 2> modulationMs() const {
    return { this->modulation[0] * 1000 / this->rate, this->modulation[2] * 1000 / this->rate };
  }
  bool hasTail() const { return this->remaining > 0; }
  std::array<float, 2> process(float left, float right);

private:
  struct Line {
    std::vector<float> data;
    std::size_t cursor = 0;
    std::size_t valid = 0;
    unsigned delay = 0, target = 0;
    void write(float value);
    void delayBlock(float* samples, unsigned frames);
    float push(float value, float blend);
    float tap(unsigned offset, float current) const;
    float read(float frames) const;
  };

  using Bus = std::array<float, 8>;
  std::array<Line, 2> input;
  std::array<std::array<Line, 8>, 4> scatter;
  std::array<Line, 8> tank;
  Bus lengths{}, targetLengths{}, gain{}, low{}, phase{}, speed{}, modulation{}, step{};
  Settings settings{};
  float rate, depth{}, pole{}, direct{}, cross{};
  unsigned position = 0, duration, remaining = 0, modulationFrame = 0;
  std::size_t inputRemaining = 0, scatterRemaining = 0, scatterHistory = 0;
  bool initialized = false;
  Bus prepareSend(float left, float right, float blend);
  std::array<float, 2> processTank(float left, float right, const Bus& send, float blend);
  void updateModulation();
  void filterTankLine(unsigned channel, float* filtered, unsigned begin, unsigned end);
  void updateTail(float left, float right, float peak);
};
