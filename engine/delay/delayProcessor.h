#pragma once

#include "../effect/effect.h"
#include "../moduleDescriptor/moduleDescriptor.h"
#include "./delayResampler.h"

extern const ModuleDescriptor DELAY_DESCRIPTOR;
extern const ModuleDescriptor VOICE_DELAY_DESCRIPTOR;

struct DelayTime {
  float position;
  float seconds;
};

// Одно правило ограничения времени для звука и панели (D-169).
DelayTime resolveDelayTime(const TimeScale& scale, float position, bool synced, float tempo, float maximum);

class DelayProcessor final : public EffectProcessor {
  public:
    explicit DelayProcessor(bool poly);
    void prepare(float sampleRate) override;
    void reset() override;
    bool canHaveTail() const override { return true; }
    bool hasTail() const override;

  private:
    struct Line {
      std::vector<float> samples;
      size_t next = 0;
      size_t valid = 0;
      size_t quietFrames = 0;
      double current = 0;
      double target = 0;
      unsigned remaining = 0;
      bool blending = false;

      void reset();
      bool pending() const;
      void move(double frames, bool crossfade, unsigned duration);
      float read(double delay) const;
      float tap(unsigned advance, unsigned duration) const;
      void write(float value);
    };

    Line left;
    Line right;
    DelayResampler converter;
    const TimeScale& scale;
    float maximum;
    float rate = 0;
    unsigned duration = 0;
    bool resampling = false;

    void processEffect(const ProcessChunk& chunk) override;
    DelayFrame tick(DelayFrame input, float feedback, bool pingPong);
};
