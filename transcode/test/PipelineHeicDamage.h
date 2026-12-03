#pragma once

// Test-only HEIC surgery for the fallback tests (plan 0023 §4.1 "For the step 5 pipeline"): the extents of an item are
// read from the `iloc` box with a small independent parser, the item ids from libheif, and the first bytes of an item's
// coded data are overwritten so that a strict decode of that item fails while the other items stay intact.

#include <cstdint>
#include <vector>

#include "PipelineFixtures.h"

namespace pipe_test {

struct ItemExtent {
  std::uint64_t offset = 0; ///< absolute file offset
  std::uint64_t length = 0;
};

struct HeicItems {
  std::uint32_t primary = 0;
  std::vector<std::uint32_t> thumbnails;
};

/// File extents of item `id`, from meta/iloc (construction method 0). Throws std::runtime_error when not found.
std::vector<ItemExtent> locateItem(const Bytes& file, std::uint32_t id);

/// Item ids as libheif reports them. Throws std::runtime_error when libheif cannot read the file.
HeicItems heicItems(const Bytes& file);

/// Copy of `file` with the first 16 bytes of the item's coded data set to 0xFF (an impossible NAL length: strict decode
/// of that item fails with "Unexpected end of file"). Throws when the item has no extent of at least 16 bytes.
Bytes damageItem(Bytes file, std::uint32_t id);

/// libheif's strict decode (strict_decoding = 1) of the primary (thumbIndex < 0) or a thumbnail; true when it succeeds.
bool strictDecodeSucceeds(const Bytes& file, int thumbIndex);

} // namespace pipe_test
