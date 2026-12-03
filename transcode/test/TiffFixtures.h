#pragma once

// Builders for small hand-made TIFF/EXIF byte streams used by the Exif tests (plan 0023 §4.4).

#include <array>
#include <cstddef>
#include <cstdint>
#include <vector>

namespace pixel_test {

using Bytes = std::vector<std::uint8_t>;

/// One 12-byte IFD entry; `raw` is the 4-byte value/offset field exactly as stored in the file.
struct IfdEntry {
  std::uint16_t tag = 0;
  std::uint16_t type = 3; ///< 1 BYTE, 2 ASCII, 3 SHORT, 4 LONG.
  std::uint32_t count = 1;
  std::array<std::uint8_t, 4> raw{};
};

/// SHORT value stored in-line (left-justified in the value field) in the given byte order.
std::array<std::uint8_t, 4> inlineShort(bool bigEndian, std::uint16_t v);
/// LONG value / offset in the given byte order.
std::array<std::uint8_t, 4> inlineLong(bool bigEndian, std::uint32_t v);

/// Orientation entry (tag 0x0112, SHORT, count 1, in-line).
IfdEntry orientationEntry(bool bigEndian, std::uint16_t value);
/// Some other entry, e.g. ASCII Make (tag 0x010F) with an out-of-line offset.
IfdEntry otherEntry(bool bigEndian, std::uint16_t tag, std::uint16_t type, std::uint32_t count, std::uint32_t value);

struct TiffSpec {
  bool bigEndian = false;
  std::uint32_t ifdOffset = 8;
  std::vector<IfdEntry> entries;
  /// When set, the entry-count field says this instead of entries.size().
  std::int32_t declaredCount = -1;
  std::uint32_t nextIfd = 0;
  bool writeNextIfd = true;
  std::size_t padTo = 0; ///< Pad with zero bytes up to this total size.
};

/// Header (`II*\0` + offset or `MM\0*` + offset) + padding up to ifdOffset + IFD + padding.
Bytes buildTiff(const TiffSpec& spec);

/// Appends a second IFD (spec.ifdOffset must be >= first.size(); the gap is zero-filled) to an existing stream.
Bytes appendIfd(Bytes first, const TiffSpec& second);

/// Valid stream with only the orientation entry.
Bytes simpleTiff(bool bigEndian, std::uint16_t orientation);

/// `Exif\0\0` followed by `tiff`.
Bytes withExifPrefix(const Bytes& tiff);

} // namespace pixel_test
