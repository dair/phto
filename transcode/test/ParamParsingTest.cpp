// Plan 0023 §3, §5.1, §5.2: `?size`, `?format` value parsing and stored-extension -> source format mapping.

#include <cppunit/TestFixture.h>
#include <cppunit/extensions/HelperMacros.h>
#include <cppunit/extensions/TestFactoryRegistry.h>

#include <string>

#include "Support.h"

using namespace transcode_test;

class SizeParamTest: public CppUnit::TestFixture {
  CPPUNIT_TEST_SUITE(SizeParamTest);
  CPPUNIT_TEST(testValidValues);
  CPPUNIT_TEST(testUnknownValuesAreInvalid);
  CPPUNIT_TEST(testEmptyIsInvalid);
  CPPUNIT_TEST(testValuesAreCaseSensitive);
  CPPUNIT_TEST(testSurroundingWhitespaceIsInvalid);
  CPPUNIT_TEST(testOtherParameterVocabularyIsInvalid);
  CPPUNIT_TEST(testHostileValuesAreInvalid);
  CPPUNIT_TEST_SUITE_END();

public:
  void testValidValues() {
    CPPUNIT_ASSERT(parseSize("thumb") == Size::Thumb);
    CPPUNIT_ASSERT(parseSize("preview") == Size::Preview);
    CPPUNIT_ASSERT(parseSize("full") == Size::Full);
  }

  void testUnknownValuesAreInvalid() {
    for (const char* v :
         {"small", "medium", "large", "original", "thumbnail", "thumbs", "thum", "prev", "ful",       "fullsize",
          "512",   "2048",   "0",     "-1",       "1x1",       "auto",   "jpeg", "null", "undefined", "true"}) {
      CPPUNIT_ASSERT_MESSAGE(v, !parseSize(v).has_value());
    }
  }

  void testEmptyIsInvalid() {
    CPPUNIT_ASSERT(!parseSize("").has_value());
  }

  void testValuesAreCaseSensitive() {
    // Decision pending with team-lead (spec says values are exactly thumb|preview|full; unknown -> 400).
    for (const char* v : {"THUMB", "Thumb", "tHumb", "PREVIEW", "Preview", "FULL", "Full"}) {
      CPPUNIT_ASSERT_MESSAGE(v, !parseSize(v).has_value());
    }
  }

  void testSurroundingWhitespaceIsInvalid() {
    for (const char* v : {" thumb", "thumb ", " thumb ", "\tfull", "full\n", "pre view", " "}) {
      CPPUNIT_ASSERT_MESSAGE(v, !parseSize(v).has_value());
    }
  }

  void testOtherParameterVocabularyIsInvalid() {
    // Arbitrary dimensions are out of scope for v1 (§0).
    for (const char* v : {"w=100", "100x100", "max=512", "q=90", "thumb,preview", "thumb;full", "thumb&size=full"}) {
      CPPUNIT_ASSERT_MESSAGE(v, !parseSize(v).has_value());
    }
  }

  void testHostileValuesAreInvalid() {
    CPPUNIT_ASSERT(!parseSize(std::string("thumb\0", 6)).has_value());
    CPPUNIT_ASSERT(!parseSize(std::string("\0thumb", 6)).has_value());
    CPPUNIT_ASSERT(!parseSize(std::string("\0", 1)).has_value());
    CPPUNIT_ASSERT(!parseSize(std::string(100000, 'a')).has_value());
    CPPUNIT_ASSERT(!parseSize(std::string(100000, '\xff')).has_value());
    CPPUNIT_ASSERT(!parseSize("thumb\xc3\xa9").has_value());
    CPPUNIT_ASSERT(!parseSize("%74humb").has_value()); // decoding is the HTTP layer's job
  }
};

class FormatParamTest: public CppUnit::TestFixture {
  CPPUNIT_TEST_SUITE(FormatParamTest);
  CPPUNIT_TEST(testValidValues);
  CPPUNIT_TEST(testUnknownValuesAreInvalid);
  CPPUNIT_TEST(testFutureFormatsAreInvalidInV1);
  CPPUNIT_TEST(testEmptyIsInvalid);
  CPPUNIT_TEST(testValuesAreCaseSensitive);
  CPPUNIT_TEST(testMimeTypesAreNotFormatValues);
  CPPUNIT_TEST(testHostileValuesAreInvalid);
  CPPUNIT_TEST_SUITE_END();

public:
  void testValidValues() {
    CPPUNIT_ASSERT(parseFormat("auto") == Fmt::Auto);
    CPPUNIT_ASSERT(parseFormat("jpeg") == Fmt::Jpeg);
    CPPUNIT_ASSERT(parseFormat("png") == Fmt::Png);
    CPPUNIT_ASSERT(parseFormat("original") == Fmt::Original);
  }

