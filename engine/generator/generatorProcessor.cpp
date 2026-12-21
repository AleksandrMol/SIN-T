#include "./generatorProcessor.h"

#include <algorithm>
#include <cmath>

namespace {
  // Индексы в порядке parameters из описания
  constexpr uint32_t PARAM_PITCH_BEND_RANGE = 1;

  // Длительность быстрого затухания голоса (D-042, D-051)
  constexpr float FADE_SECONDS = 0.01f;

  // Страховка для отпущенного голоса: -100 дБ дольше 0,5 с (D-051)
  constexpr float SILENCE_LEVEL = 1e-5f;
  constexpr float SILENCE_SECONDS = 0.5f;
}

GeneratorProcessor::GeneratorProcessor()
  : velocities(MAX_VOICE_SLOTS), segmentStarts(MAX_VOICE_SLOTS), silentFrames(MAX_VOICE_SLOTS) {
  this->reserveVoices(1);
}

void GeneratorProcessor::prepare(float sampleRate) {
  this->fadeStep = 1.0f / (FADE_SECONDS * sampleRate);
  this->silenceLimit = (uint32_t)(SILENCE_SECONDS * sampleRate);

  for (ModuleSlots& voice : this->voiceSlots) {
    for (auto& [id, slot] : voice) {
      slot.processor->prepare(sampleRate);
    }
  }
}

void GeneratorProcessor::reset() {
  this->pool.clear();
}

void GeneratorProcessor::reserveVoices(uint32_t polyphony) {
  const size_t slots = (size_t)polyphony * SLOTS_PER_VOICE;

  if (slots > this->voiceSlots.size()) {
    this->voiceSlots.resize(slots);
  }
}

void GeneratorProcessor::setLimit(uint32_t polyphony) {
  this->pool.setLimit(polyphony);
}

std::vector<ModuleSlots>& GeneratorProcessor::getVoiceSlots() {
  return this->voiceSlots;
}

std::vector<float>& GeneratorProcessor::getVelocities() {
  return this->velocities;
}

std::map<ModuleId, std::vector<float>>& GeneratorProcessor::getLastOutputs() {
  return this->lastOutputs;
}

VoiceContext GeneratorProcessor::makeContext(uint32_t slot, const ParameterRamp* parameters, float pitchBend) const {
  const VoiceState& voice = this->pool.getVoices()[slot];

  return {
    .pitch = (float)voice.note.key + pitchBend * parameters[PARAM_PITCH_BEND_RANGE].end,
    .velocity = voice.velocity,
    .pitchBend = pitchBend,
    .gate = voice.stage == VOICE_STAGE::HELD,
    .isVoice = true,
  };
}

void GeneratorProcessor::noteOn(
  const NoteAddress& note,
  float velocity,
  const PlanGenerator& plan,
  uint32_t position,
  const ModulationClock& clock
) {
  const uint32_t slot = this->pool.noteOn(note, velocity);

  for (ModuleProcessor* processor : plan.subgraph->processors[slot]) {
    processor->reset();
  }

  this->velocities[slot] = velocity;
  this->silentFrames[slot] = 0;
  this->sourceGain[slot] = 1.0f;
  this->segmentStarts[slot] = position;

  // Новая нота — самая поздняя: показания теперь пишет её голос (D-137)
  VoiceContext context = this->makeContext(slot, plan.parameters, clock.pitchBend);
  context.noteOffset = position;

  startModulation(
    plan.subgraph->modulation[slot],
    context,
    clock.tempo,
    true
  );

  // Участок голоса заканчивается на границе сетки. Если нота попала на границу, участок начнётся сам
  if (position > 0) {
    this->modulateVoice(slot, plan, clock, MAX_CHUNK_FRAMES - position, PARAMETER_UPDATE::CHANGED, true);
  }
}

void GeneratorProcessor::noteOff(const NoteAddress& note, const SustainPedals& pedals) {
  this->pool.noteOff(note, pedals);
}

void GeneratorProcessor::releaseSustained(int16_t channel) {
  this->pool.releaseSustained(channel);
}

void GeneratorProcessor::choke(const NoteAddress& note) {
  this->pool.choke(note);
}

void GeneratorProcessor::modulateVoice(
  uint32_t slot,
  const PlanGenerator& plan,
  const ModulationClock& clock,
  uint32_t frames,
  PARAMETER_UPDATE update,
  bool isReadoutVoice
) {
  const VoiceModulation& modulation = plan.subgraph->modulation[slot];
  const VoiceContext context = this->makeContext(slot, plan.parameters, clock.pitchBend);

  runModulators(modulation, context, frames, clock.tempo, update, isReadoutVoice);
  updateParameters(modulation, update);
}

