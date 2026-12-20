#include "./pluginWindow.h"

#include <RmlUi/Core.h>
#include <RmlUi_Renderer_GL3.h>
#include <pugl/gl.h>
#include <pugl/pugl.h>

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <optional>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

#include "../editorBackend/editorBackend.h"
#include "../editorDocument/editorDocument.h"
#include "../editorView/editorView.h"
#include "../logoImage/logoImage.h"
#include "../metalTextures/metalTextures.h"
#include "../rmlRuntime/rmlRuntime.h"
#include "../x11Keyboard/x11Keyboard.h"

namespace {
  constexpr uint32_t DEFAULT_WIDTH = 1200;
  constexpr uint32_t DEFAULT_HEIGHT = 780;

  constexpr uintptr_t OWN_TIMER_ID = 1;
  constexpr double OWN_TIMER_PERIOD = 1.0 / 60.0;

  // Функции OpenGL загружаются один раз на процесс, а окон может быть много
  int s_glUsers = 0;

  int toRmlModifiers(PuglMods mods) {
    int result = 0;

    if (mods & PUGL_MOD_SHIFT) {
      result |= Rml::Input::KM_SHIFT;
    }

    if (mods & PUGL_MOD_CTRL) {
      result |= Rml::Input::KM_CTRL;
    }

    if (mods & PUGL_MOD_ALT) {
      result |= Rml::Input::KM_ALT;
    }

    return result;
  }

  Rml::Input::KeyIdentifier toRmlKey(uint32_t key) {
    switch (key) {
      case PUGL_KEY_BACKSPACE:
        return Rml::Input::KI_BACK;
      case PUGL_KEY_DELETE:
        return Rml::Input::KI_DELETE;
      case PUGL_KEY_ENTER:
        return Rml::Input::KI_RETURN;
      case PUGL_KEY_ESCAPE:
        return Rml::Input::KI_ESCAPE;
      case PUGL_KEY_SPACE:
        return Rml::Input::KI_SPACE;
      // pugl отдаёт символ без Shift: '=' и на Ctrl+=, и на Ctrl++
      case '=':
        return Rml::Input::KI_OEM_PLUS;
      case '-':
        return Rml::Input::KI_OEM_MINUS;
      case PUGL_KEY_PAD_ADD:
        return Rml::Input::KI_ADD;
      case PUGL_KEY_PAD_SUBTRACT:
        return Rml::Input::KI_SUBTRACT;
      case PUGL_KEY_LEFT:
        return Rml::Input::KI_LEFT;
      case PUGL_KEY_RIGHT:
        return Rml::Input::KI_RIGHT;
      case PUGL_KEY_HOME:
        return Rml::Input::KI_HOME;
      case PUGL_KEY_END:
        return Rml::Input::KI_END;
      default:
        // pugl отдаёт букву без Shift, строчную: у RmlUi буквы идут подряд от KI_A
        if (key >= 'a' && key <= 'z') {
          return (Rml::Input::KeyIdentifier)(Rml::Input::KI_A + (key - 'a'));
        }

        return Rml::Input::KI_UNKNOWN;
    }
  }

  void writeFrame(const std::string& path, uint32_t width, uint32_t height) {
    std::vector<unsigned char> pixels((size_t)width * height * 3);

    glPixelStorei(GL_PACK_ALIGNMENT, 1);
    glReadPixels(0, 0, (GLsizei)width, (GLsizei)height, GL_RGB, GL_UNSIGNED_BYTE, pixels.data());

    FILE* file = std::fopen(path.c_str(), "wb");

    if (!file) {
      return;
    }

    std::fprintf(file, "P6 %u %u 255\n", width, height);

    for (uint32_t row = height; row > 0; row--) {
      std::fwrite(&pixels[(size_t)(row - 1) * width * 3], 3, width, file);
    }

    std::fclose(file);
  }

