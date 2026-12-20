#include <doctest/doctest.h>

#include <barrier>
#include <chrono>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <string>
#include <thread>
#include <vector>

#include "../engine/presetLibrary/presetLibrary.h"

namespace {
  /**
   * Своя пустая папка на каждый тест
   */
  struct LibraryFixture {
    std::filesystem::path directory;
    PresetLibrary library;

    LibraryFixture()
      : directory(std::filesystem::temp_directory_path()
          / ("sint-tests-" + std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()))
          / "presets"),
        library(directory) {}

    ~LibraryFixture() {
      std::filesystem::remove_all(this->directory.parent_path());
    }
  };
}

TEST_CASE_FIXTURE(LibraryFixture, "Папки ещё нет: список пуст, первая запись её создаёт") {
  CHECK(this->library.list().empty());
  CHECK_FALSE(this->library.read("нет такого").has_value());

  REQUIRE(this->library.write("Первый", "текст", PRESET_WRITE::CREATE).has_value());

  CHECK(this->library.list() == std::vector<std::string>{ "Первый" });
  CHECK(*this->library.read("Первый") == "текст");
  CHECK(std::filesystem::exists(this->directory / "Первый.sintpreset"));
}

TEST_CASE_FIXTURE(LibraryFixture, "Список идёт по алфавиту и содержит только пресеты") {
  REQUIRE(this->library.write("b", "1", PRESET_WRITE::CREATE).has_value());
  REQUIRE(this->library.write("a", "2", PRESET_WRITE::CREATE).has_value());

  std::ofstream(this->directory / "notes.txt") << "не пресет";

  CHECK(this->library.list() == std::vector<std::string>{ "a", "b" });
}

TEST_CASE_FIXTURE(LibraryFixture, "Пресет не перезаписывается без явной просьбы (ТЗ §9.2, §9.3)") {
  REQUIRE(this->library.write("a", "старый", PRESET_WRITE::CREATE).has_value());

  CHECK_FALSE(this->library.write("a", "новый", PRESET_WRITE::CREATE).has_value());
  CHECK(*this->library.read("a") == "старый");

  REQUIRE(this->library.write("a", "новый", PRESET_WRITE::OVERWRITE).has_value());
  CHECK(*this->library.read("a") == "новый");
}

TEST_CASE_FIXTURE(LibraryFixture, "Сохранение не трогает временный файл другого экземпляра") {
  std::filesystem::create_directories(this->directory);
  const auto temporary = this->directory / "a.sintpreset.tmp";
  std::ofstream(temporary) << "чужие данные";

  REQUIRE(this->library.write("a", "первый", PRESET_WRITE::CREATE).has_value());
  REQUIRE(this->library.write("a", "второй", PRESET_WRITE::OVERWRITE).has_value());
  CHECK(readTextFile(temporary) == "чужие данные");
  CHECK(this->library.read("a") == "второй");
}

TEST_CASE_FIXTURE(LibraryFixture, "При одновременном создании сохраняется пресет единственного победителя (D-059)") {
  std::filesystem::create_directories(this->directory);
  const PresetLibrary other(this->directory);
  const std::string firstText(1024 * 1024, 'A');
  const std::string secondText = "B";

  constexpr int ATTEMPTS = 8;

  for (int attempt = 0; attempt < ATTEMPTS; ++attempt) {
    CAPTURE(attempt);
    const std::string name = std::to_string(attempt);
    std::barrier start(2);
    bool firstCreated = false;
    std::thread writer([&] {
      start.arrive_and_wait();
      firstCreated = this->library.write(name, firstText, PRESET_WRITE::CREATE).has_value();
    });

    start.arrive_and_wait();
    const bool secondCreated = other.write(name, secondText, PRESET_WRITE::CREATE).has_value();
    writer.join();

    REQUIRE(firstCreated != secondCreated);
    const auto saved = this->library.read(name);
    REQUIRE(saved.has_value());
    const bool matchesWinner = *saved == (firstCreated ? firstText : secondText);
    CHECK(matchesWinner);
  }

  CHECK(std::ranges::distance(std::filesystem::directory_iterator(this->directory)) == ATTEMPTS);
}

TEST_CASE_FIXTURE(LibraryFixture, "После записи не остаётся временных файлов") {
  REQUIRE(this->library.write("a", "текст", PRESET_WRITE::CREATE).has_value());

  size_t files = 0;

  for (const auto& entry : std::filesystem::directory_iterator(this->directory)) {
    files += entry.is_regular_file() ? 1 : 0;
  }

  CHECK(files == 1);
}

TEST_CASE_FIXTURE(LibraryFixture, "Имя не может вывести из папки пресетов") {
  for (const char* name : { "", ".", "..", "../outside", "a/b", "a\\b", "c:x", "a*", "a?" }) {
    CAPTURE(name);
    CHECK_FALSE(this->library.write(name, "текст", PRESET_WRITE::OVERWRITE).has_value());
    CHECK_FALSE(this->library.read(name).has_value());
  }

  CHECK_FALSE(std::filesystem::exists(this->directory.parent_path() / "outside.sintpreset"));
}

TEST_CASE_FIXTURE(LibraryFixture, "Запись в недоступное место возвращает ошибку") {
  std::filesystem::create_directories(this->directory.parent_path());
  std::ofstream(this->directory) << "файл вместо папки";

  CHECK_FALSE(this->library.write("a", "текст", PRESET_WRITE::OVERWRITE).has_value());
}

#ifndef _WIN32
TEST_CASE_FIXTURE(LibraryFixture, "CREATE сохраняет занятое имя даже у ссылки без целевого файла") {
  std::filesystem::create_directories(this->directory);
  const auto path = this->directory / "a.sintpreset";
  std::filesystem::create_symlink("missing", path);

  CHECK_FALSE(this->library.write("a", "текст", PRESET_WRITE::CREATE).has_value());
  CHECK(std::filesystem::is_symlink(path));
  CHECK(std::ranges::distance(std::filesystem::directory_iterator(this->directory)) == 1);
}

TEST_CASE("Папка пресетов строится от домашней папки, а не от XDG (D-020)") {
  const std::string home = std::getenv("HOME") ? std::getenv("HOME") : "";

  setenv("HOME", "/home/test", 1);
  setenv("XDG_DATA_HOME", "/sandbox/data", 1);

  const auto directory = findPresetDirectory();

  setenv("HOME", "", 1);
  CHECK_FALSE(findPresetDirectory().has_value());

  setenv("HOME", home.c_str(), 1);
  unsetenv("XDG_DATA_HOME");

  REQUIRE(directory.has_value());
  CHECK(*directory == std::filesystem::path("/home/test/.local/share/SIN-T/presets"));
}
#endif