void GeneratorProcessor::modulateVoices(const PlanGenerator& plan, const ModulationClock& clock, PARAMETER_UPDATE update) {
  const std::vector<VoiceState>& voices = this->pool.getVoices();

  // Голос, который отдаёт значения чужим зонам и пишет показания (D-004, D-137). Тишина ниже не освобождает
  // голос, она только начинает его затухание, поэтому самый поздний голос за проход не меняется
  const int last = this->pool.findLastPressed();

  for (uint32_t slot = 0; slot < voices.size(); slot++) {
    if (voices[slot].stage == VOICE_STAGE::IDLE) {
      continue;
    }

    // Тишина считается только у отпущенных голосов. Проверка здесь, а не в process:
    // только граница сетки не зависит от буфера DAW
    if (voices[slot].stage == VOICE_STAGE::RELEASED
        && (this->silentFrames[slot] >= this->silenceLimit || this->sourceGain[slot] == 0)
        && !plan.subgraph->hasTail(slot)) {
      this->pool.startFade(slot);
    }

    this->segmentStarts[slot] = 0;
    this->modulateVoice(slot, plan, clock, MAX_CHUNK_FRAMES, update, (int)slot == last);
  }

  this->updateLastValues(*plan.subgraph, last);
}

/**
 * Обновляет значения для глобальных получателей. Когда голосов нет, значение равно 0, а показания встают в покой
 */
void GeneratorProcessor::updateLastValues(const GraphPlan& subgraph, int last) {
  if (last >= 0) {
    for (const ValueCopy& copy : subgraph.modulation[(size_t)last].lastValues) {
      *copy.target = *copy.source;
    }

    return;
  }

  for (const ValueCopy& copy : subgraph.modulation[0].lastValues) {
    *copy.target = 0.0f;
  }

  for (const ReadoutTarget& target : subgraph.readouts) {
    writeIdleReadouts(target);
  }
}

bool GeneratorProcessor::areHoldersFinished(uint32_t slot, const GraphPlan& subgraph) const {
  return std::ranges::all_of(subgraph.modulation[slot].holders, [](const ModuleProcessor* holder) {
    return holder->isFinished();
  });
}

/**
 * Считает по сэмплам, а не по кускам: разрезы кусков зависят от буфера DAW
 */
void GeneratorProcessor::countSilence(uint32_t slot, const AudioBuffer& voice, uint32_t frames) {
  uint32_t silent = this->silentFrames[slot];

  for (uint32_t frame = 0; frame < frames; frame++) {
    const bool isQuiet = std::fabs(voice.left[frame]) <= SILENCE_LEVEL && std::fabs(voice.right[frame]) <= SILENCE_LEVEL;

    silent = isQuiet ? silent + 1 : 0;
  }

  this->silentFrames[slot] = silent;
}

/**
 * Прибавляет голос к выходу. Затухающий голос меняет громкость посэмплово, поэтому щелчка нет
 */
void GeneratorProcessor::addVoice(uint32_t slot, const AudioBuffer& voice, AudioBuffer& output, uint32_t frames) {
  const VoiceState& state = this->pool.getVoices()[slot];
  const float step = state.stage == VOICE_STAGE::FADING ? this->fadeStep : 0.0f;
  float gain = state.fade;

  for (uint32_t frame = 0; frame < frames; frame++) {
    output.left[frame] += voice.left[frame] * gain;
    output.right[frame] += voice.right[frame] * gain;
    gain = std::max(gain - step, 0.0f);
  }

  this->pool.setFade(slot, gain);
}

void GeneratorProcessor::process(const ProcessChunk& chunk) {
  AudioBuffer& output = *chunk.outputs[0];

  std::fill_n(output.left.begin(), chunk.frames, 0.0f);
  std::fill_n(output.right.begin(), chunk.frames, 0.0f);

  const std::vector<VoiceState>& voices = this->pool.getVoices();
  const int last = this->pool.findLastPressed();

  for (uint32_t slot = 0; slot < voices.size(); slot++) {
    const VoiceState& voice = voices[slot];

    if (voice.stage == VOICE_STAGE::IDLE) {
      continue;
    }

    // D-164. После Release убираем возбуждение линии за 10 мс.
    // При перехвате сохраняем достигнутый уровень источников, пока затихает весь голос.
    float& gain = this->sourceGain[slot];
    const bool finished = voice.stage == VOICE_STAGE::RELEASED && this->areHoldersFinished(slot, *chunk.subgraph);
    if (finished && !chunk.subgraph->canHaveTail) {
      this->pool.startFade(slot);
    }

    std::array<float, MAX_CHUNK_FRAMES> gains;
    std::span<const float> sourceEnvelope;
    if (gain < 1 || (finished && chunk.subgraph->canHaveTail)) {
      for (uint32_t frame = 0; frame < chunk.frames; ++frame) {
        gains[frame] = gain;
        gain = std::max(0.0f, gain - this->fadeStep);
      }
      sourceEnvelope = { gains.data(), chunk.frames };
    }

    const uint32_t segmentStart = this->segmentStarts[slot];
    VoiceContext context = this->makeContext(slot, chunk.parameters, chunk.voice->pitchBend);
    context.tempo = chunk.voice->tempo;

    runGraph(*chunk.subgraph, slot, {
      .frames = chunk.frames,
      .rampOffset = chunk.rampOffset - segmentStart,
      .rampFrames = MAX_CHUNK_FRAMES - segmentStart,
      .gridOffset = chunk.rampOffset,
    }, context, (int)slot == last, sourceEnvelope);

    const AudioBuffer& voiceOutput = *chunk.subgraph->output;

    if (voice.stage == VOICE_STAGE::RELEASED) {
      this->countSilence(slot, voiceOutput, chunk.frames);
    }

    this->addVoice(slot, voiceOutput, output, chunk.frames);
  }
}
