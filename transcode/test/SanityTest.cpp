#include <cppunit/TestFixture.h>
#include <cppunit/extensions/HelperMacros.h>
#include <transcode/Accept.h>
#include <transcode/Mime.h>
#include <transcode/Negotiation.h>
#include <transcode/Parse.h>
#include <transcode/Source.h>

#include <string>

using namespace transcode;

class NegotiationSanityTest: public CppUnit::TestFixture {
  CPPUNIT_TEST_SUITE(NegotiationSanityTest);
  CPPUNIT_TEST(testParse);
  CPPUNIT_TEST(testExtensions);
  CPPUNIT_TEST(testHeicOriginalOnlyExplicit);
  CPPUNIT_TEST(testHeicDerivative);
  CPPUNIT_TEST(testPngAutoPrefersPng);
  CPPUNIT_TEST(testErrors);
  CPPUNIT_TEST(testAcceptRobustness);
  CPPUNIT_TEST(testRulings);
  CPPUNIT_TEST_SUITE_END();

  static Negotiation neg(SourceFormat s, const char* size, const char* fmt, const char* accept) {
    auto opt = [](const char* p) {
      return p ? std::optional<std::string_view>{p} : std::nullopt;
    };
    return negotiateRequest(s, opt(size), opt(fmt), opt(accept));
  }

public:
  void testParse() {
    CPPUNIT_ASSERT(parsePreset("thumb") == Preset::Thumb);
    CPPUNIT_ASSERT(!parsePreset("THUMB"));
    CPPUNIT_ASSERT(!parsePreset(""));
    CPPUNIT_ASSERT(parseFormatParam("original") == FormatParam::Original);
    CPPUNIT_ASSERT(!parseFormatParam("webp"));
  }

  void testExtensions() {
    CPPUNIT_ASSERT(sourceFormatFromExtension(".jpg") == SourceFormat::Jpeg);
    CPPUNIT_ASSERT(sourceFormatFromExtension("JPEG") == SourceFormat::Jpeg);
    CPPUNIT_ASSERT(sourceFormatFromExtension(".heif") == SourceFormat::Heic);
    CPPUNIT_ASSERT(sourceFormatFromExtension(".xyz") == SourceFormat::Unknown);
    CPPUNIT_ASSERT(mediaKindOf(SourceFormat::Mov) == MediaKind::Video);
    CPPUNIT_ASSERT(mediaKindOf(SourceFormat::Aae) == MediaKind::Sidecar);
    CPPUNIT_ASSERT(mimeType(SourceFormat::Nef) == "image/x-nikon-nef");
  }

  void testHeicOriginalOnlyExplicit() {
    auto n = neg(SourceFormat::Heic, "full", nullptr, "image/heic, image/png, image/jpeg");
    CPPUNIT_ASSERT(n.rendition.isOriginal() && n.varyAccept);
    n = neg(SourceFormat::Heic, "full", nullptr, "image/*, */*;q=0.8");
    CPPUNIT_ASSERT(n.rendition == Rendition::derivative(Preset::Full, OutputFormat::Jpeg));
  }

  void testHeicDerivative() {
    auto n = neg(SourceFormat::Heic, "thumb", "png", nullptr);
    CPPUNIT_ASSERT(n.rendition == Rendition::derivative(Preset::Thumb, OutputFormat::Png));
    CPPUNIT_ASSERT(!n.varyAccept);
  }

  void testPngAutoPrefersPng() {
    auto n = neg(SourceFormat::Png, "preview", "auto", "image/jpeg, image/png");
    CPPUNIT_ASSERT(n.rendition == Rendition::derivative(Preset::Preview, OutputFormat::Png));
    n = neg(SourceFormat::Png, "preview", "auto", "image/png;q=0, */*");
    CPPUNIT_ASSERT(n.rendition == Rendition::derivative(Preset::Preview, OutputFormat::Jpeg));
  }

  void testErrors() {
    CPPUNIT_ASSERT_EQUAL(400, neg(SourceFormat::Jpeg, "huge", nullptr, nullptr).rendition.httpStatus());
    CPPUNIT_ASSERT_EQUAL(400, neg(SourceFormat::Jpeg, "thumb", "original", nullptr).rendition.httpStatus());
    CPPUNIT_ASSERT_EQUAL(406, neg(SourceFormat::Heic, "full", nullptr, "text/html").rendition.httpStatus());
    CPPUNIT_ASSERT_EQUAL(415, neg(SourceFormat::Mov, "thumb", nullptr, nullptr).rendition.httpStatus());
    CPPUNIT_ASSERT(neg(SourceFormat::Mov, nullptr, nullptr, nullptr).rendition.isOriginal());
  }

