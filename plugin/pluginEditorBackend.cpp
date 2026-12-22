#include "./pluginEditorBackend.h"

#include "../engine/defaultPreset/defaultPreset.h"
#include "../engine/preset/preset.h"

namespace {
  /**
   * Буфер один на все экземпляры плагина в процессе хоста (D-124): модули переносятся между дорожками и пресетами.
   * Как синглтон-сервис в приложении. Редакторы всех экземпляров живут на главном потоке, поэтому блокировка не нужна
   */
  std::string& sharedClipboard() {
    static std::string text;

    return text;
  }
}

PluginEditorBackend::PluginEditorBackend(MyPluginInstance* instance) : instance(instance) {}

const SynthModel& PluginEditorBackend::getModel() {
  return *this->instance->model;
}

uint64_t PluginEditorBackend::getRevision() {
  // Автоматизация могла ещё не дойти до модели: ручки должны двигаться вслед за ней
  my_plug_sync_slot_values(this->instance);

  return this->instance->modelRevision;
}

void PluginEditorBackend::setBeforeStateReplace(std::function<void()> callback) {
  this->instance->beforeStateReplace = std::move(callback);
}

const ModuleRegistry& PluginEditorBackend::getRegistry() {
  return this->instance->registry;
}

CommandResult PluginEditorBackend::apply(const Command& command) {
  return my_plug_apply_command(this->instance, command);
}

void PluginEditorBackend::beginGesture(ModuleId module, const std::string& parameter) {
  my_plug_begin_gesture(this->instance, module, parameter);
}

void PluginEditorBackend::endGesture(ModuleId module, const std::string& parameter) {
  my_plug_end_gesture(this->instance, module, parameter);
}

void PluginEditorBackend::beginAction() {
  my_plug_begin_step(this->instance);
}

void PluginEditorBackend::endAction() {
  my_plug_end_step(this->instance);
}

bool PluginEditorBackend::undo() {
  return my_plug_undo(this->instance);
}

bool PluginEditorBackend::redo() {
  return my_plug_redo(this->instance);
}

float PluginEditorBackend::getDefaultValue(ModuleId module, const ParameterDescriptor& parameter) {
  const ModuleInstance* loaded = this->instance->loadedModel->findModule(module);

  if (loaded) {
    return loaded->parameters.at(parameter.key);
  }

  const ModuleInstance* current = this->instance->model->findModule(module);

  return current ? current->defaultValue(parameter) : parameter.defaultValue;
}

std::string PluginEditorBackend::getClipboard() {
  return sharedClipboard();
}

void PluginEditorBackend::setClipboard(std::string text) {
  sharedClipboard() = std::move(text);
}

bool PluginEditorBackend::isExported(ModuleId module, const std::string& parameter) {
  return this->instance->slots.findSlot(module, parameter).has_value();
}

float PluginEditorBackend::getTempo() const {
  return this->instance->hostTempo.load(std::memory_order_relaxed);
}

std::optional<float> PluginEditorBackend::readReadout(ModuleId module, std::string_view key) {
  return this->instance->engine.readReadout(module, key);
}

std::optional<std::vector<float>> PluginEditorBackend::readHistory(ModuleId module, std::string_view key) {
  return this->instance->engine.readHistory(module, key);
}

std::string PluginEditorBackend::getPresetName() {
  return this->instance->presetName;
}

std::vector<std::string> PluginEditorBackend::listPresets() {
  return this->instance->presetLibrary ? this->instance->presetLibrary->list() : std::vector<std::string>{};
}

std::expected<void, std::string> PluginEditorBackend::loadPreset(const std::string& name) {
  if (!this->instance->presetLibrary) {
    return std::unexpected("система не сообщает домашнюю папку");
  }

  const auto text = this->instance->presetLibrary->read(name);

  if (!text) {
    return std::unexpected(text.error());
  }

  return my_plug_load_preset(this->instance, *text, name);
}

std::expected<void, std::string> PluginEditorBackend::loadDefaultPreset() {
  const auto model = createDefaultModel(&this->instance->registry);

  if (!model) {
    return std::unexpected(model.error());
  }

  return my_plug_load_preset(this->instance, saveModel(*model), "");
}

std::expected<void, std::string> PluginEditorBackend::savePreset(const std::string& name, PRESET_WRITE mode) {
  return my_plug_save_preset(this->instance, name, mode);
}
