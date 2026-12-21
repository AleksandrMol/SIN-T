#include <utility>

#include "../engine/preset/preset.h"
#include "./plugin.h"

// Правки со стороны плагина: редактор меняет модель только отсюда (D-030). Всё на главном потоке (ТЗ §11.2)

namespace {
  /**
   * Без этого DAW не предложит сохранить проект (D-067)
   */
  void markDirty(MyPluginInstance *instance) {
    if (instance->hostState) {
      instance->hostState->mark_dirty(instance->host);
    }
  }

  /**
   * Таблица слотов изменилась: хост забывает заменённые слоты и перечитывает список
   */
  void notifyHost(MyPluginInstance *instance, const SlotTable& previous) {
    if (!instance->hostParams) {
      return;
    }

    for (const uint32_t slot : instance->slots.findReplaced(previous)) {
      instance->hostParams->clear(instance->host, slot, CLAP_PARAM_CLEAR_ALL);
    }

    // Имена сдвигаются вслед за номерами модулей, новые слоты становятся видимыми
    instance->hostParams->rescan(instance->host, CLAP_PARAM_RESCAN_VALUES | CLAP_PARAM_RESCAN_TEXT | CLAP_PARAM_RESCAN_INFO);
  }

  /**
   * Доносит изменённую схему до таблицы слотов, движка и хоста. true, если таблица слотов осталась прежней
   */
  bool syncStructure(MyPluginInstance *instance) {
    const SlotTable previous = instance->slots;

    instance->slots.sync(*instance->model);
    instance->engine.setSlotTargets(instance->slots.getTargets());
    instance->engine.applyModel(*instance->model);

    const bool isSameSlots = instance->slots == previous;

    if (!isSameSlots) {
      notifyHost(instance, previous);
    }

    return isSameSlots;
  }

  /**
   * Ставит другую модель затуханием, как загрузка пресета. Таблица остаётся:
   * слот сохранит тот модуль, который есть и в новой модели под тем же ID и типом
   */
  void replaceKeepingSlots(
    MyPluginInstance *instance,
    SynthModel model,
    std::string presetName,
    std::optional<SynthModel> loadedModel = std::nullopt
  ) {
    SessionState state = { .model = std::move(model), .slots = instance->slots, .presetName = std::move(presetName) };

    state.slots.sync(state.model);
    my_plug_replace_state(instance, std::move(state), std::move(loadedModel));
  }

  /**
   * Сообщает хосту о значении: ни process, ни flush в этот момент не идут, поэтому событие ждёт их
   */
  void postValue(MyPluginInstance *instance, const SetParameter& command) {
    const auto slot = instance->slots.findSlot(command.module, command.parameter);

    if (!slot) {
      return;
    }

    const float value = instance->model->findModule(command.module)->parameters.at(command.parameter);

    instance->slotOutbox.post(*slot, toNormalized(*instance->slots.find(*slot)->descriptor, value));
    my_plug_request_host_events(instance);
  }

  /**
   * Доносит изменение модели до движка и хоста
   */
  void applyChange(MyPluginInstance *instance, const Command& command) {
    instance->modelRevision++;
    markDirty(instance);

    if (const auto* parameter = std::get_if<SetParameter>(&command)) {
      instance->engine.applyModel(*instance->model);
      postValue(instance, *parameter);
      const auto* module = instance->model->findModule(parameter->module);
      if (module->descriptor->type == "delay" && module->parameters.at("link") > 0.5f) {
        if (parameter->parameter == "timeL" || parameter->parameter == "link") {
          postValue(instance, { parameter->module, "timeR", 0 });
        } else if (parameter->parameter == "timeR") {
          postValue(instance, { parameter->module, "timeL", 0 });
        }
      }

      return;
    }

    if (const auto* shape = std::get_if<SetLfoShape>(&command)) {
      instance->engine.applyModel(*instance->model);
      postValue(instance, { shape->module, "wave", (float)LFO_WAVE::CUSTOM });
      return;
    }

    if (const auto* sync = std::get_if<SetTimeSync>(&command)) {
      instance->engine.applyModel(*instance->model);
      my_plug_post_time_values(instance, sync->module, sync->parameter);

      return;
    }

    // Положение блока не влияет ни на слоты, ни на звук. Перенос группы — команда на каждый блок,
    // и каждая иначе сверяла бы таблицу слотов и копировала модель в движок. Движок получит новые
    // положения со следующей правкой, для звука они не нужны
    if (std::holds_alternative<SetModulePosition>(command)) {
      return;
    }

    syncStructure(instance);
  }

