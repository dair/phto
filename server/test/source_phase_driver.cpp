#include <config/Config.h>
#include <imager/Imager.h>

#include <chrono>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <stdexcept>
#include <string>
#include <thread>

// A process boundary around public library operations. The optional callback
// pauses before a documented stage; no application-only fault hooks are added.
int main(int argc, char** argv) {
  try {
    if (argc != 7) {
      return 2;
    }
    auto cfg = config::loadConfig(argv[1]);
    const std::string operation = argv[3];
    if (operation == "config") {
      std::cout << "CONFIG OK\n";
      return 0;
    }
    imager::Imager library{cfg};
    const std::string pause = argv[4];
    bool paused = false;
    auto callback = [&](imager::ProcessingStage stage) {
      const bool selected = (pause == "reading" && stage == imager::ProcessingStage::Reading) ||
                            (pause == "hashing" && stage == imager::ProcessingStage::Hashing) ||
                            (pause == "storage" && stage == imager::ProcessingStage::WritingStorage);
      if (!selected || paused) {
        return;
      }
      paused = true;
      {
        std::ofstream event(argv[5]);
        event << pause << "\n";
        event.close();
        if (!event) {
          throw std::runtime_error("cannot publish source stage barrier");
        }
      }
      const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(15);
      while (!std::filesystem::exists(argv[6])) {
        if (std::chrono::steady_clock::now() >= deadline) {
          throw std::runtime_error("source stage barrier timeout");
        }
        std::this_thread::sleep_for(std::chrono::milliseconds(5));
      }
    };
    const auto result =
      operation == "dry" ? library.validateOnlyFile(argv[2], "", callback) : library.addFile(argv[2], "", callback);
    std::cout << static_cast<int>(result.code) << " " << result.id << "\n";
    if (!result.message.empty()) {
      std::cerr << result.message << "\n";
    }
    return result.code == imager::ErrorCode::Ok ? 0 : 1;
  } catch (const std::exception& error) {
    std::cerr << error.what() << "\n";
    return 2;
  }
}
