#include "MediaUrlTestSupport.h"

namespace media_url_test {

auth::MediaUrlSigner::Subject subject(std::string_view id, std::string_view login) {
  auth::MediaUrlSigner::Subject s;
  s.id = id.empty() ? std::string_view{ID1} : id;
  s.login = login;
  s.generation = 1700000000;
  s.credentialTag = "0123456789abcdef";
  return s;
}

bool isBase64UrlChar(char c) {
  return (c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '-' || c == '_';
}

char flipMsb(char c) {
  return ALPHABET[ALPHABET.find(c) ^ 0x20];
}

} // namespace media_url_test