  void testUnknownValuesAreInvalid() {
    for (const char* v :
         {"jpg", "gif", "bmp", "tiff", "heic", "nef", "raw", "default", "none", "orig", "originals", "0", "1"}) {
      CPPUNIT_ASSERT_MESSAGE(v, !parseFormat(v).has_value());
    }
  }

  void testFutureFormatsAreInvalidInV1() {
    // §0/§13: WebP/AVIF output is a later stage.
    for (const char* v : {"webp", "avif", "jxl", "mp4", "hls"}) {
      CPPUNIT_ASSERT_MESSAGE(v, !parseFormat(v).has_value());
    }
  }

  void testEmptyIsInvalid() {
    CPPUNIT_ASSERT(!parseFormat("").has_value());
  }

  void testValuesAreCaseSensitive() {
    for (const char* v : {"AUTO", "Auto", "JPEG", "Jpeg", "PNG", "Png", "ORIGINAL", "Original"}) {
      CPPUNIT_ASSERT_MESSAGE(v, !parseFormat(v).has_value());
    }
  }

  void testMimeTypesAreNotFormatValues() {
    for (const char* v : {"image/jpeg", "image/png", ".jpeg", ".png", "jpeg ", " png"}) {
      CPPUNIT_ASSERT_MESSAGE(v, !parseFormat(v).has_value());
    }
  }

  void testHostileValuesAreInvalid() {
    CPPUNIT_ASSERT(!parseFormat(std::string("jpeg\0", 5)).has_value());
    CPPUNIT_ASSERT(!parseFormat(std::string("\0", 1)).has_value());
    CPPUNIT_ASSERT(!parseFormat(std::string(100000, 'j')).has_value());
    CPPUNIT_ASSERT(!parseFormat(std::string(100000, '\xff')).has_value());
    CPPUNIT_ASSERT(!parseFormat("jpeg,png").has_value());
    CPPUNIT_ASSERT(!parseFormat("jpeg;q=0.5").has_value());
  }
};

class SourceExtensionTest: public CppUnit::TestFixture {
  CPPUNIT_TEST_SUITE(SourceExtensionTest);
  CPPUNIT_TEST(testLowercaseExtensions);
  CPPUNIT_TEST(testJpgAndJpegAreTheSameFormat);
  CPPUNIT_TEST(testHeicAndHeifAreOneFamily);
  CPPUNIT_TEST(testUppercaseAndMixedCase);
  CPPUNIT_TEST(testLeadingDotIsOptional);
  CPPUNIT_TEST(testUnknownExtensionsAreNotSources);
  CPPUNIT_TEST(testNearMissesAreNotSources);
  CPPUNIT_TEST(testHostileExtensions);
  CPPUNIT_TEST(testMappedSourcesDriveNegotiation);
  CPPUNIT_TEST_SUITE_END();

public:
  void testLowercaseExtensions() {
    CPPUNIT_ASSERT(sourceFromExtension("jpg") == Src::Jpeg);
    CPPUNIT_ASSERT(sourceFromExtension("jpeg") == Src::Jpeg);
    CPPUNIT_ASSERT(sourceFromExtension("png") == Src::Png);
    CPPUNIT_ASSERT(sourceFromExtension("heic") == Src::Heic);
    CPPUNIT_ASSERT(sourceFromExtension("heif") == Src::Heic);
    CPPUNIT_ASSERT(sourceFromExtension("nef") == Src::Nef);
    CPPUNIT_ASSERT(sourceFromExtension("mov") == Src::Mov);
    CPPUNIT_ASSERT(sourceFromExtension("mp4") == Src::Mp4);
    CPPUNIT_ASSERT(sourceFromExtension("aae") == Src::Aae);
  }

  void testJpgAndJpegAreTheSameFormat() {
    CPPUNIT_ASSERT(sourceFromExtension("jpg") == sourceFromExtension("jpeg"));
    CPPUNIT_ASSERT(sourceFromExtension("JPG") == sourceFromExtension("JPEG"));
  }

  void testHeicAndHeifAreOneFamily() {
    // §5.3/§2: HEIC and HEIF are one family, both served as image/heic.
    CPPUNIT_ASSERT(sourceFromExtension("heic") == sourceFromExtension("heif"));
    CPPUNIT_ASSERT(sourceFromExtension("HEIC") == sourceFromExtension("heif"));
  }

