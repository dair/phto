#pragma once

#include <functional>

#include "Resampler.h"
#include "types/Extent.h"
#include "types/PixelFormat.h"

namespace transcode {

/// Called by the HEIC/NEF decoders once the real decoded size and pixel layout are known, before the first row is
/// pushed. Returns the Resampler to push into (built for exactly that source size and layout); the decoder holds
/// the reference only for the duration of the decode call. May throw; the decoder then frees everything and
/// propagates.
using SinkFactory = std::function<Resampler&(Extent size, PixelFormat format)>;

} // namespace transcode
