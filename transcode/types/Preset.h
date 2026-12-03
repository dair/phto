#pragma once

namespace transcode {

/// Fixed rendition sizes (plan 0023 §3): thumb 512 px, preview 2048 px, full = source size.
enum class Preset {
  Thumb,
  Preview,
  Full,
};

} // namespace transcode
