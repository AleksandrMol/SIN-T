#include "./readoutTable.h"

#include <utility>

#include "../planExchange/planExchange.h"

void ReadoutTable::sync(const SynthModel& model, PlanExchange* exchange) {
  for (auto it = this->entries.begin(); it != this->entries.end();) {
    const auto current = it++;
    const ModuleInstance* module = model.findModule(current->first);

    if (module && module->descriptor == current->second.descriptor) {
      continue;
    }

    if (exchange) {
      exchange->bury(std::move(current->second.cells));
    }

    this->entries.erase(current);
  }

  for (const auto& [id, module] : model.getModules()) {
    const std::vector<ReadoutDescriptor>& readouts = module.descriptor->readouts;

    if (readouts.empty() || this->entries.contains(id)) {
      continue;
    }

    Entry entry = { module.descriptor, std::make_unique<ReadoutCell[]>(readouts.size()) };

    writeIdleReadouts({ entry.cells.get(), &readouts });
    this->entries.emplace(id, std::move(entry));
  }
}

ReadoutCell* ReadoutTable::find(ModuleId module) const {
  const auto entry = this->entries.find(module);

  return entry != this->entries.end() ? entry->second.cells.get() : nullptr;
}

std::optional<float> ReadoutTable::read(ModuleId module, std::string_view key) {
  const auto entry = this->entries.find(module);

  if (entry == this->entries.end()) {
    return std::nullopt;
  }

  const std::vector<ReadoutDescriptor>& readouts = entry->second.descriptor->readouts;

  for (size_t index = 0; index < readouts.size(); index++) {
    if (readouts[index].key == key) {
      return takeReadout(entry->second.cells[index], readouts[index].kind);
    }
  }

  return std::nullopt;
}

void ReadoutTable::writeIdle() const {
  for (const ReadoutTarget& target : this->listTargets()) {
    writeIdleReadouts(target);
  }
}

std::vector<ReadoutTarget> ReadoutTable::listTargets() const {
  std::vector<ReadoutTarget> targets;

  for (const auto& [id, entry] : this->entries) {
    targets.push_back({ entry.cells.get(), &entry.descriptor->readouts });
  }

  return targets;
}
