#pragma once

#include <chrono>
#include <functional>

namespace transcode {

/// Wall clock seam of the cache and the negative cache (file mtimes are wall-clock times). Empty = system_clock::now.
using NowFn = std::function<std::chrono::system_clock::time_point()>;

} // namespace transcode
