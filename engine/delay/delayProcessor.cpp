#include "./delayProcessor.h"

#include <algorithm>
#include <cmath>

namespace {
  constexpr unsigned LINK = 0;
  constexpr unsigned TIME_L = 1;
  constexpr unsigned TIME_R = 2;
  constexpr unsigned SYNC = 3;
  constexpr unsigned FEEDBACK = 4;
  constexpr unsigned PING_PONG = 5;
  constexpr unsigned CROSSFADE = 6;
  constexpr unsigned MIX = 7;

  const TimeScale MAIN_TIME{ .syncKey = "sync", .minSeconds = 0.001f, .maxSeconds = 4, .oneBar = true };
  const TimeScale VOICE_TIME{ .syncKey = "sync", .minSeconds = 0.001f, .maxSeconds = 1, .oneBar = true };

  ParameterDescriptor toggle(const char* key, const char* name, bool enabled) {
    return {
      .key = key, .name = name, .minValue = 0, .maxValue = 1, .defaultValue = enabled ? 1.0f : 0.0f,
      .isStepped = true, .choices = { "Off", "On" },
    };
  }

  ParameterDescriptor timeParameter(const char* key, const char* name, const TimeScale& scale) {
    return {
      .key = key, .name = name, .minValue = 0, .maxValue = 1,
      .defaultValue = findTimePosition(scale, 0.5f, true, 120), .isModulatable = true, .timeScale = scale,
    };
  }

  template<bool poly>
  ModuleDescriptor describe(const TimeScale& scale) {
    return {
      .type = "delay",
      .name = "Delay",
      .inputs = { { "in", "In" } },
      .outputs = { { "out", "Out" } },
      .parameters = withEffectParameters({
        toggle("link", "Link", true),
        timeParameter("timeL", "Time L", scale),
        timeParameter("timeR", "Time R", scale),
        toggle("sync", "BPM", true),
        {
          .key = "feedback", .name = "Feedback", .minValue = 0, .maxValue = 100, .defaultValue = 35,
          .unit = "%", .isModulatable = true,
        },
        toggle("pingPong", "Ping-Pong", false),
        toggle("crossfade", "Crossfade", false),
      }, 50),
      .readouts = {
        { .key = "timeL", .idleValue = -1 },
        { .key = "timeR", .idleValue = -1 },
        { .key = "feedback", .idleValue = -1 },
      },
      .isAllowedInPoly = true,
      .createProcessor = []() -> std::unique_ptr<ModuleProcessor> { return std::make_unique<DelayProcessor>(poly); },
    };
  }

  float limitLoop(float value) {
    const float magnitude = std::abs(value);
    if (magnitude <= 1) {
      return value;
    }
    return std::copysign(2.0f - 1.0f / magnitude, value);
  }
}

const ModuleDescriptor DELAY_DESCRIPTOR = describe<false>(MAIN_TIME);
const ModuleDescriptor VOICE_DELAY_DESCRIPTOR = describe<true>(VOICE_TIME);

DelayProcessor::DelayProcessor(bool poly)
  : EffectProcessor(MIX), scale(poly ? VOICE_TIME : MAIN_TIME), maximum(poly ? 1 : 12) {}

void DelayProcessor::prepare(float sampleRate) {
  rate = std::min(sampleRate, 44100.0f);
  resampling = sampleRate > rate;
  duration = std::max(1u, (unsigned)std::round(rate * 0.01f));
  if (resampling) {
    converter.prepare(sampleRate, rate);
  }
  const size_t count = (size_t)std::ceil(rate * maximum) + 2;
  left.samples.resize(count);
  right.samples.resize(count);
  reset();
}

void DelayProcessor::Line::reset() {
  next = valid = remaining = 0;
  quietFrames = samples.size();
  current = target = 0;
  blending = false;
}

// Возраст последней слышимой записи в сэмплах внутренней частоты.
// Во время перехода звук может появиться с обеих позиций чтения.
bool DelayProcessor::Line::pending() const {
  return quietFrames < std::max(current, target);
}

bool DelayProcessor::hasTail() const {
  return left.pending() || right.pending();
}

void DelayProcessor::reset() {
  left.reset();
  right.reset();
  converter.reset();
}