  /**
   * Рендерер RmlUi, который отдаёт текстуры металла и логотип по именам sint:... из стилей.
   * Остальные картинки грузит как обычно
   */
  class EditorRenderer final : public RenderInterface_GL3 {
    public:
      Rml::TextureHandle LoadTexture(Rml::Vector2i& dimensions, const Rml::String& source) override {
        const TextureImage* image = findMetalTexture(source);

        if (!image) {
          image = findLogoImage(source);
        }

        if (image) {
          dimensions = Rml::Vector2i(image->width, image->height);

          return this->GenerateTexture(image->pixels, dimensions);
        }

        return RenderInterface_GL3::LoadTexture(dimensions, source);
      }
  };
}

struct PluginWindow::Implementation {
  EditorBackend& backend;
  PuglWorld* world = nullptr;
  PuglView* view = nullptr;
  std::unique_ptr<EditorRenderer> renderer;
  Rml::Context* context = nullptr;
  std::unique_ptr<EditorView> editor;
  uint32_t width = DEFAULT_WIDTH;
  uint32_t height = DEFAULT_HEIGHT;
  double scale = 1.0;
  bool isDirty = true;
  uint64_t frameCount = 0;
  std::optional<std::string> capturePath;

  explicit Implementation(EditorBackend& backend) : backend(backend) {}

  static PuglStatus onEvent(PuglView* view, const PuglEvent* event) {
    return ((Implementation*)puglGetHandle(view))->handle(event);
  }

  /**
   * Вызывается из PUGL_REALIZE: контекст OpenGL уже активен
   */
  void realize() {
    std::string message;

    if (s_glUsers == 0 && !RmlGL3::Initialize(&message)) {
      std::fprintf(stderr, "SIN-T: OpenGL не инициализирован: %s\n", message.c_str());
      return;
    }

    s_glUsers++;
    acquireRmlRuntime();

    this->renderer = std::make_unique<EditorRenderer>();
    this->renderer->SetViewport((int)this->width, (int)this->height);

    const std::string name = "sint-" + std::to_string((uintptr_t)this);

    this->context = Rml::CreateContext(name, Rml::Vector2i((int)this->width, (int)this->height), this->renderer.get());
    this->context->SetDensityIndependentPixelRatio((float)this->scale);

    Rml::ElementDocument* document = this->context->LoadDocumentFromMemory(EDITOR_DOCUMENT);

    document->Show();

    this->editor = std::make_unique<EditorView>(document, this->backend, [this] {
      puglGrabFocus(this->view);
    });
  }

  /**
   * Контекст OpenGL ещё активен
   */
  void unrealize() {
    if (!this->context) {
      return;
    }

    this->editor.reset();
    Rml::RemoveContext(this->context->GetName());
    this->context = nullptr;

    Rml::ReleaseRenderManagers();
    this->renderer.reset();

    releaseRmlRuntime();

    if (--s_glUsers == 0) {
      RmlGL3::Shutdown();
    }
  }

  void resize(uint32_t width, uint32_t height) {
    this->width = width;
    this->height = height;

    if (this->context) {
      this->renderer->SetViewport((int)width, (int)height);
      this->context->SetDimensions(Rml::Vector2i((int)width, (int)height));
      this->isDirty = true;
    }
  }

  void expose() {
    if (!this->context) {
      return;
    }

    this->context->Update();
    // Clear до BeginFrame, как в бэкендах RmlUi: Clear оставляет цвет очистки непрозрачным,
    // а BeginFrame возвращает прозрачный. Иначе слои для box-shadow и фильтров заливаются чёрным
    this->renderer->Clear();
    this->renderer->BeginFrame();
    this->context->Render();
    this->renderer->EndFrame();
    this->isDirty = false;
    this->frameCount++;

    if (this->capturePath) {
      writeFrame(*this->capturePath, this->width, this->height);
      this->capturePath.reset();
    }
  }

