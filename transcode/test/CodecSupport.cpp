#include "CodecSupport.h"

#include <transcode/CodecException.h>
#include <transcode/Image.h>
#include <transcode/JpegCodec.h>
#include <transcode/PngCodec.h>
#include <transcode/Resampler.h>
#include <unistd.h>

#include <atomic>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <functional>

namespace codec_test {

namespace {

// Writes `bytes` to a unique temp file for the duration of one call (the codecs take paths).
class TempFile {
public:
  explicit TempFile(const Bytes& bytes) {
    static std::atomic<unsigned> counter{0};
    m_path = std::filesystem::temp_directory_path() /
             ("codec_test_" + std::to_string(::getpid()) + "_" + std::to_string(counter++) + ".bin");
    std::ofstream out(m_path, std::ios::binary);
    out.write(reinterpret_cast<const char*>(bytes.data()), static_cast<std::streamsize>(bytes.size()));
  }

  ~TempFile() {
    std::error_code ec;
    std::filesystem::remove(m_path, ec);
  }

  TempFile(const TempFile&) = delete;
  TempFile& operator=(const TempFile&) = delete;

  const std::filesystem::path& path() const {
    return m_path;
  }

private:
  std::filesystem::path m_path;
};

const char* codeName(transcode::CodecErrorCode c) {
  switch (c) {
    case transcode::CodecErrorCode::OpenFailed:
      return "OpenFailed";
    case transcode::CodecErrorCode::Corrupt:
      return "Corrupt";
    case transcode::CodecErrorCode::Unsupported:
      return "Unsupported";
    case transcode::CodecErrorCode::InvalidArgument:
      return "InvalidArgument";
    case transcode::CodecErrorCode::EncodeFailed:
      return "EncodeFailed";
    case transcode::CodecErrorCode::OutOfMemory:
      return "OutOfMemory";
    case transcode::CodecErrorCode::TooLarge:
      return "TooLarge";
  }
  return "?";
}

// Runs `fn`, converting any exception into a Failure.
Failure guarded(const std::function<void()>& fn) {
  Failure f;
  try {
    fn();
  } catch (const transcode::CodecException& e) {
    f.failed = true;
    f.typed = true;
    f.code = codeName(e.code());
    f.what = e.what();
  } catch (const std::exception& e) {
    f.failed = true;
    f.what = std::string("untyped: ") + e.what();
  } catch (...) {
    f.failed = true;
    f.what = "untyped non-std exception";
  }
  return f;
}

transcode::PixelFormat formatOf(int channels) {
  return static_cast<transcode::PixelFormat>(static_cast<std::uint8_t>(channels));
}

ProbeInfo toInfo(const transcode::ProbeResult& p) {
  ProbeInfo i;
  i.w = p.width;
  i.h = p.height;
  i.channels = static_cast<int>(transcode::channelCount(p.format));
  i.progressive = p.progressive;
  i.orientation = static_cast<int>(p.orientation);
  i.icc = p.icc;
  return i;
}

Img toImg(const transcode::Image& image) {
  Img out;
  out.w = static_cast<int>(image.width());
  out.h = static_cast<int>(image.height());
  out.ch = static_cast<int>(image.channels());
  out.px.assign(image.data(), image.data() + image.sizeBytes());
  return out;
}

transcode::Image fromImg(const Img& img) {
  transcode::Image out(static_cast<std::uint32_t>(img.w), static_cast<std::uint32_t>(img.h), formatOf(img.ch));
  if (!img.px.empty()) {
    std::memcpy(out.data(), img.px.data(), img.px.size());
  }
  return out;
}

transcode::ProbeResult makeProbe(long w, long h, int channels, bool progressive) {
  transcode::ProbeResult p;
  p.width = static_cast<std::uint32_t>(w);
  p.height = static_cast<std::uint32_t>(h);
  p.format = formatOf(channels);
  p.progressive = progressive;
  return p;
}

void fillResult(DecodeOut& out, const transcode::DecodeResult& r) {
  out.scaleNum = r.scaleNum;
  out.scaledW = r.size.width;
  out.scaledH = r.size.height;
  out.orientation = static_cast<int>(r.orientation);
  out.icc = r.icc;
}

// Finishes the sink after a decode and moves the pixels out.
void finishSink(DecodeOut& out, transcode::Resampler& rs, transcode::ResampleStatus status) {
  if (status == transcode::ResampleStatus::Cancelled) {
    out.cancelled = true;
    return;
  }
  const transcode::ResampleStatus fin = rs.finish();
  if (fin == transcode::ResampleStatus::Cancelled) {
    out.cancelled = true;
  } else if (fin == transcode::ResampleStatus::Ok) {
    out.image = toImg(rs.release());
  } else {
    out.failure.failed = true;
    out.failure.what = "resampler finish status " + std::to_string(static_cast<int>(fin));
  }
}

transcode::Resampler::CancelCheck counter(long& polls, long cancelAtPoll) {
  return [&polls, cancelAtPoll] {
    ++polls;
    return cancelAtPoll > 0 && polls >= cancelAtPoll;
  };
}

} // namespace

ProbeInfo probeJpeg(const Bytes& file) {
  ProbeInfo info;
  const TempFile f(file);
  info.failure = guarded([&] { info = toInfo(transcode::probeJpeg(f.path())); });
  return info;
}

ProbeInfo probePng(const Bytes& file) {
  ProbeInfo info;
  const TempFile f(file);
  info.failure = guarded([&] { info = toInfo(transcode::probePng(f.path())); });
  return info;
}

std::size_t estimateJpeg(long w, long h, int channels, bool progressive, long dstW, long dstH) {
  return transcode::estimateJpegMemory(
    makeProbe(w, h, channels, progressive), {static_cast<std::uint32_t>(dstW), static_cast<std::uint32_t>(dstH)}
  );
}

std::size_t estimatePng(long w, long h, int channels, bool interlaced, long dstW, long dstH) {
  return transcode::estimatePngMemory(
    makeProbe(w, h, channels, interlaced), {static_cast<std::uint32_t>(dstW), static_cast<std::uint32_t>(dstH)}
  );
}

ScaleChoice chooseScale(long srcW, long srcH, long dstW, long dstH) {
  const transcode::JpegScale s = transcode::chooseJpegScale(
    {static_cast<std::uint32_t>(srcW), static_cast<std::uint32_t>(srcH)},
    {static_cast<std::uint32_t>(dstW), static_cast<std::uint32_t>(dstH)}
  );
  return {s.num, s.size.width, s.size.height};
}

DecodeOut decodeJpeg(const Bytes& file, long dstW, long dstH, long cancelAtPoll) {
  DecodeOut out;
  const TempFile f(file);
  out.failure = guarded([&] {
    const transcode::ProbeResult p = transcode::probeJpeg(f.path());
    const transcode::Extent dst{static_cast<std::uint32_t>(dstW), static_cast<std::uint32_t>(dstH)};
    const transcode::JpegScale sc = transcode::chooseJpegScale(p.size(), dst);
    out.chosenNum = sc.num;
    out.chosenW = sc.size.width;
    out.chosenH = sc.size.height;
    transcode::Resampler rs(
      sc.size.width, sc.size.height, dst.width, dst.height, p.format, counter(out.polls, cancelAtPoll)
    );
    const transcode::DecodeResult r = transcode::decodeJpeg(f.path(), sc.num, rs);
    fillResult(out, r);
    finishSink(out, rs, r.status);
  });
  return out;
}

DecodeOut decodePng(const Bytes& file, long dstW, long dstH, long cancelAtPoll) {
  DecodeOut out;
  const TempFile f(file);
  out.failure = guarded([&] {
    const transcode::ProbeResult p = transcode::probePng(f.path());
    transcode::Resampler rs(
      p.width,
      p.height,
      static_cast<std::uint32_t>(dstW),
      static_cast<std::uint32_t>(dstH),
      p.format,
      counter(out.polls, cancelAtPoll)
    );
    const transcode::DecodeResult r = transcode::decodePng(f.path(), rs);
    fillResult(out, r);
    finishSink(out, rs, r.status);
  });
  return out;
}

Failure decodeJpegWrongSink(const Bytes& file) {
  const TempFile f(file);
  return guarded([&] {
    const transcode::ProbeResult p = transcode::probeJpeg(f.path());
    const transcode::JpegScale sc = transcode::chooseJpegScale(p.size(), p.size());
    transcode::Resampler rs(sc.size.width + 1, sc.size.height, 4, 4, p.format);
    (void)transcode::decodeJpeg(f.path(), sc.num, rs);
  });
}

Failure decodePngWrongSink(const Bytes& file) {
  const TempFile f(file);
  return guarded([&] {
    const transcode::ProbeResult p = transcode::probePng(f.path());
    transcode::Resampler rs(p.width, p.height + 1, 4, 4, p.format);
    (void)transcode::decodePng(f.path(), rs);
  });
}

Failure probeMissingFile() {
  return guarded([] { (void)transcode::probeJpeg("/nonexistent/dir/missing.jpg"); });
}

Failure decodeMissingFile() {
  return guarded([] {
    transcode::Resampler rs(4, 4, 4, 4, transcode::PixelFormat::Rgb);
    (void)transcode::decodeJpeg("/nonexistent/dir/missing.jpg", 8, rs);
  });
}

EncodeOut encodeJpeg(const Img& img, Preset preset, const Bytes& icc) {
  EncodeOut out;
  out.failure = guarded([&] {
    const transcode::Preset p = preset == Preset::Thumb     ? transcode::Preset::Thumb
                                : preset == Preset::Preview ? transcode::Preset::Preview
                                                            : transcode::Preset::Full;
    transcode::EncodeResult r = transcode::encodeJpeg(fromImg(img), p, icc);
    out.bytes = std::move(r.bytes);
    out.iccDropped = r.iccDropped;
  });
  return out;
}

EncodeOut encodePng(const Img& img, const Bytes& icc) {
  EncodeOut out;
  out.failure = guarded([&] {
    transcode::EncodeResult r = transcode::encodePng(fromImg(img), icc);
    out.bytes = std::move(r.bytes);
    out.iccDropped = r.iccDropped;
  });
  return out;
}

} // namespace codec_test