  UndoState makeUndoState(const MyPluginInstance *instance) {
    return { .model = *instance->model, .loadedModel = instance->loadedModel, .presetName = instance->presetName };
  }

  /**
   * Возвращает состояние из истории (D-122). Обычный шаг идёт путём правок: движок сравнивает модели и меняет
   * только отличия, звук не обрывается. Шаг загрузки пресета идёт затуханием, как сама загрузка (D-123)
   */
  bool moveInHistory(MyPluginInstance *instance, bool isRedo) {
    // Посреди действия снимок ещё не записан: отмена вернула бы не то
    if (instance->stepDepth > 0) {
      return false;
    }

    my_plug_sync_slot_values(instance);

    // Идти некуда: снимок текущего состояния не нужен. Зажатый Ctrl+Z повторяется десятки раз в секунду
    if ((isRedo ? instance->history.getRedoCount() : instance->history.getUndoCount()) == 0) {
      return false;
    }

    std::optional<UndoStep> step = isRedo ? instance->history.redo(makeUndoState(instance)) : instance->history.undo(makeUndoState(instance));

    if (!step) {
      return false;
    }

    SynthModel model = std::move(step->state.model);

    model.raiseNextId(instance->model->getNextId());

    if (step->isReplacement) {
      instance->slotOutbox.reset();
      replaceKeepingSlots(instance, std::move(model), std::move(step->state.presetName), std::move(step->state.loadedModel));
    } else {
      // Не теряем ожидающие движения других ручек. Снимаем события до rescan:
      // хост может сразу запросить значения восстановленной модели.
      for (uint32_t slot = 0; slot < SLOT_COUNT; slot++) {
        const SlotInfo* info = instance->slots.find(slot);

        if (!info) {
          continue;
        }

        const auto* before = instance->model->findModule(info->target.module);
        const auto* after = model.findModule(info->target.module);
        const auto& key = info->descriptor->key;

        if (!after || after->descriptor != before->descriptor || after->parameters.at(key) != before->parameters.at(key)) {
          instance->slotOutbox.reset(slot);
        }
      }

      instance->model = std::move(model);
      instance->modelRevision++;

      // Значения вернулись, а слоты те же: хосту нужно перечитать значения
      if (syncStructure(instance) && instance->hostParams) {
        instance->hostParams->rescan(instance->host, CLAP_PARAM_RESCAN_VALUES | CLAP_PARAM_RESCAN_TEXT);
      }
    }

    my_plug_request_host_events(instance);
    markDirty(instance);

    return true;
  }
}

void my_plug_request_host_events(MyPluginInstance *instance) {
  if (instance->hostParams) {
    instance->hostParams->request_flush(instance->host);
  }
}

Command my_plug_convert_time_sync(const MyPluginInstance *instance, const SetParameter& command) {
  const ModuleInstance* module = instance->model->findModule(command.module);

  if (!module || module->isStub() || !isTimeSyncSwitch(*module->descriptor, command.parameter)) {
    return command;
  }

  return SetTimeSync{ command.module, command.parameter, command.value, instance->hostTempo.load(std::memory_order_relaxed) };
}

