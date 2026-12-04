#pragma once

#include <config/Config.h>

namespace transcode {

class TranscodeService;

} // namespace transcode

namespace server {

class ServerMetrics;

/// What the item routes need for renditions (plan 0023): the service (null when [transcode] is disabled), its
/// config for the deadline and the eager flag, and the metrics sink of the generation durations.
struct RenditionContext {
  transcode::TranscodeService* service{nullptr};
  const config::TranscodeConfig* config{nullptr};
  ServerMetrics* metrics{nullptr};
};

} // namespace server
