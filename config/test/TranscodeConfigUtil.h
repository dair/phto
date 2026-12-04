#pragma once

// Shared helpers of the [transcode] / [auth].media_url_ttl_s config tests (plan 0023 step 6, TC-U09).

#include <config/Config.h>
#include <unistd.h>

#include <filesystem>
#include <fstream>
#include <stdexcept>
#include <string>

namespace tcfg_test {

namespace fs = std::filesystem;

/// A unique temp tree with two target roots, removed (permissions restored first) on destruction.
class Tree {
public:
  Tree() {
    std::string tmpl = (fs::temp_directory_path() / "tcfg_test_XXXXXX").string();
    if (mkdtemp(tmpl.data()) == nullptr) {
      throw std::runtime_error("mkdtemp failed");
    }
    m_base = fs::canonical(tmpl);
    fs::create_directories(m_base / "root1");
    fs::create_directories(m_base / "root2");
    fs::create_directories(m_base / "cache");
  }

  ~Tree() {
    std::error_code ec;
    for (fs::recursive_directory_iterator it(m_base, fs::directory_options::skip_permission_denied, ec), end;
         !ec && it != end;
         it.increment(ec)) {
      std::error_code e2;
      if (it->is_directory(e2) && !it->is_symlink(e2)) {
        fs::permissions(it->path(), fs::perms::owner_all, fs::perm_options::add, e2);
      }
    }
    fs::remove_all(m_base, ec);
  }

  Tree(const Tree&) = delete;
  Tree& operator=(const Tree&) = delete;

  const fs::path& base() const {
    return m_base;
  }

  fs::path root1() const {
    return m_base / "root1";
  }

  fs::path root2() const {
    return m_base / "root2";
  }

  fs::path cache() const {
    return m_base / "cache";
  }

  /// TOML of two targets plus `extra` (sections of the test).
  std::string toml(const std::string& extra = "") const {
    return "[[targets]]\nroot = \"" + root1().string() + "\"\ndatabase = \"" + (m_base / "a.db").string() +
           "\"\n[[targets]]\nroot = \"" + root2().string() + "\"\ndatabase = \"" + (m_base / "b.db").string() + "\"\n" +
           extra;
  }

  config::AppConfig load(const std::string& extra = "") const {
    const fs::path file = m_base / "config.toml";
    std::ofstream(file) << toml(extra);
    return config::loadConfig(file);
  }

  /// A config with [transcode] enabled, cache_dir = `cacheDir` and [server].threads = `threads`.
  config::AppConfig enabled(const fs::path& cacheDir, unsigned threads = 64) const {
    return load(
      "[server]\nthreads = " + std::to_string(threads) + "\n[transcode]\nenabled = true\ncache_dir = \"" +
      cacheDir.string() + "\"\n"
    );
  }

private:
  fs::path m_base;
};

/// "Config error" in the sense of the daemon's startup: loadConfig or validateTranscode throws std::runtime_error.
inline bool startupRejects(const Tree& t, const std::string& extra, unsigned hardwareThreads = 64) {
  try {
    const auto cfg = t.load(extra);
    config::validateTranscode(cfg, hardwareThreads);
  } catch (const std::runtime_error&) {
    return true;
  }
  return false;
}

inline bool loadRejects(const Tree& t, const std::string& extra, std::string* what = nullptr) {
  try {
    t.load(extra);
  } catch (const std::runtime_error& e) {
    if (what != nullptr) {
      *what = e.what();
    }
    return true;
  }
  return false;
}

inline bool validateRejects(const config::AppConfig& cfg, unsigned hardwareThreads = 64, std::string* what = nullptr) {
  try {
    config::validateTranscode(cfg, hardwareThreads);
  } catch (const std::runtime_error& e) {
    if (what != nullptr) {
      *what = e.what();
    }
    return true;
  }
  return false;
}

} // namespace tcfg_test
