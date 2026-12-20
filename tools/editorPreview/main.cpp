// Открывает окно редактора настоящего плагина и сохраняет кадр: так внешний вид проверяется без DAW.
// Запуск: sint_editor_preview <кадр.ppm> [--open] [--preset файл] [--scale 1.5] [--zoom шаги] [--resize ШxВ] [--hold секунды]
// --zoom масштабирует холст на столько шагов Ctrl+= (отрицательные отдаляют)
// --focus N ставит фокус на N первых модулей показанного графа
// --note проигрывает начало ноты без вывода звука и оставляет указатель ENV на кадре
// --hover X,Y наводит мышь на точку окна без нажатия
// --right-click X,Y делает ПКМ в точке окна после остальных настроек: кадр с меню по месту
// --hold держит окно открытым: за это время в него можно отправить события мыши снаружи
// --bench БЛОКИxМАРШРУТЫ собирает большую схему и меряет путь от правки до готового кадра с настоящим OpenGL
// Только для разработки, в плагин не входит.

#include <X11/Xlib.h>

#include <algorithm>
#include <array>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <functional>
#include <optional>
#include <utility>
#include <set>
#include <sstream>
#include <string>
#include <thread>
#include <vector>

#include "../../clap/clap.h"
#include "../../gui/pluginWindow/pluginWindow.h"
#include "../../plugin/plugin.h"
#include "../editorBench/largePatch.h"

// Окно редактора объявлено в plugin/editor.cpp, а здесь нужен только его PluginWindow
extern PluginWindow& my_plugin_get_editor_window(MyPluginInstance* instance);

namespace {
  clap_id s_timerId = 1;

  const clap_host_timer_support_t s_hostTimer = {
    .register_timer = [](const clap_host_t*, uint32_t, clap_id* id) {
      *id = s_timerId;
      return true;
    },
    .unregister_timer = [](const clap_host_t*, clap_id) {
      return true;
    },
  };

  const clap_host_t s_host = {
    .clap_version = CLAP_VERSION_INIT,
    .host_data = nullptr,
    .name = "sint editor preview",
    .vendor = "",
    .url = "",
    .version = "0",
    .get_extension = [](const clap_host_t*, const char* id) -> const void* {
      return !std::strcmp(id, CLAP_EXT_TIMER_SUPPORT) ? &s_hostTimer : nullptr;
    },
    .request_restart = [](const clap_host_t*) {},
    .request_process = [](const clap_host_t*) {},
    .request_callback = [](const clap_host_t*) {},
  };
}

