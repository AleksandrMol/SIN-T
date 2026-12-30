#include "reverbProcessor.h"
#include "roomReflections.h"

#include "../delay/delayResampler.h"
#include "../effect/effect.h"
#include "../hall/hall.h"

#include <cmath>
#include <optional>

namespace {
  enum Parameter { PRE_DELAY, DECAY, SIZE, ATTACK, DIFFUSION, DAMPING, MOD_RATE, MOD_DEPTH, MIX, PAN, LEVEL, TYPE, ER_BALANCE };

  // D-178. У каждой ветки своя история, включая обе стороны ресэмплера.
  struct ReverbPath {
    void prepare(float sampleRate, bool room) {
      const float rate = std::min(sampleRate, 44100.f);
      this->resampling = sampleRate > rate;
      if (this->resampling) this->converter.prepare(sampleRate, rate);
      this->hall.emplace(rate, Hall::Settings{});
      if (room) this->early.emplace(rate);
    }

    void reset() {
      if (this->hall) this->hall->reset();
      if (this->early) this->early->reset();
      if (this->resampling) this->converter.reset();
      this->pending = 0;
    }

    bool hasTail() const {
      const bool late = this->hall && this->hall->hasTail();
      return this->pending || (this->early ? this->early->hasTail(late) : late);
    }

    std::optional<Hall> hall;
    std::optional<RoomReflections> early;
    DelayResampler converter;
    unsigned pending = 0;
    bool resampling = false;

    void processInternal(AudioBuffer& audio, unsigned frames, bool measure) {
      if (!this->early) {
        this->hall->processBlock(audio, frames);
        return;
      }
      AudioBuffer input;
      std::copy_n(audio.left.begin(), frames, input.left.begin());
      std::copy_n(audio.right.begin(), frames, input.right.begin());
      this->hall->processBlock(audio, frames);
      this->early->mix(input, audio, frames, measure);
    }

