#pragma once

namespace transcode {

/// Result of feeding a Resampler. Everything except Ok leaves no usable output.
enum class ResampleStatus {
  Ok,
  Cancelled,   ///< the cancel check fired; sticky, the resampler is finished
  TooManyRows, ///< more rows pushed than declared; the extra row is ignored, state is unchanged
  TooFewRows,  ///< finish() before all declared rows were pushed
  NullRow,     ///< pushRow(nullptr); state is unchanged
};

} // namespace transcode