  PuglStatus handle(const PuglEvent* event) {
    switch (event->type) {
      case PUGL_REALIZE:
        this->realize();
        return PUGL_SUCCESS;
      case PUGL_UNREALIZE:
        this->unrealize();
        return PUGL_SUCCESS;
      case PUGL_CONFIGURE:
        this->resize((uint32_t)event->configure.width, (uint32_t)event->configure.height);
        return PUGL_SUCCESS;
      case PUGL_EXPOSE:
        this->expose();
        return PUGL_SUCCESS;
      case PUGL_TIMER:
        this->advance();
        return PUGL_SUCCESS;
      default:
        break;
    }

    if (!this->context) {
      return PUGL_SUCCESS;
    }

    switch (event->type) {
      case PUGL_MOTION:
        this->context->ProcessMouseMove((int)event->motion.x, (int)event->motion.y, toRmlModifiers(event->motion.state));
        break;
      case PUGL_BUTTON_PRESS:
        this->context->ProcessMouseButtonDown((int)event->button.button, toRmlModifiers(event->button.state));
        break;
      case PUGL_BUTTON_RELEASE:
        this->context->ProcessMouseButtonUp((int)event->button.button, toRmlModifiers(event->button.state));
        break;
      case PUGL_SCROLL:
        // У pugl вверх и вправо положительны, у RmlUi вниз и вправо
        this->context->ProcessMouseWheel(Rml::Vector2f((float)event->scroll.dx, (float)-event->scroll.dy), toRmlModifiers(event->scroll.state));
        break;
      case PUGL_POINTER_OUT:
        this->context->ProcessMouseLeave();
        break;
      case PUGL_FOCUS_OUT:
        if (this->editor) {
          this->editor->releaseKeys();
        }
        break;
      // Нужен ли кадр после клавиши, решает редактор в update: зажатая клавиша повторяется десятки раз в секунду,
      // а Space или неизвестная клавиша ничего на экране не меняют
      case PUGL_KEY_PRESS:
        this->context->ProcessKeyDown(this->findKey(event->key), toRmlModifiers(event->key.state));
        return PUGL_SUCCESS;
      case PUGL_KEY_RELEASE:
        this->context->ProcessKeyUp(this->findKey(event->key), toRmlModifiers(event->key.state));
        return PUGL_SUCCESS;
      case PUGL_TEXT:
        // Управляющие символы уже пришли как нажатие клавиши
        if (event->text.character >= 0x20 && event->text.character != 0x7F) {
          this->context->ProcessTextInput(Rml::String(event->text.string));
        }

        // Текст меняет экран, только если его есть куда ввести: зажатый Space тоже присылает пробелы
        if (Rml::Element* focused = this->context->GetFocusElement(); !focused || focused->GetTagName() != "input") {
          return PUGL_SUCCESS;
        }

        break;
      default:
        return PUGL_SUCCESS;
    }

    this->isDirty = true;

    return PUGL_SUCCESS;
  }

  /**
   * Клавиша для RmlUi. Символ от pugl в нелатинской раскладке — мусор, поэтому он берётся из раскладок X11
   */
  Rml::Input::KeyIdentifier findKey(const PuglKeyEvent& key) const {
    return toRmlKey(findShortcutKey(puglGetNativeWorld(this->world), key.key, key.keycode));
  }

  bool isRedrawNeeded() const {
    return this->isDirty || this->capturePath.has_value() || (this->context && this->context->GetNextUpdateDelay() <= 0.0);
  }

  /**
   * Сверяет вид с моделью и просит кадр, если есть что показать
   */
  void advance() {
    if (this->editor && this->editor->update()) {
      this->isDirty = true;
    }

    if (this->isRedrawNeeded()) {
      puglObscureView(this->view);
    }
  }
};

PluginWindow::PluginWindow(EditorBackend& backend) : implementation(std::make_unique<Implementation>(backend)) {
  Implementation& self = *this->implementation;

  self.world = puglNewWorld(PUGL_MODULE, 0);

  // На X11 puglNewWorld возвращает nullptr, если не удалось открыть дисплей
  if (!self.world) {
    throw std::runtime_error("Не удалось создать окружение pugl");
  }

  puglSetWorldString(self.world, PUGL_CLASS_NAME, "SintEditor");

  self.view = puglNewView(self.world);

  if (!self.view) {
    puglFreeWorld(self.world);
    throw std::runtime_error("Не удалось создать окно pugl");
  }

  puglSetHandle(self.view, &self);
  puglSetBackend(self.view, puglGlBackend());
  puglSetEventFunc(self.view, Implementation::onEvent);
  puglSetSizeHint(self.view, PUGL_DEFAULT_SIZE, self.width, self.height);
  puglSetViewHint(self.view, PUGL_CONTEXT_API, PUGL_OPENGL_API);
  puglSetViewHint(self.view, PUGL_CONTEXT_VERSION_MAJOR, 3);
  puglSetViewHint(self.view, PUGL_CONTEXT_VERSION_MINOR, 3);
  puglSetViewHint(self.view, PUGL_CONTEXT_PROFILE, PUGL_OPENGL_CORE_PROFILE);
  puglSetViewHint(self.view, PUGL_STENCIL_BITS, 8);
  puglSetViewHint(self.view, PUGL_DOUBLE_BUFFER, 1);
}

