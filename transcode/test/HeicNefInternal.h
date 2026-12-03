#pragma once

// Internal pieces shared by HeicNefSupport.cpp and HeicNefDecode.cpp (conversions between the test structs and the
// transcode library types). Not for test files: they use HeicNefSupport.h only.

#include <transcode/CodecException.h>
#include <transcode/HeicDecoder.h>
#include <transcode/NefDecoder.h>

#include <filesystem>
#include <functional>

#include "HeicNefSupport.h"

namespace hn_test::detail {

/// Writes `bytes` to a unique temp file for the lifetime of the object (the decoders take paths).
class TempFile {
public:
  explicit TempFile(const Bytes& bytes);
  ~TempFile();
  TempFile(const TempFile&) = delete;
  TempFile& operator=(const TempFile&) = delete;
  const std::filesystem::path& path() const;

private:
  std::filesystem::path m_path;
};

/// Runs `fn`, converting any exception into a Failure (typed when it is a transcode::CodecException).
Failure guarded(const std::function<void()>& fn);

transcode::Extent ext(Dim d);
Dim dim(transcode::Extent e);
transcode::HeicSelection toLib(HeicSel s);
transcode::NefSelection toLib(NefSel s);
Path toPath(transcode::DecodePath p);

} // namespace hn_test::detail
