#pragma once

// Test-side adapter between the plan 0023 negotiation spec and the transcode library API.
// All test files talk to this header only; Support.cpp is the single place that includes
// <transcode/...> headers.

#include <optional>
#include <string>
#include <string_view>

namespace transcode_test {

/// Source kinds named in plan 0023 §5.2 (stored extension -> format).
enum class Src {
  Jpeg,
  Png,
  Heic,
  Heif,
  Nef,
  Mov,
  Mp4,
  Aae,
  Unknown,
};

/// `?size=` presets (§3).
enum class Size {
  Thumb,
  Preview,
  Full,
};

/// `?format=` values (§5.1).
enum class Fmt {
  Auto,
  Jpeg,
  Png,
  Original,
};

/// Result category of negotiate() (§5.2, §9).
enum class Kind {
  Original,
  Derivative,
  Error,
};

/// Flattened negotiation result.
struct Outcome {
  Kind kind = Kind::Error;
  int status = 0;         ///< HTTP status for Kind::Error (400/406/415); 0 otherwise.
  Size size = Size::Full; ///< Derivative only.
  Fmt fmt = Fmt::Jpeg;    ///< Derivative only: Fmt::Jpeg or Fmt::Png.
  bool vary = false;      ///< true when `Vary: Accept` must be sent.
};

/// Optional Accept header: std::nullopt means the header is absent.
using Accept = std::optional<std::string>;

/// Run the negotiation for (source, ?size, ?format, Accept).
Outcome run(Src src, Size size, Fmt fmt, const Accept& accept = std::nullopt);

/// Same, from raw request strings (exercises the parameter parser too). std::nullopt = parameter/header absent.
Outcome runRaw(
  Src src,
  const std::optional<std::string>& size,
  const std::optional<std::string>& format,
  const std::optional<std::string>& accept = std::nullopt
);

/// Expected-result builders.
Outcome expectOriginal();
Outcome expectDerivative(Size size, Fmt fmt);
Outcome expectError(int status);

/// Compares kind, and status / size / format where they are meaningful. Ignores `vary`.
bool sameResult(const Outcome& a, const Outcome& b);

/// Human-readable description for assertion messages.
std::string describe(const Outcome& o);

/// True when the outcome is one of the legal results for an image source with format=auto:
/// Original, Derivative{jpeg|png}, or Error 406.
bool isSaneImageAutoOutcome(const Outcome& o);

/// Parameter parsing (`?size=`, `?format=`): std::nullopt means invalid (-> 400).
std::optional<Size> parseSize(std::string_view value);
std::optional<Fmt> parseFormat(std::string_view value);

/// Stored extension -> source format (HEIF maps to Src::Heic: one HEIC family, mime image/heic). The leading dot
/// is optional (`"jpg"` and `".jpg"`); std::nullopt means unknown/unsupported.
std::optional<Src> sourceFromExtension(std::string_view ext);

const char* name(Src s);
const char* name(Size s);
const char* name(Fmt f);

} // namespace transcode_test