void DelayProcessor::Line::move(double frames, bool crossfade, unsigned duration) {
  if (!current) {
    current = target = frames;
  }
  if (blending == crossfade && (frames == target || (remaining && blending))) {
    return;
  }
  target = frames;
  blending = crossfade;
  remaining = current == target ? 0 : duration;
}

float DelayProcessor::Line::read(double delay) const {
  const size_t age = (size_t)delay;
  if (age > valid) {
    return 0;
  }
  const size_t index = next >= age ? next - age : next + samples.size() - age;
  const float a = samples[index];
  const float b = age == valid ? 0 : samples[index ? index - 1 : samples.size() - 1];
  return a + (b - a) * (float)(delay - age);
}

float DelayProcessor::Line::tap(unsigned advance, unsigned duration) const {
  const float a = read(current - advance);
  if (!blending || !remaining) {
    return a;
  }
  const float weight = 1.0f - (float)remaining / duration;
  return a + weight * (read(target - advance) - a);
}

void DelayProcessor::Line::write(float value) {
  samples[next] = limitLoop(value);
  quietFrames = std::abs(value) > 1e-5f ? 0 : std::min(quietFrames + 1, samples.size());
  valid = std::min(valid + 1, samples.size());
  if (++next == samples.size()) {
    next = 0;
  }
  if (remaining) {
    if (!blending) {
      current += (target - current) / remaining;
    }
    if (!--remaining) {
      current = target;
    }
  }
}

DelayFrame DelayProcessor::tick(DelayFrame input, float feedback, bool pingPong) {
  const DelayFrame echo = { left.tap(0, duration), right.tap(0, duration) };
  // Компенсируем задержку обоих фильтров только на выходе. Период петли равен Time.
  const DelayFrame wet = resampling ? DelayFrame{
    left.tap(DelayResampler::LATENCY, duration), right.tap(DelayResampler::LATENCY, duration)
  } : echo;
  if (pingPong) {
    left.write(0.5f * (input.left + input.right) + feedback * echo.right);
    right.write(feedback * echo.left);
  } else {
    left.write(input.left + feedback * echo.left);
    right.write(input.right + feedback * echo.right);
  }
  return wet;
}

DelayTime resolveDelayTime(const TimeScale& scale, float position, bool synced, float tempo, float maximum) {
  float seconds = toSeconds(scale, position, synced, tempo);
  if (synced && seconds > maximum) {
    size_t step = findTimeStep(scale, position);
    while (step && seconds > maximum) {
      position = getTimeStepPosition(scale, --step);
      seconds = toSeconds(scale, position, true, tempo);
    }
  }
  return { position, std::clamp(seconds, scale.minSeconds, maximum) };
}

void DelayProcessor::processEffect(const ProcessChunk& chunk) {
  const auto* params = chunk.parameters;
  const bool synced = params[SYNC].end >= 0.5f;
  const bool crossfade = params[CROSSFADE].end >= 0.5f;
  const bool pingPong = params[PING_PONG].end >= 0.5f;
  const float positionL = params[TIME_L].end;
  const float positionR = params[LINK].end >= 0.5f ? positionL : params[TIME_R].end;
  writeReadout(chunk.readouts, 0, positionL);
  writeReadout(chunk.readouts, 1, positionR);
  writeReadout(chunk.readouts, 2, params[FEEDBACK].end);

  const auto framesFor = [&](float position) {
    const auto time = resolveDelayTime(scale, position, synced, chunk.voice->tempo, maximum);
    // Целый период сохраняет уровень бесконечных повторов без потерь от интерполяции.
    return std::max(1.0, std::round((double)time.seconds * rate));
  };
  const double timeL = framesFor(positionL);
  const double timeR = positionR == positionL ? timeL : framesFor(positionR);
  const AudioBuffer& input = *chunk.inputs[0];
  AudioBuffer& output = *chunk.outputs[0];
  for (uint32_t i = 0; i < chunk.frames; ++i) {
    DelayFrame frame{ input.left[i], input.right[i] };
    if (!resampling || converter.pushInput(frame)) {
      left.move(timeL, crossfade, duration);
      right.move(timeR, crossfade, duration);
      frame = tick(resampling ? converter.readInput() : frame, chunk.at(params[FEEDBACK], i) * 0.01f, pingPong);
      if (resampling) {
        converter.pushOutput(frame);
      }
    }
    if (resampling) {
      frame = converter.readOutput();
    }
    output.left[i] = frame.left;
    output.right[i] = frame.right;
  }
}
