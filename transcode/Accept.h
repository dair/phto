#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <string_view>

#include "types/OutputFormat.h"
#include "types/SourceFormat.h"

namespace transcode {

/// Parsed HTTP `Accept` header (RFC 9110 §12.5.1), treated as untrusted input.
///
/// - Never throws, never allocates; all storage is fixed. Only the first MAX_HEADER_BYTES bytes are read and
///   only the first MAX_RANGES valid ranges are kept; malformed ranges are skipped; tokens longer than
///   MAX_TOKEN are skipped (no served type is that long).
/// - Case-insensitive; media-type parameters other than `q` and accept-ext are ignored; a range with an invalid
///   `q` value is malformed. q is kept in thousandths; q=0 excludes.
/// - A header with no valid range (empty, whitespace, all garbage) is treated as absent, i.e. `*/*`.
/// - Matching follows RFC specificity: the first range with the most specific match (exact > `type/*` > `*/*`)
///   decides, so `image/*;q=0, image/jpeg` accepts JPEG and `image/jpeg;q=0, */*` refuses it.
/// - Among equally specific duplicates the first wins. Wildcards only ever make JPEG and PNG acceptable (plan 0023
///   §5.2); HEIC/HEIF/NEF need an explicit entry (`image/heic` or `image/heif` accepts the HEIC family).
class Accept {
public:
  static constexpr size_t MAX_HEADER_BYTES = 8192;
  static constexpr size_t MAX_RANGES = 32;
  static constexpr size_t MAX_TOKEN = 32;

  /// Absent header: accepts everything a wildcard can (`*/*`).
  Accept() noexcept;

  /// Parses a header value. Never fails; see the class comment for leniency rules.
  static Accept parse(std::string_view header) noexcept;

  /// Is a derivative of this output format acceptable? (wildcards count)
  bool acceptsOutput(OutputFormat f) const noexcept;

  /// Is the stored original acceptable as-is? Wildcards count for JPEG/PNG only; HEIC, NEF, video, etc. need an
  /// explicit entry for their exact media type with q > 0.
  bool acceptsOriginal(SourceFormat f) const noexcept;

  /// Number of retained ranges (>= 1 always).
  size_t size() const noexcept {
    return m_count;
  }

private:
  struct Range {
    std::array<char, MAX_TOKEN> type{};
    std::array<char, MAX_TOKEN> subtype{};
    uint8_t typeLen{0};
    uint8_t subtypeLen{0};
    uint16_t qMilli{1000};
  };

  bool accepts(std::string_view mime, bool wildcards) const noexcept;
  void add(const Range& r) noexcept;

  std::array<Range, MAX_RANGES> m_ranges{};
  size_t m_count{0};
};

} // namespace transcode
