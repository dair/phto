#include <transcode/Resampler.h>

#include <memory>

#include "HeicNefInternal.h"

namespace hn_test {

using detail::dim;
using detail::guarded;
using detail::TempFile;
using detail::toLib;
using detail::toPath;

namespace {

Img toImg(const transcode::Image& image) {
  Img out;
  out.w = static_cast<int>(image.width());
  out.h = static_cast<int>(image.height());
  out.ch = static_cast<int>(image.channels());
  out.px.assign(image.data(), image.data() + image.sizeBytes());
  return out;
}

/// Shared by both decoders: an identity Resampler behind the sink factory, and a cancel check that counts.
struct Harness {
  DecodeOut out;
  long cancelAtPoll = 0;
  long decoderPolls = 0;
  long sinkPolls = 0;
  std::unique_ptr<transcode::Resampler> sink;

  bool fired() const {
    return cancelAtPoll > 0 && decoderPolls + sinkPolls >= cancelAtPoll;
  }

  transcode::Resampler::CancelCheck decoderCancel() {
    return [this] {
      ++decoderPolls;
      return fired();
    };
  }

  transcode::SinkFactory factory() {
    return [this](transcode::Extent size, transcode::PixelFormat format) -> transcode::Resampler& {
      ++out.sinkCalls;
      out.sinkSize = dim(size);
      out.sinkChannels = static_cast<int>(transcode::channelCount(format));
      sink = std::make_unique<transcode::Resampler>(size.width, size.height, size.width, size.height, format, [this] {
        ++sinkPolls;
        return fired();
      });
      return *sink;
    };
  }

  void finish(const transcode::DecodeResult& r) {
    out.path = toPath(r.path);
    out.decoded = dim(r.size);
    out.scaleNum = r.scaleNum;
    out.orientation = static_cast<int>(r.orientation);
    out.icc = r.icc;
    out.wideGamutUntagged = r.wideGamutUntagged;
    out.polls = decoderPolls + sinkPolls;
    out.rowsPushed = sinkPolls;
    if (r.status == transcode::ResampleStatus::Cancelled) {
      out.cancelled = true;
      return;
    }
    if (r.status != transcode::ResampleStatus::Ok) {
      out.failure.failed = true;
      out.failure.what = "decode status " + std::to_string(static_cast<int>(r.status));
      return;
    }
    if (!sink || sink->finish() != transcode::ResampleStatus::Ok) {
      out.failure.failed = true;
      out.failure.what = "sink did not finish Ok";
      return;
    }
    out.image = toImg(sink->release());
  }
};

} // namespace

DecodeOut decodeHeicPath(const std::string& path, HeicSel sel, const Limits& limits, long cancelAtPoll) {
  Harness h;
  h.cancelAtPoll = cancelAtPoll;
  const transcode::DecodeLimits lim{limits.maxPixels, limits.maxMemoryBytes};
  const Failure failure =
    guarded([&] { h.finish(transcode::decodeHeic(path, toLib(sel), lim, h.decoderCancel(), h.factory())); });
  if (failure.failed) {
    h.out.failure = failure;
  }
  h.out.polls = h.decoderPolls + h.sinkPolls;
  h.out.rowsPushed = h.sinkPolls;
  return h.out;
}

DecodeOut decodeNefPath(const std::string& path, NefSel sel, const Limits& limits, long cancelAtPoll) {
  Harness h;
  h.cancelAtPoll = cancelAtPoll;
  const transcode::DecodeLimits lim{limits.maxPixels, limits.maxMemoryBytes};
  const Failure failure =
    guarded([&] { h.finish(transcode::decodeNef(path, toLib(sel), lim, h.decoderCancel(), h.factory())); });
  if (failure.failed) {
    h.out.failure = failure;
  }
  h.out.polls = h.decoderPolls + h.sinkPolls;
  h.out.rowsPushed = h.sinkPolls;
  return h.out;
}

DecodeOut decodeHeic(const Bytes& file, HeicSel sel, const Limits& limits, long cancelAtPoll) {
  const TempFile f(file);
  return decodeHeicPath(f.path().string(), sel, limits, cancelAtPoll);
}

DecodeOut decodeNef(const Bytes& file, NefSel sel, const Limits& limits, long cancelAtPoll) {
  const TempFile f(file);
  return decodeNefPath(f.path().string(), sel, limits, cancelAtPoll);
}

} // namespace hn_test
