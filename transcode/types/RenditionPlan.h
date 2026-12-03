#pragma once

#include <cstddef>
#include <cstdint>
#include <filesystem>

#include "DecodePath.h"
#include "Extent.h"
#include "HeicProbe.h"
#include "HeicSelection.h"
#include "JpegScale.h"
#include "NefProbe.h"
#include "NefSelection.h"
#include "OutputFormat.h"
#include "PipelineLimits.h"
#include "Preset.h"
#include "ProbeResult.h"
#include "SourceFormat.h"

namespace transcode {

/// Result of planRendition: everything decided from the headers alone, before any pixel buffer exists. Step 6's
/// admission reserves `estimateBytes` and then calls runRendition(plan). Only the probe of the plan's own source
/// format is filled in.
struct RenditionPlan {
  std::filesystem::path path;
  SourceFormat source{SourceFormat::Unknown};
  Preset preset{Preset::Full};
  OutputFormat output{OutputFormat::Jpeg};
  PipelineLimits limits;

  DecodePath decodePath{DecodePath::JpegScaled}; ///< the path the selection leads to
  Extent sourceSize; ///< header size of the whole source (JPEG/PNG image, HEIC primary after transforms, NEF raw)
  uint64_t sourcePixels{0}; ///< sourceSize.width x sourceSize.height in 64 bits
  Extent target;           ///< predicted size of the resized image (before orientation); the run recomputes it from the
                           ///< decoded size
  size_t estimateBytes{0}; ///< peak memory estimate of the selected path (MemoryEstimate)

  ProbeResult probe;   ///< Jpeg / Png
  JpegScale jpegScale; ///< Jpeg: DCT scale of the decode
  HeicProbe heic;      ///< Heic
  HeicSelection heicSelection;
  NefProbe nef; ///< Nef
  NefSelection nefSelection;
};

} // namespace transcode
