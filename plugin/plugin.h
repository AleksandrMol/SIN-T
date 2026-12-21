#pragma once
#include "../clap/entry.h"
#include "../clap/factory/plugin-factory.h"
#include "../clap/plugin-features.h"
#include "../clap/version.h"
#include "../clap/clap.h"
#include "../engine/engine/engine.h"
#include "../engine/moduleRegistry/moduleRegistry.h"
#include "../engine/presetLibrary/presetLibrary.h"
#include "../engine/sessionState/sessionState.h"
#include "../engine/slotTable/slotInbox.h"
#include "../engine/slotTable/slotOutbox.h"
#include "../engine/slotTable/slotTable.h"
#include "../engine/synthModel/synthModel.h"
#include "../engine/undoHistory/undoHistory.h"

#include <atomic>
#include <cstdint>
#include <expected>
#include <functional>
#include <optional>
#include <string>

// Фабрика плагина
extern const clap_plugin_factory s_my_plugin_factory;

// ID плагина (Не должен меняться между версиями)
extern const char* const MY_PLUGIN_ID;

//Дескриптор
extern const clap_plugin_descriptor s_my_plugin_desc;

// Столько шагов помнит отмена (D-123)
inline constexpr size_t UNDO_LIMIT = 100;

// Объект плагина
struct MyPluginInstance {
  const clap_host_t* host; // Указатель на DAW
  const clap_host_params_t* hostParams; // Расширения хоста, могут отсутствовать
  const clap_host_preset_load_t* hostPresetLoad;
  const clap_host_state_t* hostState;
  const clap_host_timer_support_t* hostTimer;

  clap_plugin_t plugin; // Интерфейс для хоста. Обратная связь с владельцем через plugin_data
  uint32_t latency;

  float sample_rate; // Частота дискретизации
  bool isActive; // Между activate и deactivate. От него зависит, в каком потоке приходит params.flush

  ModuleRegistry registry;
  std::optional<SynthModel> model;
  std::optional<SynthModel> loadedModel; // Модель в момент загрузки: её значения хост видит как значения по умолчанию (D-061)
  SlotTable slots;
  SlotInbox slotInbox;
  SlotOutbox slotOutbox;
  std::optional<PresetLibrary> presetLibrary; // Пусто, если система не сообщает домашнюю папку
  std::string presetName; // Имя загруженного пресета, в состоянии проекта (D-020)
  uint64_t modelRevision; // Растёт с каждым изменением модели: так редактор узнаёт, что пора перечитать её

  // Отмена (D-122). Шаг открывает редактор на время действия, иначе шаг — одна команда
  UndoHistory history = UndoHistory(UNDO_LIMIT);
  int stepDepth;
  std::optional<SynthModel> stepBefore; // Модель в начале открытого шага
  Engine engine;
  std::atomic<float> hostTempo = DEFAULT_TEMPO; // Темп из последнего process: по нему переводится время при смене BPM/ms (D-141)

  std::function<void()> beforeStateReplace; // Только на главном потоке, пока открыт редактор
  struct PluginEditor* editor; // Окно редактора. Пусто, пока хост его не создал
};

/**
 * Фабрика записывает адрес владельца в plugin_data до первого вызова init.
 */
inline MyPluginInstance* my_plugin_instance(const clap_plugin_t* plugin) {
  return static_cast<MyPluginInstance*>(plugin->plugin_data);
}

// Методы CLAP
bool my_plugin_init(const struct clap_plugin *plugin);
bool my_plugin_activate(
  const struct clap_plugin *plugin,
  double sample_rate,
  uint32_t min_frames_count,
  uint32_t max_frames_count
);
bool my_plugin_start_processing(const struct clap_plugin *plugin);
void my_plugin_stop_processing(const struct clap_plugin *plugin);
void my_plugin_deactivate(const struct clap_plugin *plugin);
void my_plug_reset(const struct clap_plugin *plugin);
clap_process_status my_plugin_process(
  const struct clap_plugin *plugin, 
  const clap_process_t *process
);
void my_plugin_destroy(const struct clap_plugin *plugin);
void my_plugin_on_main_thread(const struct clap_plugin *plugin);

// EXT-S
extern const clap_plugin_audio_ports_t s_my_plug_audio_ports;
extern const clap_plugin_note_ports_t s_my_plug_note_ports;
extern const clap_plugin_latency_t s_my_plug_latency;
extern const clap_plugin_state_t s_my_plug_state;
extern const clap_plugin_params_t s_my_plug_params;
extern const clap_plugin_preset_load_t s_my_plug_preset_load;
const void* my_plugin_get_extension(const struct clap_plugin *plugin, const char *id);

// EVENTS
void my_plug_process_event(MyPluginInstance *instance, const clap_event_header_t *event_header);
void my_plug_apply_transport(MyPluginInstance *instance, const clap_event_transport_t *transport);

// ПАРАМЕТРЫ
void my_plug_set_slot(MyPluginInstance *instance, const clap_event_param_value_t *event);
void my_plug_request_slot_sync(MyPluginInstance *instance);
void my_plug_sync_slot_values(MyPluginInstance *instance);
void my_plug_replace_state(MyPluginInstance *instance, SessionState state, std::optional<SynthModel> loadedModel = std::nullopt);

// ПРАВКИ ИЗ РЕДАКТОРА
CommandResult my_plug_apply_command(MyPluginInstance *instance, const Command& command);
Command my_plug_convert_time_sync(const MyPluginInstance *instance, const SetParameter& command);
void my_plug_post_time_values(MyPluginInstance *instance, ModuleId module, const std::string& syncKey);
void my_plug_begin_gesture(MyPluginInstance *instance, ModuleId module, const std::string& parameter);

/**
 * Действие пользователя из нескольких команд — один шаг отмены (D-122). Шаги вкладываются, считается внешний
 */
void my_plug_begin_step(MyPluginInstance *instance);
void my_plug_end_step(MyPluginInstance *instance);

/**
 * Другой документ: отменять в нём нечего (D-123). Открытый шаг редактора начинается с текущей модели
 */
void my_plug_reset_history(MyPluginInstance *instance);

/**
 * Отмена и возврат. false, если идти некуда или открыт шаг
 */
bool my_plug_undo(MyPluginInstance *instance);
bool my_plug_redo(MyPluginInstance *instance);
void my_plug_end_gesture(MyPluginInstance *instance, ModuleId module, const std::string& parameter);
void my_plug_request_host_events(MyPluginInstance *instance);
void my_plug_send_host_events(MyPluginInstance *instance, const clap_output_events_t *out);
std::expected<void, std::string> my_plug_load_preset(MyPluginInstance *instance, const std::string& text, std::string name);
std::expected<void, std::string> my_plug_save_preset(MyPluginInstance *instance, const std::string& name, PRESET_WRITE mode);

// РЕДАКТОР. Без него плагин работает: офлайн-рендер и тесты собираются с заглушкой plugin/noEditor.cpp
const void* my_plugin_get_editor_extension(const char *id);
void my_plugin_destroy_editor(MyPluginInstance *instance);
