#include "./presetLibrary.h"

#include <algorithm>
#include <cerrno>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <sstream>
#include <system_error>

#ifdef __linux__
#include <fcntl.h>
#elif defined(_WIN32)
#include <windows.h>
#endif

namespace {
  /**
   * Проверка свободного имени и публикация готового файла должны быть одной операцией (D-059).
   */
  void publishNew(const std::filesystem::path& temporary, const std::filesystem::path& path, std::error_code& error) {
#ifdef __linux__
    if (renameat2(AT_FDCWD, temporary.c_str(), AT_FDCWD, path.c_str(), RENAME_NOREPLACE) != 0) {
      error = std::error_code(errno, std::generic_category());
    }
#elif defined(_WIN32)
    if (!MoveFileW(temporary.c_str(), path.c_str())) {
      error = std::error_code((int)GetLastError(), std::system_category());
    }
#else
    std::filesystem::create_hard_link(temporary, path, error);

    if (!error) {
      std::error_code ignored;
      std::filesystem::remove(temporary, ignored);
    }
#endif
  }
}

std::optional<std::filesystem::path> findPresetDirectory() {
#ifdef _WIN32
  const char* base = std::getenv("APPDATA");

  if (!base || !*base) {
    return std::nullopt;
  }

  return std::filesystem::path(base) / "SIN-T" / "presets";
#else
  // HOME, а не XDG_DATA_HOME: в flatpak-хосте XDG указывает внутрь песочницы,
  // и у каждого хоста оказались бы свои пресеты
  const char* base = std::getenv("HOME");

  if (!base || !*base) {
    return std::nullopt;
  }

  return std::filesystem::path(base) / ".local" / "share" / "SIN-T" / "presets";
#endif
}

PresetLibrary::PresetLibrary(std::filesystem::path directory) : directory(std::move(directory)) {}

std::vector<std::string> PresetLibrary::list() const {
  std::vector<std::string> names;
  std::error_code error;

  for (const auto& entry : std::filesystem::directory_iterator(this->directory, error)) {
    if (entry.path().extension() == PRESET_EXTENSION) {
      names.push_back(entry.path().stem().string());
    }
  }

  std::ranges::sort(names);

  return names;
}

/**
 * Имя приходит от пользователя и не должно выводить из папки пресетов
 */
std::optional<std::filesystem::path> PresetLibrary::makePath(const std::string& name) const {
  const bool isAllowed = !name.empty()
    && name != "."
    && name != ".."
    && name.find_first_of("/\\:*?\"<>|") == std::string::npos;

  if (!isAllowed) {
    return std::nullopt;
  }

  return this->directory / (name + std::string(PRESET_EXTENSION));
}

std::expected<std::string, std::string> PresetLibrary::read(const std::string& name) const {
  const auto path = this->makePath(name);

  if (!path) {
    return std::unexpected("неверное имя пресета \"" + name + "\"");
  }

  return readTextFile(*path);
}

std::expected<void, std::string> PresetLibrary::write(const std::string& name, std::string_view text, PRESET_WRITE mode) const {
  const auto path = this->makePath(name);

  if (!path) {
    return std::unexpected("неверное имя пресета \"" + name + "\"");
  }

  std::error_code error;

  std::filesystem::create_directories(this->directory, error);

  if (error) {
    return std::unexpected("не удалось создать папку пресетов: " + error.message());
  }

  // В одной папке могут писать несколько хостов. Имя лишь уменьшает число коллизий,
  // владение временным файлом гарантирует эксклюзивное открытие.
  const auto stamp = std::chrono::steady_clock::now().time_since_epoch().count();
  std::filesystem::path temporary;
  std::ofstream file;

  for (int attempt = 0; attempt < 16; ++attempt) {
    temporary = this->directory / (".sint-" + std::to_string(stamp) + "-" + std::to_string(attempt) + ".tmp");
    file.open(temporary, std::ios::binary | std::ios::noreplace);

    if (file.is_open() || errno != EEXIST) {
      break;
    }
  }

  if (!file.is_open()) {
    return std::unexpected("не удалось создать временный файл для пресета \"" + name + "\"");
  }

  file.write(text.data(), (std::streamsize)text.size());
  file.close();

  if (!file) {
    std::filesystem::remove(temporary, error);

    return std::unexpected("не удалось записать пресет \"" + name + "\"");
  }

  if (mode == PRESET_WRITE::CREATE) {
    publishNew(temporary, *path, error);
  } else {
    std::filesystem::rename(temporary, *path, error);
  }

  if (error) {
    std::error_code ignored;
    std::filesystem::remove(temporary, ignored);

    if (error == std::errc::file_exists) {
      return std::unexpected("пресет \"" + name + "\" уже есть");
    }

    return std::unexpected("не удалось записать пресет \"" + name + "\": " + error.message());
  }

  return {};
}

std::expected<std::string, std::string> readTextFile(const std::filesystem::path& path) {
  std::ifstream file(path, std::ios::binary);

  if (!file) {
    return std::unexpected("не удалось открыть файл " + path.string());
  }

  std::ostringstream text;

  text << file.rdbuf();

  if (file.bad()) {
    return std::unexpected("не удалось прочитать файл " + path.string());
  }

  return text.str();
}
