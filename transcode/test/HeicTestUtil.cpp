#include "HeicTestUtil.h"

#include <fstream>
#include <iterator>
#include <stdexcept>

#include "NefFixtures.h"

namespace hn_test {

namespace {

Bytes readAll(const std::string& path) {
  std::ifstream f(path, std::ios::binary);
  if (!f) {
    throw std::runtime_error("cannot open fixture " + path);
  }
  return Bytes{std::istreambuf_iterator<char>(f), std::istreambuf_iterator<char>()};
}

} // namespace

Bytes committedHeic() {
  static const Bytes bytes = readAll(nef_test::committedHeicPath());
  return bytes;
}

Bytes committedNef() {
  static const Bytes bytes = readAll(nef_test::committedNefPath());
  return bytes;
}

} // namespace hn_test
