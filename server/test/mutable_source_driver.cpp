#include <config/Config.h>
#include <imager/Imager.h>

#include <chrono>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <stdexcept>
#include <thread>

// Public-API process driver: pause at the public stage callback after validation
// and hashing, before storage opens the mutable source again. No production hook.
int main(int argc, char** argv) {
  try {
    if (argc != 5) {
      return 2;
    }
    imager::Imager library{config::loadConfig(argv[1])};
    bool paused = false;
    auto result = library.addFile(argv[2], "", [&](imager::ProcessingStage stage) {
      if (stage != imager::ProcessingStage::WritingStorage || paused) {
        return;
      }
      paused = true;
      {
        std::ofstream event(argv[3]);
        event << "hash and validation completed\n";
        event.close();
        if (!event) {
          throw std::runtime_error("cannot publish stage barrier");
        }
      }
      auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(15);
      while (!std::filesystem::exists(argv[4])) {
        if (std::chrono::steady_clock::now() >= deadline) {
          throw std::runtime_error("stage barrier timeout");
        }
        std::this_thread::sleep_for(std::chrono::milliseconds(10));
      }
    });
    std::cout << static_cast<int>(result.code) << " " << result.id << "\n";
    return result.code == imager::ErrorCode::Ok ? 0 : 1;
  } catch (const std::exception& error) {
    std::cerr << error.what() << "\n";
    return 2;
  }
}