int main(int argc, char** argv) {
  if (argc < 2) {
    std::fprintf(stderr, "Запуск: sint_editor_preview <кадр.ppm> [--open] [--preset файл]\n");
    return 1;
  }

  bool isVoiceOpen = false;
  bool playNote = false;
  double scale = 1.0;
  int holdMilliseconds = 0;
  int zoomSteps = 0;
  int focusCount = 0;
  uint32_t resizeWidth = 0;
  uint32_t resizeHeight = 0;
  size_t benchBlocks = 0;
  size_t benchRoutes = 0;
  std::string presetPath;
  std::optional<std::pair<int, int>> rightClick;
  std::optional<std::pair<int, int>> hover;

  for (int index = 2; index < argc; index++) {
    if (!std::strcmp(argv[index], "--open")) {
      isVoiceOpen = true;
    } else if (!std::strcmp(argv[index], "--note")) {
      playNote = true;
    } else if (!std::strcmp(argv[index], "--preset") && index + 1 < argc) {
      presetPath = argv[++index];
    } else if (!std::strcmp(argv[index], "--scale") && index + 1 < argc) {
      scale = std::atof(argv[++index]);
    } else if (!std::strcmp(argv[index], "--focus") && index + 1 < argc) {
      focusCount = std::atoi(argv[++index]);
    } else if (!std::strcmp(argv[index], "--zoom") && index + 1 < argc) {
      zoomSteps = std::atoi(argv[++index]);
    } else if (!std::strcmp(argv[index], "--hold") && index + 1 < argc) {
      holdMilliseconds = (int)(std::atof(argv[++index]) * 1000.0);
    } else if ((!std::strcmp(argv[index], "--right-click") || !std::strcmp(argv[index], "--hover")) && index + 1 < argc) {
      auto& target = !std::strcmp(argv[index], "--hover") ? hover : rightClick;
      int x = 0;
      int y = 0;

      if (std::sscanf(argv[++index], "%d,%d", &x, &y) == 2) {
        target = { x, y };
      }
    } else if (!std::strcmp(argv[index], "--resize") && index + 1 < argc) {
      std::sscanf(argv[++index], "%ux%u", &resizeWidth, &resizeHeight);
    } else if (!std::strcmp(argv[index], "--bench") && index + 1 < argc) {
      std::sscanf(argv[++index], "%zux%zu", &benchBlocks, &benchRoutes);
    }
  }

  const auto* factory = (const clap_plugin_factory_t*)clap_entry.get_factory(CLAP_PLUGIN_FACTORY_ID);
  const clap_plugin_t* plugin = factory->create_plugin(factory, &s_host, factory->get_plugin_descriptor(factory, 0)->id);

  if (!plugin->init(plugin)) {
    return 1;
  }

  auto* instance = my_plugin_instance(plugin);

  if (!presetPath.empty()) {
    std::ifstream file(presetPath, std::ios::binary);
    std::stringstream text;

    text << file.rdbuf();

    if (!my_plug_load_preset(instance, text.str(), "preview")) {
      std::fprintf(stderr, "Пресет не загружен\n");
      return 1;
    }
  }

  const LargePatch patch = benchBlocks > 0 ? buildLargePatch(instance, benchBlocks, benchRoutes) : LargePatch{};
  const auto* gui = (const clap_plugin_gui_t*)plugin->get_extension(plugin, CLAP_EXT_GUI);
  const auto* timer = (const clap_plugin_timer_support_t*)plugin->get_extension(plugin, CLAP_EXT_TIMER_SUPPORT);

  if (!gui->create(plugin, CLAP_WINDOW_API_X11, false)) {
    std::fprintf(stderr, "Окно не создано\n");
    return 1;
  }

  gui->set_scale(plugin, scale);

  uint32_t width = 0;
  uint32_t height = 0;

  gui->get_size(plugin, &width, &height);

  Display* display = XOpenDisplay(nullptr);

  if (!display) {
    std::fprintf(stderr, "Нет дисплея\n");
    return 1;
  }

  const Window parent = XCreateSimpleWindow(display, DefaultRootWindow(display), 0, 0, width, height, 0, 0, 0);

  XStoreName(display, parent, "SIN-T preview");
  XMapWindow(display, parent);
  XSync(display, False);

  clap_window_t window{};

  window.api = CLAP_WINDOW_API_X11;
  window.x11 = parent;

  if (!gui->set_parent(plugin, &window) || !gui->show(plugin)) {
    std::fprintf(stderr, "Окно не встроено\n");
    return 1;
  }

  const auto pump = [&](int milliseconds) {
    const auto end = std::chrono::steady_clock::now() + std::chrono::milliseconds(milliseconds);

    while (std::chrono::steady_clock::now() < end) {
      timer->on_timer(plugin, s_timerId);
      std::this_thread::sleep_for(std::chrono::milliseconds(16));
    }
  };

  pump(400);

  // --voice открывает первый генератор, --focus берёт модули показанного графа
  std::optional<uint32_t> graph;

  if (isVoiceOpen) {
    for (const auto& [id, module] : instance->model->getModules()) {
      if (module.descriptor->role == MODULE_ROLE::GENERATOR) {
        graph = id;
        my_plugin_get_editor_window(instance).openGraph(id);
        break;
      }
    }

    pump(300);
  }

  if (focusCount > 0) {
    std::set<uint32_t> modules;

    for (const auto& [id, module] : instance->model->getModules()) {
      if (module.owner == graph && (int)modules.size() < focusCount) {
        modules.insert(id);
      }
    }

    my_plugin_get_editor_window(instance).setFocused(modules);
    pump(300);
  }

  if (zoomSteps != 0) {
    my_plugin_get_editor_window(instance).zoomCanvas(zoomSteps);
    pump(300);
  }

  if (resizeWidth > 0) {
    XResizeWindow(display, parent, resizeWidth, resizeHeight);
    XSync(display, False);
    gui->set_size(plugin, resizeWidth, resizeHeight);
    pump(300);
  }

  if (hover) {
    my_plugin_get_editor_window(instance).hover(hover->first, hover->second);
    pump(300);
  }

  if (rightClick) {
    my_plugin_get_editor_window(instance).rightClick(rightClick->first, rightClick->second);
    pump(300);
  }

  if (benchBlocks > 0) {
    PluginWindow& window = my_plugin_get_editor_window(instance);

    window.openGraph(patch.generator);
    pump(500);

    // От правки до кадра, как при настоящей работе: кадры идут с паузой, а не вплотную
    const auto measure = [&](const char* name, const std::function<void(int)>& change) {
      std::vector<double> samples;

      for (int index = 0; index < 40; index++) {
        const uint64_t frames = window.getFrameCount();
        const auto start = std::chrono::steady_clock::now();

        change(index);

        while (window.getFrameCount() == frames) {
          timer->on_timer(plugin, s_timerId);
        }

        samples.push_back(std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - start).count());
        pump(32);
      }

      std::ranges::sort(samples);
      std::printf("%-12s медиана %7.2f  худший %7.2f мс\n", name, samples[samples.size() / 2], samples.back());
    };

    std::printf("Блоков на холсте %zu, маршрутов %zu\n", patch.blockCount, patch.routeCount);

    measure("структура", [&](int index) {
      (void)my_plug_apply_command(instance, SetModuleEnabled{ patch.lastBlock, index % 2 != 0 });
    });

    measure("значение", [&](int index) {
      const float value = index % 2 != 0 ? 0.8f : 0.2f;
      const ModuleInstance* module = instance->model->findModule(patch.valueModule);

      for (const ParameterDescriptor& parameter : module->descriptor->parameters) {
        if (parameter.key == patch.valueParameter) {
          (void)my_plug_apply_command(instance, SetParameter{ patch.valueModule, parameter.key, toReal(parameter, value) });
        }
      }
    });

    measure("блок", [&](int index) {
      (void)my_plug_apply_command(instance, SetModulePosition{ patch.lastBlock, { 40.0f + (float)index, 40.0f } });
    });

    // Шаг масштаба холста перекладывает всю схему (D-120)
    measure("масштаб", [&](int index) {
      window.zoomCanvas(index % 2 != 0 ? 1 : -1);
    });
  }

  pump(holdMilliseconds);

  if (playNote && plugin->activate(plugin, 48000, 1, 384)) {
    PluginWindow& window = my_plugin_get_editor_window(instance);
    std::array<float, 384> left{}, right{};
    std::vector<double> samples;

    instance->engine.noteOn({ -1, 0, 0, 60 }, 1.0f);

    // 40 шагов по 8 мс звука. Замеряем только работу редактора, без DSP и ожидания следующего тика.
    for (int step = 0; step < 40; step++) {
      instance->engine.process(left.data(), right.data(), 384);
      const uint64_t before = window.getFrameCount();
      const auto start = std::chrono::steady_clock::now();

      timer->on_timer(plugin, s_timerId);

      if (window.getFrameCount() != before) {
        samples.push_back(std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - start).count());
      }

      std::this_thread::sleep_for(std::chrono::milliseconds(16));
    }

    std::ranges::sort(samples);
    std::printf("Кадров при игре %zu из 40, медиана %.2f мс\n", samples.size(), samples.empty() ? 0.0 : samples[samples.size() / 2]);
  } else {
    playNote = false;
  }

  // Окно рисует только при изменениях: за время простоя не должно появиться ни одного кадра
  PluginWindow& editor = my_plugin_get_editor_window(instance);
  const uint64_t framesBefore = editor.getFrameCount();

  pump(500);
  std::printf("Кадров за 0,5 с простоя: %llu\n", (unsigned long long)(editor.getFrameCount() - framesBefore));

  editor.captureFrame(argv[1]);
  pump(300);

  gui->destroy(plugin);
  if (playNote) {
    plugin->deactivate(plugin);
  }
  plugin->destroy(plugin);
  XDestroyWindow(display, parent);
  XCloseDisplay(display);

  return 0;
}