PluginWindow::~PluginWindow() {
  Implementation& self = *this->implementation;

  puglFreeView(self.view);
  puglFreeWorld(self.world);
}

bool PluginWindow::attach(uintptr_t parent) {
  Implementation& self = *this->implementation;

  puglSetParent(self.view, (PuglNativeView)parent);

  return puglRealize(self.view) == PUGL_SUCCESS;
}

bool PluginWindow::show() {
  return puglShow(this->implementation->view, PUGL_SHOW_PASSIVE) == PUGL_SUCCESS;
}

bool PluginWindow::hide() {
  return puglHide(this->implementation->view) == PUGL_SUCCESS;
}

uint32_t PluginWindow::getWidth() const {
  return this->implementation->width;
}

uint32_t PluginWindow::getHeight() const {
  return this->implementation->height;
}

bool PluginWindow::setSize(uint32_t width, uint32_t height) {
  Implementation& self = *this->implementation;

  self.width = width;
  self.height = height;

  // Хост может задать размер до встраивания, текущего размера у окна тогда ещё нет
  return puglSetSizeHint(self.view, self.context ? PUGL_CURRENT_SIZE : PUGL_DEFAULT_SIZE, width, height) == PUGL_SUCCESS;
}

void PluginWindow::setScale(double scale) {
  Implementation& self = *this->implementation;

  self.scale = scale;

  if (self.context) {
    self.context->SetDensityIndependentPixelRatio((float)scale);
    self.isDirty = true;
  } else {
    self.width = (uint32_t)std::lround(DEFAULT_WIDTH * scale);
    self.height = (uint32_t)std::lround(DEFAULT_HEIGHT * scale);
    puglSetSizeHint(self.view, PUGL_DEFAULT_SIZE, self.width, self.height);
  }
}

void PluginWindow::tick() {
  Implementation& self = *this->implementation;

  self.advance();
  puglUpdate(self.world, 0.0);
}

void PluginWindow::startOwnTimer() {
  puglStartTimer(this->implementation->view, OWN_TIMER_ID, OWN_TIMER_PERIOD);
}

void PluginWindow::captureFrame(std::string path) {
  this->implementation->capturePath = std::move(path);
}

uint64_t PluginWindow::getFrameCount() const {
  return this->implementation->frameCount;
}

void PluginWindow::openGraph(std::optional<uint32_t> generator) {
  if (this->implementation->editor) {
    this->implementation->editor->openGraph(generator);
  }
}

void PluginWindow::setFocused(const std::set<uint32_t>& modules) {
  if (this->implementation->editor) {
    this->implementation->editor->setFocused(modules);
    this->implementation->isDirty = true;
  }
}

void PluginWindow::hover(int x, int y) {
  if (Rml::Context* context = this->implementation->context) {
    context->ProcessMouseMove(x, y, 0);
    this->implementation->isDirty = true;
  }
}

void PluginWindow::rightClick(int x, int y) {
  if (Rml::Context* context = this->implementation->context) {
    context->ProcessMouseMove(x, y, 0);
    context->ProcessMouseButtonDown(1, 0);
    context->ProcessMouseButtonUp(1, 0);
    this->implementation->isDirty = true;
  }
}

void PluginWindow::zoomCanvas(int steps) {
  if (this->implementation->editor) {
    this->implementation->editor->zoomCanvas(steps);
    this->implementation->isDirty = true;
  }
}
