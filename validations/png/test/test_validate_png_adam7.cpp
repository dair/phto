// Interlaced (Adam7) PNG regression tests for the blob validator.
//
// validatePng must read every Adam7 pass. Reading only `height` rows without interlace handling
// stops inside pass 6 and never looks at the rest, so damage in the late passes went unnoticed
// and valid files made libpng warn "IDAT: Too much image data". Fixtures come from
// Adam7Fixtures.cpp; stderr is captured to assert that libpng stays silent on valid input.

#include <cppunit/TestFixture.h>
#include <cppunit/extensions/HelperMacros.h>
#include <cppunit/extensions/TestFactoryRegistry.h>
#include <validations/png/test/Adam7Fixtures.h>
#include <validations/png/test/StderrCapture.h>
#include <validations/png/validate_png.h>

#include <string>
#include <vector>

using namespace png_detail;

class ValidatePngAdam7Test: public CppUnit::TestFixture {
  CPPUNIT_TEST_SUITE(ValidatePngAdam7Test);
  CPPUNIT_TEST(testFixturesAreAdam7);
  CPPUNIT_TEST(testValidInterlacedImagesAcceptedWithoutWarnings);
  CPPUNIT_TEST(testDamageInAnyPassRejected);
  CPPUNIT_TEST(testControlsNonInterlacedUnchanged);
  CPPUNIT_TEST_SUITE_END();

  /// Runs every case; returns the labels of the cases that did not meet their expectation.
  static std::string run(const std::vector<adam7::Case>& cases, size_t& rejected) {
    std::string failures;
    size_t failed = 0;
    for (const auto& c : cases) {
      adam7::StderrCapture capture;
      ValidationResult r = validatePng(c.png.data(), c.png.size());
      std::string warnings = capture.finish();
      std::string problem;
      switch (c.expect) {
        case adam7::Expect::Valid:
          if (r != VALID) {
            problem = "expected VALID, got " + std::to_string(r);
          } else if (warnings.find("libpng warning") != std::string::npos) {
            problem = "valid file made libpng warn: " + warnings;
          }
          break;
        case adam7::Expect::Invalid:
          if (r != INVALID) {
            problem = "expected INVALID, got " + std::to_string(r);
          }
          break;
        case adam7::Expect::Either:
          if (r == WRONG) {
            problem = "got WRONG";
          }
          break;
      }
      rejected += r == INVALID ? 1 : 0;
      if (!problem.empty() && ++failed <= 25) {
        failures += "\n  [" + c.label + "] " + problem;
      }
    }
    if (failed > 25) {
      failures += "\n  ... and " + std::to_string(failed - 25) + " more";
    }
    return failed ? std::to_string(failed) + " of " + std::to_string(cases.size()) + " cases failed:" + failures : "";
  }

  static void checkAdam7Header(const std::vector<adam7::Case>& cases) {
    for (const auto& c : cases) {
      CPPUNIT_ASSERT_MESSAGE(c.label + ": fixture generated", c.png.size() > 33);
      // IHDR data starts at offset 16; the interlace method is its 13th byte.
      CPPUNIT_ASSERT_EQUAL_MESSAGE(c.label + ": IHDR interlace method", c.interlaced ? 1 : 0, int(c.png[28]));
    }
  }

public:
  void testFixturesAreAdam7() {
    checkAdam7Header(adam7::validCases());
    checkAdam7Header(adam7::corruptCases());
    checkAdam7Header(adam7::controlCases());
  }

  /// Every colour type / bit depth, with passes empty at odd sizes: accepted, and libpng prints
  /// nothing (the unfixed validator left data unread and warned "Too much image data").
  void testValidInterlacedImagesAcceptedWithoutWarnings() {
    auto cases = adam7::validCases();
    CPPUNIT_ASSERT_MESSAGE("valid matrix is not vacuous", cases.size() >= 150);
    size_t rejected = 0;
    std::string failures = run(cases, rejected);
    CPPUNIT_ASSERT_MESSAGE(failures, failures.empty());
    CPPUNIT_ASSERT_EQUAL(size_t{0}, rejected);
  }

  /// Core regression: truncation (CRC and chunk length fixed) and filter-byte damage in each
  /// pass, notably passes 6 and 7, must be rejected.
  void testDamageInAnyPassRejected() {
    auto cases = adam7::corruptCases();
    size_t rejected = 0;
    std::string failures = run(cases, rejected);
    CPPUNIT_ASSERT_MESSAGE(failures, failures.empty());
    CPPUNIT_ASSERT_MESSAGE("damage matrix is not vacuous", rejected >= 300);
  }

  /// Non-interlaced behaviour is unchanged.
  void testControlsNonInterlacedUnchanged() {
    auto cases = adam7::controlCases();
    size_t rejected = 0;
    std::string failures = run(cases, rejected);
    CPPUNIT_ASSERT_MESSAGE(failures, failures.empty());
    CPPUNIT_ASSERT_MESSAGE("control damage is not vacuous", rejected >= 50);
  }
};

CPPUNIT_TEST_SUITE_REGISTRATION(ValidatePngAdam7Test);
