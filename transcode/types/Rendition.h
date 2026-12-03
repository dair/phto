#pragma once

#include "ErrorKind.h"
#include "OutputFormat.h"
#include "Preset.h"

namespace transcode {

/// Outcome of negotiation: serve the original, serve a derivative, or fail.
/// Fields not meaningful for `kind` are normalised (Full / Jpeg / BadRequest) so `==` is exact.
struct Rendition {
  enum class Kind {
    Original,
    Derivative,
    Error,
  };

  Kind kind{Kind::Original};
  Preset preset{Preset::Full};             ///< Derivative only
  OutputFormat format{OutputFormat::Jpeg}; ///< Derivative only
  ErrorKind error{ErrorKind::BadRequest};  ///< Error only

  static Rendition original() noexcept {
    return {};
  }

  static Rendition derivative(Preset p, OutputFormat f) noexcept {
    return {Kind::Derivative, p, f, ErrorKind::BadRequest};
  }

  static Rendition failure(ErrorKind e) noexcept {
    return {Kind::Error, Preset::Full, OutputFormat::Jpeg, e};
  }

  bool isOriginal() const noexcept {
    return kind == Kind::Original;
  }

  bool isDerivative() const noexcept {
    return kind == Kind::Derivative;
  }

  bool isError() const noexcept {
    return kind == Kind::Error;
  }

  /// HTTP status of an Error rendition (400/406/415); 0 otherwise.
  int httpStatus() const noexcept {
    return isError() ? static_cast<int>(error) : 0;
  }

  bool operator==(const Rendition&) const noexcept = default;
};

} // namespace transcode