  void testAcceptRobustness() {
    for (const char* h :
         {"", ",,,;;;", "image/", "/png", "*/png", "image/png;q=abc", "image/png;q=\"", "\"\"\"", ";q=1"}) {
      CPPUNIT_ASSERT(Accept::parse(h).size() >= 1);
    }
    const std::string huge(100000, ',');
    CPPUNIT_ASSERT(Accept::parse(huge).acceptsOutput(OutputFormat::Jpeg));
    std::string many;
    for (int i = 0; i < 5000; ++i) {
      many += "image/x" + std::to_string(i) + ",";
    }
    CPPUNIT_ASSERT(Accept::parse(many).size() <= Accept::MAX_RANGES);
  }

  void testRulings() {
    // params (400) -> kind (415) -> negotiation (406)
    CPPUNIT_ASSERT_EQUAL(400, neg(SourceFormat::Mov, "thumb", "original", nullptr).rendition.httpStatus());
    CPPUNIT_ASSERT_EQUAL(400, neg(SourceFormat::Aae, "preview", "original", nullptr).rendition.httpStatus());
    CPPUNIT_ASSERT_EQUAL(400, neg(SourceFormat::Unknown, "thumb", "original", nullptr).rendition.httpStatus());
    CPPUNIT_ASSERT_EQUAL(400, neg(SourceFormat::Mov, "THUMB", nullptr, nullptr).rendition.httpStatus());
    CPPUNIT_ASSERT_EQUAL(400, neg(SourceFormat::Jpeg, "", nullptr, nullptr).rendition.httpStatus());
    CPPUNIT_ASSERT_EQUAL(400, neg(SourceFormat::Jpeg, nullptr, " jpeg", nullptr).rendition.httpStatus());
    CPPUNIT_ASSERT_EQUAL(400, neg(SourceFormat::Jpeg, nullptr, "jpg", nullptr).rendition.httpStatus());
    CPPUNIT_ASSERT_EQUAL(400, neg(SourceFormat::Jpeg, nullptr, "Auto", nullptr).rendition.httpStatus());
    // unknown extension: 415 once a parameter asks for negotiation; a plain GET (no parameters) serves the original
    CPPUNIT_ASSERT_EQUAL(415, neg(SourceFormat::Unknown, "full", nullptr, nullptr).rendition.httpStatus());
    CPPUNIT_ASSERT(neg(SourceFormat::Unknown, nullptr, nullptr, nullptr).rendition.isOriginal());
    CPPUNIT_ASSERT_EQUAL(415, neg(SourceFormat::Unknown, "full", "original", nullptr).rendition.httpStatus());
    // Vary: only when Accept was consulted (image source + auto), including 406
    CPPUNIT_ASSERT(neg(SourceFormat::Jpeg, "full", nullptr, nullptr).varyAccept);
    CPPUNIT_ASSERT(!neg(SourceFormat::Jpeg, nullptr, nullptr, nullptr).varyAccept);
    CPPUNIT_ASSERT(neg(SourceFormat::Jpeg, "thumb", nullptr, "text/html").varyAccept);
    CPPUNIT_ASSERT(!neg(SourceFormat::Mov, nullptr, nullptr, nullptr).varyAccept);
    CPPUNIT_ASSERT(!neg(SourceFormat::Aae, nullptr, "auto", nullptr).varyAccept);
    CPPUNIT_ASSERT(!neg(SourceFormat::Unknown, nullptr, nullptr, nullptr).varyAccept);
    CPPUNIT_ASSERT(!neg(SourceFormat::Jpeg, nullptr, "jpeg", nullptr).varyAccept);
    CPPUNIT_ASSERT(!neg(SourceFormat::Jpeg, "bogus", nullptr, nullptr).varyAccept);
    // HEIC family: explicit heic or heif admits the original; wildcards never do
    CPPUNIT_ASSERT(Accept::parse("image/heif").acceptsOriginal(SourceFormat::Heic));
    CPPUNIT_ASSERT(Accept::parse("image/heic;q=0, image/heif").acceptsOriginal(SourceFormat::Heic));
    CPPUNIT_ASSERT(!Accept::parse("image/*, */*").acceptsOriginal(SourceFormat::Heic));
    CPPUNIT_ASSERT(!Accept::parse("image/*, */*").acceptsOriginal(SourceFormat::Nef));
    // specificity and first-wins
    CPPUNIT_ASSERT(!Accept::parse("image/jpeg;q=0, image/*").acceptsOutput(OutputFormat::Jpeg));
    CPPUNIT_ASSERT(Accept::parse("image/jpeg;q=0, image/*").acceptsOutput(OutputFormat::Png));
    CPPUNIT_ASSERT(!Accept::parse("image/png;q=0, image/png").acceptsOutput(OutputFormat::Png));
    // malformed q drops only that element
    CPPUNIT_ASSERT(!Accept::parse("image/png;q=1.5, image/jpeg").acceptsOutput(OutputFormat::Png));
    CPPUNIT_ASSERT(Accept::parse("image/png;q=1.5, image/jpeg").acceptsOutput(OutputFormat::Jpeg));
    CPPUNIT_ASSERT(Accept::parse("image/png;q=0.1234, image/jpeg").size() == 1);
  }
};

CPPUNIT_TEST_SUITE_REGISTRATION(NegotiationSanityTest);