    void render(const AudioBuffer& input, AudioBuffer& output, uint32_t frames, bool measure) {
      if (!this->resampling) {
        std::copy_n(input.left.begin(), frames, output.left.begin());
        std::copy_n(input.right.begin(), frames, output.right.begin());
        this->processInternal(output, frames, measure);
        return;
      }

      // Сохраняем фазу каждого кадра хоста, чтобы проиграть выход в том же порядке.
      AudioBuffer internal;
      double phase[MAX_CHUNK_FRAMES];
      bool advance[MAX_CHUNK_FRAMES];
      unsigned count = 0;
      for (uint32_t i = 0; i < frames; ++i) {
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
      this->processInternal(internal, count, measure);
      unsigned next = 0;
      for (uint32_t i = 0; i < frames; ++i) {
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

  class ReverbProcessor final : public EffectProcessor {
  public:
    ReverbProcessor() : EffectProcessor(MIX) {}

    void prepare(float sampleRate) override {
      this->release = std::exp(-1.f / (.065f * sampleRate));
      this->sweepStep = 1.f / (.45f * sampleRate);
      this->fadeFrames = std::max(1u, (unsigned)std::lround(.01f * sampleRate));
      this->paths[0].prepare(sampleRate, false);
      this->paths[1].prepare(sampleRate, true);
      this->reset();
    }

    void reset() override {
      for (auto& path : this->paths) path.reset();
      this->active = 0;
      this->first = true;
      this->fadeLeft = 0;
      this->peak = this->sweep = 0;
    }

    bool canHaveTail() const override { return true; }
    bool hasTail() const override {
      return this->paths[this->active].hasTail() ||
        (this->fadeLeft && this->paths[1 - this->active].hasTail());
    }

  private:
    std::array<ReverbPath, 2> paths;
    unsigned active = 0, fadeFrames = 1, fadeLeft = 0;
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
      const auto motion = this->paths[this->active].hall->modulationMs();
      writeReadout(chunk.readouts, 0, this->peak);
      writeReadout(chunk.readouts, 1, this->sweep);
      writeReadout(chunk.readouts, 2, this->peak ? motion[0] : 0);
      writeReadout(chunk.readouts, 3, this->peak ? motion[1] : 0);
      const auto& room = this->paths[this->active].early;
      const auto meters = room ? room->getMeters() : RoomReflections::Meters{};
      writeReadout(chunk.readouts, 4, meters.early.peak);
      writeReadout(chunk.readouts, 5, meters.early.sweep);
      writeReadout(chunk.readouts, 6, meters.late.peak);
      writeReadout(chunk.readouts, 7, meters.late.sweep);
    }

    void renderWet(const ProcessChunk& chunk) {
      // Повторный выбор во время перехода ждёт ближайшей границы сетки после него.
      // Применяем последнее значение, не создавая третью ветку.
      if (this->first || chunk.rampOffset == 0) {
        const auto value = [&](Parameter key) { return chunk.at(chunk.parameters[key], 0); };
        const unsigned requested = value(TYPE) >= 1 ? 1 : 0;
        if (this->first) {
          this->active = requested;
          this->first = false;
        } else if (!this->fadeLeft && requested != this->active) {
          this->active = requested;
          this->paths[this->active].reset();
          this->fadeLeft = this->fadeFrames;
          this->sweep = 0;
        }
        Hall::Settings settings{value(PRE_DELAY), value(DECAY), value(SIZE) * .01f,
          value(ATTACK), value(DIFFUSION) * .01f, value(DAMPING),
          value(MOD_RATE), value(MOD_DEPTH)};
        if (this->active == 1) {
          this->paths[1].early->configure(settings, value(ER_BALANCE) * .01f);
          // При Size 20–200 % масштаб поздней сети 0,2–0,92.
          settings.size = .2f + .4f * (settings.size - .2f);
          settings.modDepthMs *= .5f;
        }
        this->paths[this->active].hall->configure(settings);
      }

      auto& output = *chunk.outputs[0];
      this->paths[this->active].render(*chunk.inputs[0], output, chunk.frames, chunk.readouts != nullptr);
      if (!this->fadeLeft) return;

      const AudioBuffer silence{};
      AudioBuffer tail;
      const unsigned frames = std::min(this->fadeLeft, chunk.frames);
      this->paths[1 - this->active].render(silence, tail, frames, false);
      for (unsigned i = 0; i < frames; ++i) {
        const float t = float(this->fadeFrames - this->fadeLeft) / this->fadeFrames;
        output.left[i] = (1 - t) * tail.left[i] + t * output.left[i];
        output.right[i] = (1 - t) * tail.right[i] + t * output.right[i];
        --this->fadeLeft;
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
  .typeVersion = 3,
  .migrations = {
    [](ParameterValues& values) { values["type"] = 0; },
    [](ParameterValues& values) {
      // В версии 2 Room воспроизводил только поздний хвост.
      if (values.contains("type") && values.at("type") == 1) values["erBalance"] = 100;
    },
  },
  .inputs = {{"in", "In"}},
  .outputs = {{"out", "Out"}},
  .parameters = [] {
    auto parameters = withEffectParameters({
      knob("preDelay", "Pre-Delay", 0, 500, 18, "ms", PARAM_CURVE::QUADRATIC),
      knob("decay", "Decay", .2f, 30, 5, "s", PARAM_CURVE::LOG),
      knob("size", "Size", 20, 200, 100, "%"),
      knob("attack", "Attack", 0, 300, 85, "ms"),
      knob("diffusion", "Diffusion", 0, 100, 80, "%"),
      knob("damping", "Damping", 500, 20000, 6800, "Hz", PARAM_CURVE::LOG),
      knob("modRate", "Mod Rate", .05f, 5, .32f, "Hz", PARAM_CURVE::LOG),
      knob("modDepth", "Mod Depth", 0, 2, .45f, "ms"),
    }, 50);
    // Сохраняем прежний порядок всех одиннадцати параметров.
    parameters.push_back({ .key = "type", .name = "Type", .minValue = 0, .maxValue = 1,
      .defaultValue = 0, .isStepped = true, .choices = { "Hall", "Room" } });
    parameters.push_back(knob("erBalance", "ER Balance", 0, 100, 50, "%"));
    return parameters;
  }(),
  .readouts = { { "wetPeak" }, { "sweep" }, { "motionA" }, { "motionB" },
                { "earlyPeak" }, { "earlySweep" }, { "latePeak" }, { "lateSweep" } },
  .isAllowedInPoly = true,
  .createProcessor = []() -> std::unique_ptr<ModuleProcessor> { return std::make_unique<ReverbProcessor>(); },
};
