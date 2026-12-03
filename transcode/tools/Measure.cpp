// transcode_measure <file> <format> <preset> <jpeg|png> [--force-nef halfsize|full]
// Runs ONE plan + run in-process and prints one line: decode path, source megapixels, estimate, peak RSS growth
// (ru_maxrss after minus before planning), wall time and the maximum thread count seen by a sampler thread.
#include <imager/MallocTuning.h>
#include <sys/resource.h>
#include <transcode/CodecException.h>
#include <transcode/Pipeline.h>
#include <transcode/Source.h>

#include <atomic>
#include <chrono>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <exception>
#include <fstream>
#include <optional>
#include <string>
#include <string_view>
#include <thread>

namespace {

using namespace transcode;

/// Reads the "Threads:" line of /proc/self/status.
int threadCount() {
  std::ifstream in{"/proc/self/status"};
  std::string line;
  while (std::getline(in, line)) {
    if (line.rfind("Threads:", 0) == 0) {
      return std::atoi(line.c_str() + 8);
    }
  }
  return 0;
}

long maxRssBytes() {
  rusage u{};
  getrusage(RUSAGE_SELF, &u);
  return u.ru_maxrss * 1024L; // Linux reports KiB
}

const char* pathName(DecodePath p) {
  switch (p) {
    case DecodePath::JpegScaled:
      return "JpegScaled";
    case DecodePath::Png:
      return "Png";
    case DecodePath::HeicThumbnail:
      return "HeicThumbnail";
    case DecodePath::HeicPrimary:
      return "HeicPrimary";
    case DecodePath::NefPreview:
      return "NefPreview";
    case DecodePath::NefHalfSize:
      return "NefHalfSize";
    case DecodePath::NefFull:
      return "NefFull";
  }
  return "?";
}

/// Polls the thread count every ~2 ms until stopped.
class ThreadSampler {
public:
  ThreadSampler()
    : m_thread([this] { run(); }) {}

  ~ThreadSampler() {
    stop();
  }

  ThreadSampler(const ThreadSampler&) = delete;
  ThreadSampler& operator=(const ThreadSampler&) = delete;

  int stop() {
    m_stop.store(true, std::memory_order_release);
    if (m_thread.joinable()) {
      m_thread.join();
    }
    return m_max.load(std::memory_order_acquire);
  }

private:
  void run() {
    while (!m_stop.load(std::memory_order_acquire)) {
      const int n = threadCount();
      if (n > m_max.load(std::memory_order_relaxed)) {
        m_max.store(n, std::memory_order_release);
      }
      std::this_thread::sleep_for(std::chrono::milliseconds{2});
    }
  }

  std::atomic<bool> m_stop{false};
  std::atomic<int> m_max{0};
  std::thread m_thread;
};

std::optional<Preset> parsePreset(std::string_view s) {
  if (s == "thumb") {
    return Preset::Thumb;
  }
  if (s == "preview") {
    return Preset::Preview;
  }
  if (s == "full") {
    return Preset::Full;
  }
  return std::nullopt;
}

} // namespace

int main(int argc, char** argv) {
  imager::capMallocArenas(); // as imagerd does, so HEIC numbers match production
  if (argc != 5 && argc != 7) {
    std::fprintf(stderr, "usage: transcode_measure <file> <format> <preset> <jpeg|png> [--force-nef halfsize|full]\n");
    return 2;
  }
  const std::string file = argv[1];
  const SourceFormat source = sourceFormatFromExtension(argv[2]);
  const std::optional<Preset> preset = parsePreset(argv[3]);
  const std::string_view outName = argv[4];
  if (source == SourceFormat::Unknown || !preset || (outName != "jpeg" && outName != "png")) {
    std::fprintf(stderr, "transcode_measure: bad format, preset or output\n");
    return 2;
  }
  std::optional<NefSourceKind> force;
  if (argc == 7) {
    const std::string_view kind = argv[6];
    if (std::string_view{argv[5]} != "--force-nef" || (kind != "halfsize" && kind != "full")) {
      std::fprintf(stderr, "transcode_measure: bad --force-nef\n");
      return 2;
    }
    force = kind == "halfsize" ? NefSourceKind::HalfSize : NefSourceKind::Full;
  }
  const OutputFormat output = outName == "jpeg" ? OutputFormat::Jpeg : OutputFormat::Png;
  try {
    ThreadSampler sampler;
    const long before = maxRssBytes();
    const auto t0 = std::chrono::steady_clock::now();
    const RenditionPlan plan = planRendition(file, source, *preset, output, {}, force);
    const RenditionResult r = runRendition(plan);
    const auto t1 = std::chrono::steady_clock::now();
    const long after = maxRssBytes();
    const int threads = sampler.stop();
    const double ms = std::chrono::duration<double, std::milli>(t1 - t0).count();
    std::printf(
      "file=%s preset=%s path=%s srcMP=%.1f estimateBytes=%zu rssGrowthBytes=%ld ms=%.0f threads=%d out=%ux%u "
      "outBytes=%zu "
      "fellBack=%d\n",
      file.c_str(),
      argv[3],
      pathName(r.decodePath),
      static_cast<double>(plan.sourcePixels) / 1e6,
      plan.estimateBytes,
      after - before,
      ms,
      threads,
      r.width,
      r.height,
      r.bytes.size(),
      r.fellBack ? 1 : 0
    );
  } catch (const CodecException& e) {
    std::fprintf(stderr, "transcode_measure: CodecException(%d): %s\n", static_cast<int>(e.code()), e.what());
    return 1;
  }
  return 0;
}
