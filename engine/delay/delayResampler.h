#pragma once

#include <cstddef>
#include <memory>
#include <vector>

struct DelayFrame {
  float left = 0;
  float right = 0;
};

// Два преобразователя на границах wet-ветки. Петля остаётся на внутренней частоте.
class DelayResampler {
  public:
    static constexpr int RADIUS = 20;
    static constexpr int LATENCY = 2 * RADIUS;

    void prepare(double hostRate, double internalRate);
    void reset();
    bool pushInput(DelayFrame input);
    DelayFrame readInput() const;
    void pushOutput(DelayFrame output);
    double outputPhase() const { return this->phase / this->host; }
    DelayFrame readOutput(double fraction) const;
    DelayFrame readOutput() const { return this->readOutput(this->outputPhase()); }

  private:
    struct Kernel;
    struct History {
      std::shared_ptr<const Kernel> kernel;
      std::vector<DelayFrame> frames;
      size_t next = 0;
      size_t remaining = 0;

      void push(DelayFrame frame);
      DelayFrame interpolate(double phase) const;
    };

    History input;
    History output;
    double rate = 0;
    double host = 0;
    double phase = 0;
};
