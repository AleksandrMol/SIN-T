#pragma once

#include <array>
#include <cstdint>

#include "../lfo/lfoShape.h"
#include "../readout/readout.h"

// Максимальная длина куска обработки в сэмплах (D-008)
constexpr uint32_t MAX_CHUNK_FRAMES = 32;

// Высота вне голоса: нота A4, 440 Гц
constexpr float REFERENCE_PITCH = 69.0f;

struct GraphPlan;
struct LfoClock;

/**
 * Аудиосигнал одного соединения: всегда стерео (D-026)
 */
struct AudioBuffer {
  std::array<float, MAX_CHUNK_FRAMES> left;
  std::array<float, MAX_CHUNK_FRAMES> right;
};

/**
 * Значения параметра в реальных единицах на концах куска. Внутри куска модуль
 * интерполирует их линейно (D-008, D-025)
 */
struct ParameterRamp {
  float start;
  float end;

  float at(uint32_t frame, uint32_t frames) const {
    return this->start + (this->end - this->start) * (float)frame / (float)frames;
  }
};

/**
 * Данные ноты для модулей подграфа. Вне голоса — REFERENCE_PITCH и velocity 1
 */
struct VoiceContext {
  float pitch; // Номер ноты MIDI, дробный: уже с учётом pitch bend
  float velocity; // 0..1
  float pitchBend; // Положение колеса -1..1: глобальное значение (D-027)
  bool gate; // Клавиша нажата
  bool isVoice = false; // Настоящая нота голоса. Вне голоса высота условная, по ней ничего не отслеживается
  uint32_t noteOffset = 0; // При старте голоса: положение ноты внутри сетки
  float tempo = 120.0f;
};

/**
 * Всё, что модуль получает на один кусок. Порты и параметры идут в порядке его описания.
 * Вход без соединений — буфер тишины
 */
struct ProcessChunk {
  uint32_t frames;
  uint32_t rampOffset; // Положение начала куска внутри участка, на который рассчитаны значения параметров
  uint32_t rampFrames; // Длина этого участка
  uint32_t inputCount;
  uint32_t outputCount;
  const AudioBuffer* const* inputs;
  AudioBuffer* const* outputs;
  const ParameterRamp* parameters;
  const VoiceContext* voice;
  const GraphPlan* subgraph; // План подграфа. Есть только у генератора
  ReadoutCell* readouts = nullptr; // Ячейки показаний в порядке описания. Пусто — писать некуда: голос не последний (D-137)

  /**
   * Значение на сэмпле куска. Зависит только от положения сэмпла на сетке, а не от того,
   * как блок хоста разрезал участок, поэтому звук не зависит от буфера DAW (D-008)
   */
  float at(const ParameterRamp& ramp, uint32_t frame) const {
    return ramp.at(this->rampOffset + frame, this->rampFrames);
  }
};

/**
 * Всё, что модулятор получает на один участок. Параметры идут в порядке его описания
 */
struct ModulationChunk {
  uint32_t frames; // Сколько сэмплов пройти. 0 — начало ноты: только выдать начальное значение
  const ParameterRamp* parameters;
  const VoiceContext* voice;
  float tempo; // BPM
  float* outputs; // Значения выходов модуляции на конце участка, в порядке описания
  ReadoutCell* readouts = nullptr; // Ячейки показаний, как у ProcessChunk
  const LfoShape* lfoShape = nullptr;
  const LfoClock* freeClock = nullptr; // Общий ход голосового LFO в FREE
};

/**
 * DSP-часть модуля. Хранит только своё состояние (фазы, историю фильтра): оно отделено
 * от плана исполнения и переживает его смену (D-023)
 */
class ModuleProcessor {
  public:
    virtual ~ModuleProcessor() = default;

    /**
     * Сообщает частоту дискретизации. Вызывается не из аудиопотока
     */
    virtual void prepare(float sampleRate) = 0;

    /**
     * Зерно случайных чисел: своё у каждого модуля в каждом голосе, не зависит от порядка
     * создания (D-105). Вызывается один раз после prepare, не из аудиопотока
     */
    virtual void seed(uint64_t) {}

    /**
     * Сбрасывает состояние к начальному: голос начинает новую ноту с чистого листа.
     * Вызывается из аудиопотока: без блокировок и выделения памяти
     */
    virtual void reset() = 0;

    /**
     * Полный сброс движка: случайные числа идут с начала, поэтому звук после сброса повторяется (D-105).
     * В отличие от reset, нота его не вызывает, иначе все ноты голоса начинались бы одинаково.
     * Вызывается из аудиопотока
     */
    virtual void rewind() {}

    /**
     * Обрабатывает кусок. Вызывается из аудиопотока: без блокировок и выделения памяти
     */
    virtual void process(const ProcessChunk& chunk) = 0;

    /**
     * Продвигает модулятор и записывает значения его выходов. Вызывается из аудиопотока
     * перед обработкой звука (D-009). Модуль без выходов модуляции его не переопределяет
     */
    virtual void modulate(const ModulationChunk&) {}

    /**
     * Закончил ли голосовой модулятор работу. Голос завершается, когда закончили все, что на него влияют (D-051)
     */
    virtual bool isFinished() const {
      return true;
    }
};
