#pragma once

#include "../moduleDescriptor/moduleDescriptor.h"
#include "../moduleProcessor/moduleProcessor.h"

extern const ModuleDescriptor ENV_DESCRIPTOR;

// Показания ENV для живого указателя (D-136). Положение — номер стадии плюс пройденная доля стадии 0..1:
// 0 атака, 1 Hold, 2 спад, 3 Sustain, 4 отпускание. Огибающая стоит — -1. Значение — выход 0..1
constexpr const char* ENV_POSITION_READOUT = "position";
constexpr const char* ENV_VALUE_READOUT = "value";
constexpr float ENV_POSITION_IDLE = -1.0f;

/**
 * Огибающая для экрана (D-144): время стадий в секундах, уровень Sustain 0..1, изгибы стадий -1..1
 */
struct EnvShape {
  float attack = 0.0f;
  float hold = 0.0f;
  float decay = 0.0f;
  float sustain = 0.0f;
  float release = 0.0f;
  float attackCurve = 0.0f;
  float decayCurve = 0.0f;
  float releaseCurve = 0.0f;
  bool isSynced = false;

  bool operator==(const EnvShape&) const = default;
};

/**
 * Огибающая из значений параметров модуля. Время в режиме BPM — по темпу tempo
 */
EnvShape readEnvShape(const ParameterValues& values, float tempo);

/**
 * Форма стадии, как её слышно: доля пройденного пути 0..1 через долю времени 0..1. Кривая больше нуля
 * проходит путь быстрее в начале, меньше нуля — в конце. Концы на месте, поэтому стадии стыкуются без скачка
 */
float shapeEnvStage(float position, float curve);

/**
 * Огибающая AHDSR: Hold держит вершину между атакой и спадом (D-132). У стадий своя кривая, по умолчанию
 * линейная (D-049). Время стадий в секундах или в долях такта (D-138). Запускается сбросом, а отпускание видит по gate
 */
class EnvProcessor : public ModuleProcessor {
  public:
    void prepare(float sampleRate) override;
    void reset() override;
    void process(const ProcessChunk& chunk) override;
    void modulate(const ModulationChunk& chunk) override;
    bool isFinished() const override;

  private:
    enum class STAGE {
      IDLE,
      ATTACK,
      HOLD,
      DECAY,
      SUSTAIN,
      RELEASE,
    };

    float sampleRate = 44100.0f;
    STAGE stage = STAGE::IDLE;
    double level = 0.0; // Шаг длинного Decay может быть меньше точности float у вершины
    float output = 0.0f; // Уровень после кривой стадии
    float releaseLevel = 0.0f; // Уровень в момент отпускания: Release — время спада от него до нуля
    double holdFrames = 0.0; // Пройденная часть Hold в кадрах текущего темпа
    float syncedHoldDuration = 0.0f; // Длительность в кадрах на прошлом шаге BPM

    bool moveTo(float target, float seconds, float distance, float& frames);
    float findPosition(float holdSeconds, float sustain) const;
    bool hold(float seconds, bool isSynced, float& frames);
    float shapeLevel(const ModulationChunk& chunk, float sustain) const;
};
