#pragma once

#include <chrono>
#include <cstddef>
#include <list>
#include <mutex>
#include <optional>
#include <string>
#include <string_view>
#include <unordered_map>

#include "types/DerivativeKey.h"
#include "types/NowFn.h"
#include "types/TranscodeStatus.h"

namespace transcode {

/// Remembers Failed / TooLarge outcomes per derivative key for a fixed time (plan 0023 §7.5): a bounded LRU
/// (recency = last insert or lookup) with expiry measured from the insert. Thread-safe.
class NegativeCache {
public:
  struct Entry {
    TranscodeStatus status{TranscodeStatus::Failed}; ///< Failed or TooLarge
    std::string message;
  };

  NegativeCache(size_t capacity, std::chrono::milliseconds ttl, NowFn now);
  NegativeCache(const NegativeCache&) = delete;
  NegativeCache& operator=(const NegativeCache&) = delete;

  /// Inserts or replaces (renews the expiry); evicts the least recently used entry beyond `capacity`.
  void put(const DerivativeKey& key, TranscodeStatus status, std::string message);

  /// The live entry, or nullopt (an expired entry is dropped).
  std::optional<Entry> get(const DerivativeKey& key);

  /// Drops every entry of `id` (all presets and formats). Idempotent.
  void eraseId(std::string_view id);

  size_t size() const;

private:
  struct Node {
    DerivativeKey key;
    Entry entry;
    std::chrono::system_clock::time_point expires;
  };

  using List = std::list<Node>;

  std::chrono::system_clock::time_point now() const;

  size_t m_capacity;
  std::chrono::milliseconds m_ttl;
  NowFn m_now;
  mutable std::mutex m_mutex;
  List m_lru; ///< front = most recently used
  std::unordered_map<DerivativeKey, List::iterator, DerivativeKeyHash> m_index;
};

} // namespace transcode
