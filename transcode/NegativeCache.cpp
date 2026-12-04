#include "NegativeCache.h"

#include <utility>

namespace transcode {

NegativeCache::NegativeCache(size_t capacity, std::chrono::milliseconds ttl, NowFn now)
  : m_capacity(capacity),
    m_ttl(ttl),
    m_now(std::move(now)) {}

std::chrono::system_clock::time_point NegativeCache::now() const {
  return m_now ? m_now() : std::chrono::system_clock::now();
}

void NegativeCache::put(const DerivativeKey& key, TranscodeStatus status, std::string message) {
  std::lock_guard lock{m_mutex};
  const auto expires = now() + m_ttl;
  if (const auto it = m_index.find(key); it != m_index.end()) {
    it->second->entry = {status, std::move(message)};
    it->second->expires = expires;
    m_lru.splice(m_lru.begin(), m_lru, it->second);
    return;
  }
  m_lru.push_front({key, {status, std::move(message)}, expires});
  m_index.emplace(key, m_lru.begin());
  while (m_lru.size() > m_capacity) {
    m_index.erase(m_lru.back().key);
    m_lru.pop_back();
  }
}

std::optional<NegativeCache::Entry> NegativeCache::get(const DerivativeKey& key) {
  std::lock_guard lock{m_mutex};
  const auto it = m_index.find(key);
  if (it == m_index.end()) {
    return std::nullopt;
  }
  if (now() >= it->second->expires) {
    m_lru.erase(it->second);
    m_index.erase(it);
    return std::nullopt;
  }
  m_lru.splice(m_lru.begin(), m_lru, it->second);
  return it->second->entry;
}

void NegativeCache::eraseId(std::string_view id) {
  std::lock_guard lock{m_mutex};
  DerivativeKey key{std::string{id}, Preset::Thumb, OutputFormat::Jpeg};
  for (const Preset p : {Preset::Thumb, Preset::Preview, Preset::Full}) {
    for (const OutputFormat f : {OutputFormat::Jpeg, OutputFormat::Png}) {
      key.preset = p;
      key.format = f;
      if (const auto it = m_index.find(key); it != m_index.end()) {
        m_lru.erase(it->second);
        m_index.erase(it);
      }
    }
  }
}

size_t NegativeCache::size() const {
  std::lock_guard lock{m_mutex};
  return m_lru.size();
}

} // namespace transcode
