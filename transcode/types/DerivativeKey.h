#pragma once

#include <cstddef>
#include <functional>
#include <string>

#include "OutputFormat.h"
#include "Preset.h"

namespace transcode {

/// Identity of one derivative (plan 0023 §7.2): at most 6 per item.
struct DerivativeKey {
  std::string id; ///< 64 lowercase hex characters (validated by DerivativeCache::validId)
  Preset preset{Preset::Thumb};
  OutputFormat format{OutputFormat::Jpeg};

  bool operator==(const DerivativeKey&) const noexcept = default;
};

struct DerivativeKeyHash {
  size_t operator()(const DerivativeKey& k) const noexcept {
    return std::hash<std::string>{}(k.id) * 31 + static_cast<size_t>(k.preset) * 3 + static_cast<size_t>(k.format);
  }
};

} // namespace transcode
