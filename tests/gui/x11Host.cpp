#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <dlfcn.h>
#include <string>

#include "../../clap/clap.h"

namespace {
  const clap_host_timer_support_t timer = {
    .register_timer = [](const clap_host_t*, uint32_t, clap_id*) { return false; },
    .unregister_timer = [](const clap_host_t*, clap_id) { return false; },
  };

  const clap_host_t host = {
    .clap_version = CLAP_VERSION_INIT,
    .host_data = nullptr,
    .name = "SIN-T X11 test",
    .vendor = "",
    .url = "",
    .version = "1",
    .get_extension = [](const clap_host_t*, const char* id) -> const void* {
      return std::strcmp(id, CLAP_EXT_TIMER_SUPPORT) == 0 ? &timer : nullptr;
    },
    .request_restart = [](const clap_host_t*) {},
    .request_process = [](const clap_host_t*) {},
    .request_callback = [](const clap_host_t*) {},
  };

  bool checkEditor(const clap_plugin_t* plugin, bool expectWindow) {
    const auto* gui = static_cast<const clap_plugin_gui_t*>(plugin->get_extension(plugin, CLAP_EXT_GUI));

    if (!gui || !gui->is_api_supported(plugin, CLAP_WINDOW_API_X11, false)) {
      return false;
    }

    for (int attempt = 0; attempt < 2; ++attempt) {
      const bool created = gui->create(plugin, CLAP_WINDOW_API_X11, false);

      if (created) {
        gui->destroy(plugin);
      }

      if (created != expectWindow) {
        std::fprintf(stderr, "gui.create: попытка %d, ожидали %d, получили %d\n", attempt + 1, expectWindow, created);
        return false;
      }
    }

    return true;
  }
}

int main(int argc, char** argv) {
  if (argc != 2) {
    return 1;
  }

  void* library = dlopen(argv[1], RTLD_NOW | RTLD_LOCAL);

  if (!library) {
    std::fprintf(stderr, "%s\n", dlerror());
    return 1;
  }

  const auto* entry = static_cast<const clap_plugin_entry_t*>(dlsym(library, "clap_entry"));

  if (!entry || !entry->init(argv[1])) {
    return 1;
  }

  const auto* factory = static_cast<const clap_plugin_factory_t*>(entry->get_factory(CLAP_PLUGIN_FACTORY_ID));
  const auto* plugin = factory ? factory->create_plugin(factory, &host, "com.chillyswim.sin-t") : nullptr;
  // При ручном запуске с X11 после двух отказов возвращаем дисплей тому же экземпляру
  const char* display = std::getenv("DISPLAY");
  const std::string originalDisplay = display ? display : "";
  bool passed = plugin && plugin->init(plugin) && unsetenv("DISPLAY") == 0 && checkEditor(plugin, false);

  if (passed && !originalDisplay.empty()) {
    passed = setenv("DISPLAY", originalDisplay.c_str(), 1) == 0 && checkEditor(plugin, true);
  }

  if (plugin) {
    plugin->destroy(plugin);
  }

  entry->deinit();
  dlclose(library);

  return passed ? 0 : 1;
}
