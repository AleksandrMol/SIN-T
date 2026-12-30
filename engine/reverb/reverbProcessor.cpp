#include "reverbProcessor.h"

#include "../delay/delayResampler.h"
#include "../effect/effect.h"
#include "../hall/hall.h"

#include <cmath>
#include <optional>

namespace {
  enum Parameter { PRE_DELAY, DECAY, SIZE, ATTACK, DIFFUSION, DAMPING, MOD_RATE, MOD_DEPTH, MIX };

  class ReverbProcessor final : public EffectProcessor {
  public:
    ReverbProcessor() : EffectProcessor(MIX) {}

    void prepare(float sampleRate) override {
      this->release = std::exp(-1.f / (.065f * sampleRate));
      this->sweepStep = 1.f / (.45f * sampleRate);
      const float rate = std::min(sampleRate, 44100.f);
      this->resampling = sampleRate > rate;
      if (this->resampling) this->converter.prepare(sampleRate, rate);
      this->hall.emplace(rate, Hall::Settings{});
      this->reset();
    }

    void reset() override {
      if (this->hall) this->hall->reset();
      if (this->resampling) this->converter.reset();
      this->peak = this->sweep = 0;
      this->pending = 0;
      this->first = true;
    }

    bool canHaveTail() const override { return true; }
    bool hasTail() const override {
      return this->pending || (this->hall && this->hall->hasTail());
    }

  private:
    std::optional<Hall> hall;
    DelayResampler converter;
    unsigned pending = 0;
    bool resampling = false;
    bool first = true;

    float release = 0, sweepStep = 0;
    float peak = 0, sweep = 0;

    void processEffect(const ProcessChunk& chunk) override {
      this->renderWet(chunk);
      if (!chunk.readouts) {
        this->peak = this->sweep = 0;
        return;
      }

      // До Mix. Сглаженный пик не пропускает короткие отражения между кадрами GUI.
      const auto& wet = *chunk.outputs[0];
      for (uint32_t i = 0; i < chunk.frames; ++i) {
        const float level = std::max(std::abs(wet.left[i]), std::abs(wet.right[i]));
        this->peak = std::max(level, this->peak * this->release);
        if (this->peak < 1e-5f) {
          this->peak = this->sweep = 0;
        } else {
          this->sweep = std::min(1.f, this->sweep + this->sweepStep);
        }
      }
      const auto motion = this->hall->modulationMs();
      writeReadout(chunk.readouts, 0, this->peak);
      writeReadout(chunk.readouts, 1, this->sweep);
      writeReadout(chunk.readouts, 2, this->peak ? motion[0] : 0);
      writeReadout(chunk.readouts, 3, this->peak ? motion[1] : 0);
    }

    void renderWet(const ProcessChunk& chunk) {
      const auto* p = chunk.parameters;
      const auto& input = *chunk.inputs[0];
      auto& output = *chunk.outputs[0];
      // Читаем сглаженные значения по сетке движка даже при дроблении блока хостом.
      if (this->first || chunk.rampOffset == 0) {
        const auto value = [&](Parameter key) { return chunk.at(p[key], 0); };
        this->hall->configure({value(PRE_DELAY), value(DECAY), value(SIZE) * .01f,
          value(ATTACK), value(DIFFUSION) * .01f, value(DAMPING),
          value(MOD_RATE), value(MOD_DEPTH)});
        this->first = false;
      }
      if (!this->resampling) {
        std::copy_n(input.left.begin(), chunk.frames, output.left.begin());
        std::copy_n(input.right.begin(), chunk.frames, output.right.begin());
        this->hall->processBlock(output, chunk.frames);
        return;
      }

      // Сохраняем фазу каждого кадра хоста, чтобы проиграть выход в том же порядке.
      AudioBuffer internal;
      double phase[MAX_CHUNK_FRAMES];
      bool advance[MAX_CHUNK_FRAMES];
      unsigned count = 0;
      for (uint32_t i = 0; i < chunk.frames; ++i) {
        const DelayFrame frame{input.left[i], input.right[i]};
        if (this->pending) --this->pending;
        if (std::max(std::abs(frame.left), std::abs(frame.right)) > 1e-6f)
          this->pending = DelayResampler::LATENCY + 2;
        advance[i] = this->converter.pushInput(frame);
        phase[i] = this->converter.outputPhase();
        if (advance[i]) {
          const auto sample = this->converter.readInput();
          internal.left[count] = sample.left;
          internal.right[count++] = sample.right;
        }
      }
      this->hall->processBlock(internal, count);
      unsigned next = 0;
      for (uint32_t i = 0; i < chunk.frames; ++i) {
        if (advance[i]) {
          this->converter.pushOutput({internal.left[next], internal.right[next]});
          ++next;
        }
        const auto frame = this->converter.readOutput(phase[i]);
        output.left[i] = frame.left;
        output.right[i] = frame.right;
      }
    }
  };

  ParameterDescriptor knob(const char* key, const char* name, float min, float max,
                           float initial, const char* unit, PARAM_CURVE curve = PARAM_CURVE::LINEAR) {
    return {.key = key, .name = name, .minValue = min, .maxValue = max, .defaultValue = initial,
            .curve = curve, .unit = unit, .isModulatable = true};
  }
}

const ModuleDescriptor REVERB_DESCRIPTOR{
  .type = "reverb",
  .name = "Reverb",
  .inputs = {{"in", "In"}},
  .outputs = {{"out", "Out"}},
  .parameters = withEffectParameters({
    knob("preDelay", "Pre-Delay", 0, 500, 18, "ms", PARAM_CURVE::QUADRATIC),
    knob("decay", "Decay", .2f, 30, 5, "s", PARAM_CURVE::LOG),
    knob("size", "Size", 20, 200, 100, "%"),
    knob("attack", "Attack", 0, 300, 85, "ms"),
    knob("diffusion", "Diffusion", 0, 100, 80, "%"),
    knob("damping", "Damping", 500, 20000, 6800, "Hz", PARAM_CURVE::LOG),
    knob("modRate", "Mod Rate", .05f, 5, .32f, "Hz", PARAM_CURVE::LOG),
    knob("modDepth", "Mod Depth", 0, 2, .45f, "ms"),
  }, 50),
  .readouts = { { "wetPeak" }, { "sweep" }, { "motionA" }, { "motionB" } },
  .isAllowedInPoly = true,
  .createProcessor = []() -> std::unique_ptr<ModuleProcessor> { return std::make_unique<ReverbProcessor>(); },
};
