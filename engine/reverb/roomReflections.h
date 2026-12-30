#pragma once

#include <array>
#include <vector>

#include "../hall/hall.h"

// Одна стереоистория на голос Room. Точки чтения включают общий Pre-Delay.
class RoomReflections {
  public:
    explicit RoomReflections(float sampleRate);
    void reset();
    void configure(const Hall::Settings& settings, float lateFraction);
    struct Meter {
      float peak = 0, sweep = 0;
      void update(float level, float release, float step);
    };
    struct Meters { Meter early, late; };
    const Meters& getMeters() const { return meters; }
    void mix(const AudioBuffer& input, AudioBuffer& late, unsigned frames, bool measure);
    bool hasTail(bool lateTail) const;

  private:
    struct Frame { float left = 0, right = 0; };
    using Offsets = std::array<unsigned, 16>;

    Frame read(const Offsets& taps) const;
    std::vector<Frame> history;
    unsigned cursor = 0, valid = 0, remaining = 0;
    float rate;
    unsigned duration, transition = 0;
    Offsets current{}, target{};
    Frame low{};
    float pole = 0, diffusion = 0, balance = 0, targetBalance = 0;
    float lastSize = 0, lastPreDelay = 0, lastDamping = 0;
    float release;
    Meters meters{};
    bool first = true;
};
