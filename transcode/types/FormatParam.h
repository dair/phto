#pragma once

namespace transcode {

/// Value of the `format` request parameter.
enum class FormatParam {
  Auto,     ///< Resolve from the Accept header
  Jpeg,     ///< Force JPEG
  Png,      ///< Force PNG
  Original, ///< Serve the stored bytes (requires size=full)
};

} // namespace transcode
