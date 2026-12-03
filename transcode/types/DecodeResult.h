#pragma once

#include <cstdint>
#include <vector>

#include "Extent.h"
#include "Orientation.h"
#include "ResampleStatus.h"

namespace transcode {

/// Outcome of a streaming decode. Everything but `status` is meaningful even when status != Ok.
struct DecodeResult {
  ResampleStatus status{ResampleStatus::Ok};    ///< last status of Resampler::pushRow; Ok means every row was pushed
  Extent size;                                  ///< size of the rows pushed (the Resampler's source size)
  uint8_t scaleNum{8};                          ///< JPEG DCT scale numerator over 8 (always 8 for PNG, HEIC, ...)
  Orientation orientation{Orientation::Normal}; ///< as stored; never applied by the decoder
  std::vector<uint8_t> icc;                     ///< raw ICC profile of the source; empty when none
  bool wideGamutUntagged{false};                ///< wide-gamut source without a profile (HEIC nclx); false for JPEG/PNG
};

} // namespace transcode