  void testUppercaseAndMixedCase() {
    // Ingest lowercases the extension, but the mapping must not depend on that (contentType() lowercases too).
    CPPUNIT_ASSERT(sourceFromExtension("JPG") == Src::Jpeg);
    CPPUNIT_ASSERT(sourceFromExtension("Jpeg") == Src::Jpeg);
    CPPUNIT_ASSERT(sourceFromExtension("PNG") == Src::Png);
    CPPUNIT_ASSERT(sourceFromExtension("HEIC") == Src::Heic);
    CPPUNIT_ASSERT(sourceFromExtension("HeIf") == Src::Heic);
    CPPUNIT_ASSERT(sourceFromExtension("NEF") == Src::Nef);
    CPPUNIT_ASSERT(sourceFromExtension("MOV") == Src::Mov);
    CPPUNIT_ASSERT(sourceFromExtension("Mp4") == Src::Mp4);
    CPPUNIT_ASSERT(sourceFromExtension("AAE") == Src::Aae);
  }

  void testLeadingDotIsOptional() {
    // The stored/served path carries the dot (`<id>.jpg`); contentType() works from `path.extension()`.
    CPPUNIT_ASSERT(sourceFromExtension(".jpg") == Src::Jpeg);
    CPPUNIT_ASSERT(sourceFromExtension(".JPEG") == Src::Jpeg);
    CPPUNIT_ASSERT(sourceFromExtension(".png") == Src::Png);
    CPPUNIT_ASSERT(sourceFromExtension(".heif") == Src::Heic);
    CPPUNIT_ASSERT(sourceFromExtension(".NEF") == Src::Nef);
    CPPUNIT_ASSERT(sourceFromExtension(".mov") == Src::Mov);
    CPPUNIT_ASSERT(sourceFromExtension(".mp4") == Src::Mp4);
    CPPUNIT_ASSERT(sourceFromExtension(".aae") == Src::Aae);
    for (const char* e : {".", "..", "..jpg", ".jpg.", "..png"}) {
      CPPUNIT_ASSERT_MESSAGE(e, !sourceFromExtension(e).has_value());
    }
  }

  void testUnknownExtensionsAreNotSources() {
    for (const char* e :
         {"gif", "webp", "avif", "bmp", "tiff", "tif", "cr2", "dng", "txt", "xml", "mkv", "avi", "pdf", "exe", ""}) {
      CPPUNIT_ASSERT_MESSAGE(std::string("'") + e + "'", !sourceFromExtension(e).has_value());
    }
  }

  void testNearMissesAreNotSources() {
    for (const char* e : {"jpgg", "jp",   "jpe", "pn",   "pngg",    "hei",     "heics", "ne",   "nefs",  "mo",   "movv",
                          "mp",   "mp44", "aa",  "aaee", "jpg.exe", "tar.jpg", " jpg",  "jpg ", "jpg\n", "\tpng"}) {
      CPPUNIT_ASSERT_MESSAGE(std::string("'") + e + "'", !sourceFromExtension(e).has_value());
    }
  }

  void testHostileExtensions() {
    CPPUNIT_ASSERT(!sourceFromExtension(std::string("jpg\0", 4)).has_value());
    CPPUNIT_ASSERT(!sourceFromExtension(std::string("\0", 1)).has_value());
    CPPUNIT_ASSERT(!sourceFromExtension(std::string(100000, 'j')).has_value());
    CPPUNIT_ASSERT(!sourceFromExtension("../jpg").has_value());
    CPPUNIT_ASSERT(!sourceFromExtension("j\xc3\xa9g").has_value());
  }

  void testMappedSourcesDriveNegotiation() {
    // End to end through the mapping: stored extension -> negotiation.
    auto src = sourceFromExtension("jpg");
    CPPUNIT_ASSERT(src.has_value());
    CPPUNIT_ASSERT(sameResult(run(*src, Size::Full, Fmt::Auto), expectOriginal()));
    auto heic = sourceFromExtension("HEIC");
    CPPUNIT_ASSERT(heic.has_value());
    CPPUNIT_ASSERT(sameResult(run(*heic, Size::Full, Fmt::Auto), expectDerivative(Size::Full, Fmt::Jpeg)));
    auto mov = sourceFromExtension("mov");
    CPPUNIT_ASSERT(mov.has_value());
    CPPUNIT_ASSERT(sameResult(run(*mov, Size::Thumb, Fmt::Auto), expectError(415)));
  }
};

CPPUNIT_TEST_SUITE_REGISTRATION(SizeParamTest);
CPPUNIT_TEST_SUITE_REGISTRATION(FormatParamTest);
CPPUNIT_TEST_SUITE_REGISTRATION(SourceExtensionTest);
