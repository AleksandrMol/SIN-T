#pragma once

#include <RmlUi/Core.h>

#include <cstdint>
#include <optional>
#include <span>
#include <string>
#include <vector>

#include "../../engine/env/envProcessor.h"
#include "../meshElement/meshElement.h"

/**
 * Что можно взять мышью на экране огибающей (D-144): узлы стадий и ручки изгиба в середине стадий
 */
enum class ENV_HANDLE : uint8_t {
  ATTACK, // Вершина атаки: Attack по горизонтали
  HOLD, // Конец Hold
  DECAY, // Конец спада: Decay по горизонтали, Sustain по вертикали
  RELEASE, // Конец отпускания
  ATTACK_CURVE,
  DECAY_CURVE,
  RELEASE_CURVE,
};

// Темп, по которому экран рисует доли такта. Настоящего редактор не знает, а пропорции ступеней от темпа не зависят
constexpr float ENV_SCREEN_TEMPO = 120.0f;

/**
 * Сколько секунд помещается в часть ширины под стадии со временем: круглое число с запасом над всей огибающей.
 * В режиме ms 1, 1,5, 2, 3, 5, 7,5 и их десятичные кратные, в режиме BPM четверть, умноженная на степень двойки
 */
float fitEnvSpan(const EnvShape& shape);

/**
 * Шаг сетки в секундах: не больше восьми линий на span. В режиме BPM — доли такта
 */
float getEnvGridStep(const EnvShape& shape, float span);

/**
 * Подпись сетки: где по горизонтали 0..1 и текст
 */
struct EnvGridLabel {
  float x;
  std::string text;

  bool operator==(const EnvGridLabel&) const = default;
};

/**
 * Подписи линий сетки (D-148): не больше четырёх, без нуля и без тех, что у правого края не поместятся.
 * В режиме ms «250 ms», «1.5 s», в режиме BPM доли такта «1/4», «3/8», «1 bar», «1.5 bars»
 */
std::vector<EnvGridLabel> getEnvGridLabels(const EnvShape& shape, float span);

/**
 * Где по горизонтали 0..1 начинается отпускание: сразу в узле Sustain, в конце спада (D-148)
 */
float getEnvReleaseStart(const EnvShape& shape, float span);

/**
 * Точка ручки на экране: x 0..1 по ширине, y 0..1 снизу вверх
 */
Rml::Vector2f getEnvHandlePoint(const EnvShape& shape, float span, ENV_HANDLE handle);

/**
 * Живой указатель (D-136): показания ENV от звука. Положение — номер стадии и пройденная доля, как в ENV_POSITION_READOUT
 */
struct EnvPointer {
  float position;
  float value;

  bool operator==(const EnvPointer&) const = default;
};

/**
 * Точка указателя на экране: x 0..1 по ширине, y 0..1 снизу вверх. По горизонтали он идёт по стадиям нарисованной
 * огибающей, а по вертикали показывает настоящее значение: при модуляции или отпускании посреди атаки он сходит с линии
 */
Rml::Vector2f getEnvPointerPoint(const EnvShape& shape, float span, const EnvPointer& pointer);

/**
 * Линия огибающей по тем же кривым, что и звук: x 0..1, y 0..1 снизу вверх. steps — отрезков на стадию.
 * Что дальше правого края, обрезано краем: пока узел тянут, масштаб замер, и огибающая может не помещаться
 */
std::vector<Rml::Vector2f> traceEnv(const EnvShape& shape, float span, int steps);

/**
 * Время стадии узла в секундах, если узел поставить на x. Правее экрана (x больше 1) время растёт дальше,
 * поэтому узел можно утянуть за край. Не меньше нуля
 */
float findEnvStageTime(const EnvShape& shape, float span, ENV_HANDLE node, float x);

/**
 * Ручка изгиба: +1, если изгиб растёт, когда её тянут вверх (атака), -1 у спадающих стадий:
 * так ручка всегда идёт за мышью. У узлов 0
 */
float getEnvCurveDirection(ENV_HANDLE handle);

bool isEnvCurveHandle(ENV_HANDLE handle);

/**
 * Параметр ENV, который меняет ручка. У узла конца спада это Decay, Sustain он меняет вторым
 */
const char* getEnvHandleParameter(ENV_HANDLE handle);

/**
 * Ручки на одном месте (Hold 0, короткий спад): какую взять, решает первое движение мыши (delta в пикселях, y вниз).
 * Вверх и вниз — ручка изгиба или Sustain, вбок — более ранний узел: вершину тянут ради атаки чаще, чем ради Hold.
 * isLater (Ctrl) берёт более поздний: так Hold вытягивается из нуля. candidates отсортированы слева направо
 */
ENV_HANDLE pickEnvHandle(std::span<const ENV_HANDLE> candidates, Rml::Vector2f delta, bool isLater);

/**
 * Мини-экран ENV (D-094, D-144): огибающая по параметрам модуля, узлы и ручки изгиба тянутся мышью.
 * Масштаб времени подстраивается под огибающую, но пока узел тянут, замирает: иначе узел убегает из-под курсора
 */
class EnvScreen : public MeshElement {
  public:
    using MeshElement::MeshElement;

    void setShape(const EnvShape& shape);
    const EnvShape& getShape() const;
    float getSpan() const;

    void setFrozen(bool isFrozen);

    /**
     * Живой указатель. Пусто — огибающая стоит или модуль не в фокусе. Возвращает true, если экран изменился
     */
    bool setPointer(std::optional<EnvPointer> pointer);
    std::optional<EnvPointer> getPointer() const;

    /**
     * Подсвеченная ручка: под мышью или та, которую тянут
     */
    void setHighlight(std::optional<ENV_HANDLE> handle);
    std::optional<ENV_HANDLE> getHighlight() const;

    /**
     * Ручки под точкой окна, слева направо. Несколько, только если они почти на одном месте.
     * Ручки за правым краем не видны и не берутся
     */
    std::vector<ENV_HANDLE> findHandles(Rml::Vector2f point);

    /**
     * Точка окна в координатах экрана: x 0..1 по ширине, y 0..1 снизу вверх. За краем — меньше 0 или больше 1
     */
    Rml::Vector2f toScreen(Rml::Vector2f point);

    /**
     * Обратно к toScreen: точка экрана в координатах окна
     */
    Rml::Vector2f toWindow(Rml::Vector2f point);

    /**
     * Где ручка в координатах окна
     */
    Rml::Vector2f findHandleInWindow(ENV_HANDLE handle);

  protected:
    void build(MeshBuilder& builder, Rml::Vector2f size, float scale) override;

  private:
    EnvShape shape;
    float span = 1.0f;
    bool isFrozen = false;
    std::optional<ENV_HANDLE> highlight;
    std::optional<EnvPointer> pointer;

    // Подписи сетки — текст RmlUi поверх сетки: перестраиваются только при смене масштаба или режима
    Rml::Element* labelLayer = nullptr;
    std::vector<EnvGridLabel> labels;

    void refreshLabels();
};
