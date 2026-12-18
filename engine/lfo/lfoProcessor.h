#pragma once

#include "../moduleDescriptor/moduleDescriptor.h"
#include "../moduleProcessor/moduleProcessor.h"

extern const ModuleDescriptor LFO_DESCRIPTOR;

inline constexpr uint32_t LFO_RATE = 1;
inline constexpr uint32_t LFO_SYNC = 2;

enum class LFO_MODE { FREE, RETRIG, ENV };

/**
 * Общий ход FREE в генераторе. Хранится у первого слота, не сбрасывается нотой.
 */
struct LfoClock {
  double phase = 0;
  double step = 0;

  void advance(float rate, bool synced, float tempo, float sampleRate);
  double at(uint32_t offset) const;
};

/**
 * Низкочастотный осциллятор, выход -1..1 или 0..1 (D-152). В главном графе у него одна фаза на всех,
 * внутри генератора — своя на каждый голос, с общим стартом FREE (D-151)
 */
class LfoProcessor : public ModuleProcessor {
  public:
    void prepare(float sampleRate) override;
    void reset() override;
    void rewind() override;
    void trigger(uint32_t offset);
    LfoClock clock;
    void process(const ProcessChunk& chunk) override;
    void modulate(const ModulationChunk& chunk) override;

  private:
    float sampleRate = 44100.0f;
    bool started = false;
    bool pending = false;
    uint32_t catchUp = 0;
    double delayProgress = 0;
    double fadeProgress = 0;
    double previousPosition = 0;
    LFO_MODE mode = LFO_MODE::FREE;
    bool hasOutput = false;
    float previousTarget = 0;
    float output = 0;
    float fadeStart = 0;
    float fade = 1;
    double phase = 0.0; // 0..1. В double, иначе на низких частотах шаг теряется при сложении
};