void my_plug_post_time_values(MyPluginInstance *instance, ModuleId module, const std::string& syncKey) {
  const ModuleInstance* instanceModule = instance->model->findModule(module);

  if (!instanceModule) {
    return;
  }

  postValue(instance, { module, syncKey, 0.0f });

  for (const ParameterDescriptor& parameter : instanceModule->descriptor->parameters) {
    if (parameter.timeScale && parameter.timeScale->syncKey == syncKey) {
      postValue(instance, { module, parameter.key, 0.0f });
    }
  }

  // Смысл значений сменился: секунды стали ступенями или наоборот
  if (instance->hostParams) {
    instance->hostParams->rescan(instance->host, CLAP_PARAM_RESCAN_TEXT);
  }
}

CommandResult my_plug_apply_command(MyPluginInstance *instance, const Command& command) {
  // Команда вне открытого шага — сама себе шаг отмены
  my_plug_begin_step(instance);

  // Переключатель BPM/ms переводит время под темп хоста, откуда бы ни пришла правка (D-141)
  const auto* parameter = std::get_if<SetParameter>(&command);
  const Command change = parameter ? my_plug_convert_time_sync(instance, *parameter) : command;
  const CommandResult result = instance->model->apply(change);

  if (result) {
    applyChange(instance, change);
  }

  my_plug_end_step(instance);

  return result;
}

void my_plug_begin_step(MyPluginInstance *instance) {
  // Значения от хоста приходят раньше правки: новый план должен собираться из свежей модели,
  // а снимок не должен считать их частью действия
  my_plug_sync_slot_values(instance);

  if (instance->stepDepth++ == 0) {
    instance->stepBefore = instance->model;
  }
}

void my_plug_end_step(MyPluginInstance *instance) {
  if (instance->stepDepth == 0 || --instance->stepDepth > 0) {
    return;
  }

  // Действие без изменений, например ручка, которую взяли и отпустили, шагом не становится
  if (instance->stepBefore && *instance->stepBefore != *instance->model) {
    instance->history.push({ .model = std::move(*instance->stepBefore), .loadedModel = std::nullopt, .presetName = {} }, false);
  }

  instance->stepBefore.reset();
}

void my_plug_reset_history(MyPluginInstance *instance) {
  instance->history.clear();

  if (instance->stepDepth > 0) {
    instance->stepBefore = instance->model;
  }
}

bool my_plug_undo(MyPluginInstance *instance) {
  return moveInHistory(instance, false);
}

bool my_plug_redo(MyPluginInstance *instance) {
  return moveInHistory(instance, true);
}

void my_plug_begin_gesture(MyPluginInstance *instance, ModuleId module, const std::string& parameter) {
  if (const auto slot = instance->slots.findSlot(module, parameter)) {
    instance->slotOutbox.beginGesture(*slot);
    my_plug_request_host_events(instance);
  }
}

void my_plug_end_gesture(MyPluginInstance *instance, ModuleId module, const std::string& parameter) {
  if (const auto slot = instance->slots.findSlot(module, parameter)) {
    instance->slotOutbox.endGesture(*slot);
    my_plug_request_host_events(instance);
  }
}

std::expected<void, std::string> my_plug_load_preset(MyPluginInstance *instance, const std::string& text, std::string name) {
  auto loaded = loadModel(&instance->registry, text);

  if (!loaded) {
    return std::unexpected(loaded.error());
  }

  my_plug_sync_slot_values(instance);

  // Загрузка — шаг отмены: случайно выбранный пресет не уносит правки (D-123)
  UndoState before = makeUndoState(instance);

  replaceKeepingSlots(instance, std::move(*loaded), std::move(name));
  instance->history.push(std::move(before), true);
  markDirty(instance);

  return {};
}

std::expected<void, std::string> my_plug_save_preset(MyPluginInstance *instance, const std::string& name, PRESET_WRITE mode) {
  if (!instance->presetLibrary) {
    return std::unexpected("система не сообщает домашнюю папку");
  }

  my_plug_sync_slot_values(instance);

  if (const auto written = instance->presetLibrary->write(name, saveModel(*instance->model), mode); !written) {
    return written;
  }

  instance->presetName = name;
  instance->modelRevision++;
  markDirty(instance);

  return {};
}
