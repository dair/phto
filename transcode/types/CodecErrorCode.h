#pragma once

namespace transcode {

/// Reasons a codec call fails (see CodecException).
enum class CodecErrorCode {
  OpenFailed,      ///< the file cannot be opened
  Corrupt,         ///< the codec library rejected the data (also its integrity warnings)
  Unsupported,     ///< well formed but outside what the codecs handle (e.g. unknown JPEG colour space)
  InvalidArgument, ///< caller error: empty image, bad scale, Resampler size/format differs from the decode size
  EncodeFailed,    ///< the codec library failed while writing
  OutOfMemory,     ///< the codec library could not allocate
  TooLarge,        ///< HEIC/NEF: the library refused the decode because of a DecodeLimits bound (pixels, memory)
};

} // namespace transcode
