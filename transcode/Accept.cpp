#include "Accept.h"

#include <algorithm>

#include "Mime.h"

namespace transcode {

namespace {

constexpr uint16_t Q_ONE = 1000;

bool isOws(char c) noexcept {
  return c == ' ' || c == '\t';
}

std::string_view trim(std::string_view s) noexcept {
  while (!s.empty() && isOws(s.front())) {
    s.remove_prefix(1);
  }
  while (!s.empty() && isOws(s.back())) {
    s.remove_suffix(1);
  }
  return s;
}

char lower(char c) noexcept {
  return (c >= 'A' && c <= 'Z') ? static_cast<char>(c - 'A' + 'a') : c;
}

bool isTokenChar(char c) noexcept {
  if ((c >= '0' && c <= '9') || (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z')) {
    return true;
  }
  return std::string_view{"!#$%&'*+-.^_`|~"}.find(c) != std::string_view::npos;
}

// Returns the text of `rest` up to the next `delim` outside a quoted-string and advances `rest` past it.
// An unterminated quote swallows the remainder (bounded by the caller's input cap).
std::string_view takeUntil(std::string_view& rest, char delim) noexcept {
  bool quoted = false;
  for (size_t i = 0; i < rest.size(); ++i) {
    const char c = rest[i];
    if (quoted) {
      if (c == '\\') {
        ++i;
      } else if (c == '"') {
        quoted = false;
      }
    } else if (c == '"') {
      quoted = true;
    } else if (c == delim) {
      const auto head = rest.substr(0, i);
      rest.remove_prefix(i + 1);
      return head;
    }
  }
  const auto head = rest;
  rest = {};
  return head;
}

// qvalue = ( "0" [ "." 0*3DIGIT ] ) / ( "1" [ "." 0*3("0") ] ), returned in thousandths.
bool parseQ(std::string_view s, uint16_t& out) noexcept {
  s = trim(s);
  if (s.empty() || (s[0] != '0' && s[0] != '1')) {
    return false;
  }
  const bool one = s[0] == '1';
  s.remove_prefix(1);
  unsigned frac = 0;
  if (!s.empty()) {
    if (s[0] != '.' || s.size() > 4) {
      return false;
    }
    s.remove_prefix(1);
    unsigned scale = 100;
    for (const char c : s) {
      if (c < '0' || c > '9' || (one && c != '0')) {
        return false;
      }
      frac += static_cast<unsigned>(c - '0') * scale;
      scale /= 10;
    }
  }
  out = static_cast<uint16_t>((one ? Q_ONE : 0) + frac);
  return true;
}

bool validToken(std::string_view t) noexcept {
  return !t.empty() && std::ranges::all_of(t, isTokenChar);
}

// Fills `out` from one comma-separated element. Returns false for malformed or over-long elements.
template<typename Range>
bool parseElement(std::string_view part, Range& out) noexcept {
  const auto media = trim(takeUntil(part, ';'));
  const auto slash = media.find('/');
  if (slash == std::string_view::npos) {
    return false;
  }
  const auto type = media.substr(0, slash);
  const auto sub = media.substr(slash + 1);
  if (!validToken(type) || !validToken(sub) || type.size() > out.type.size() || sub.size() > out.subtype.size()) {
    return false;
  }
  if (type == "*" && sub != "*") {
    return false;
  }
  for (size_t i = 0; i < type.size(); ++i) {
    out.type[i] = lower(type[i]);
  }
  for (size_t i = 0; i < sub.size(); ++i) {
    out.subtype[i] = lower(sub[i]);
  }
  out.typeLen = static_cast<uint8_t>(type.size());
  out.subtypeLen = static_cast<uint8_t>(sub.size());
  out.qMilli = Q_ONE;
  while (!part.empty()) {
    const auto param = trim(takeUntil(part, ';'));
    const auto eq = param.find('=');
    if (eq == std::string_view::npos) {
      continue; // parameter without a value: ignored
    }
    const auto name = trim(param.substr(0, eq));
    if (name.size() == 1 && lower(name[0]) == 'q') {
      return parseQ(param.substr(eq + 1), out.qMilli); // anything after q is accept-ext
    }
  }
  return true;
}

} // namespace

Accept::Accept() noexcept {
  Range any;
  any.type[0] = '*';
  any.subtype[0] = '*';
  any.typeLen = 1;
  any.subtypeLen = 1;
  add(any);
}

void Accept::add(const Range& r) noexcept {
  if (m_count < MAX_RANGES) {
    m_ranges[m_count++] = r;
  }
}

Accept Accept::parse(std::string_view header) noexcept {
  Accept a;
  a.m_count = 0;
  std::string_view rest = header.substr(0, MAX_HEADER_BYTES);
  while (!rest.empty() && a.m_count < MAX_RANGES) {
    Range r;
    if (parseElement(takeUntil(rest, ','), r)) {
      a.add(r);
    }
  }
  if (a.m_count == 0) {
    return Accept{};
  }
  return a;
}

bool Accept::accepts(std::string_view mime, bool wildcards) const noexcept {
  const auto slash = mime.find('/');
  if (slash == std::string_view::npos) {
    return false;
  }
  const auto type = mime.substr(0, slash);
  const auto sub = mime.substr(slash + 1);
  int bestRank = 0;
  uint16_t bestQ = 0;
  for (size_t i = 0; i < m_count; ++i) {
    const auto& r = m_ranges[i];
    const std::string_view rt{r.type.data(), r.typeLen};
    const std::string_view rs{r.subtype.data(), r.subtypeLen};
    int rank = 0;
    if (rt == type && rs == sub) {
      rank = 3;
    } else if (wildcards && rt == type && rs == "*") {
      rank = 2;
    } else if (wildcards && rt == "*") {
      rank = 1;
    }
    if (rank > bestRank) { // first range of the most specific rank wins
      bestRank = rank;
      bestQ = r.qMilli;
    }
  }
  return bestRank > 0 && bestQ > 0;
}

bool Accept::acceptsOutput(OutputFormat f) const noexcept {
  return accepts(mimeType(f), true);
}

bool Accept::acceptsOriginal(SourceFormat f) const noexcept {
  if (f == SourceFormat::Heic) { // HEIC and HEIF are one family
    return accepts("image/heic", false) || accepts("image/heif", false);
  }
  const bool wildcards = f == SourceFormat::Jpeg || f == SourceFormat::Png;
  return accepts(mimeType(f), wildcards);
}

} // namespace transcode
