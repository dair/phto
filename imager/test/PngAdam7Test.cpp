// PngAdam7Test.cpp
//
// Interlaced (Adam7) PNGs through both ingest validators: the Blob validator (IValidator) and
// the file based stream validator (IStreamValidator). Both must read every Adam7 pass, so
//  - valid images of every colour type / bit depth / odd size are accepted without any libpng
//    warning ("IDAT: Too much image data" was printed when the later passes were left unread),
//  - damage that only exists in the late passes (6 and 7), with intact CRCs, is rejected,
//  - both validators return the same verdict on every case, valid or damaged,
//  - non-interlaced files behave as before.
// Fixtures are generated in memory (validations/png/test/Adam7Fixtures.cpp).

#include <cppunit/TestFixture.h>
#include <cppunit/extensions/HelperMacros.h>
#include <cppunit/extensions/TestFactoryRegistry.h>
#include <cppunit/ui/text/TestRunner.h>
#include <imager/Validators.h>
#include <unistd.h>
#include <validations/png/test/Adam7Fixtures.h>
#include <validations/png/test/StderrCapture.h>

#include <atomic>
#include <filesystem>
#include <fstream>
#include <string>
#include <vector>

namespace fs = std::filesystem;
using namespace imager;

class PngAdam7Test: public CppUnit::TestFixture {
  CPPUNIT_TEST_SUITE(PngAdam7Test);
  CPPUNIT_TEST(testValidInterlacedAcceptedByBothWithoutWarnings);
  CPPUNIT_TEST(testDamageInAnyPassRejectedByBoth);
  CPPUNIT_TEST(testBlobAndStreamAgreeOnEveryInterlacedCase);
  CPPUNIT_TEST(testNonInterlacedControlsUnchanged);
  CPPUNIT_TEST_SUITE_END();

  fs::path m_dir;

  /// Runs `cases` through both validators. Returns a description of every case that missed its
  /// expectation or on which the validators disagreed (empty when all is well).
  std::string run(const std::vector<adam7::Case>& cases, size_t& rejected, size_t& disagreements) {
    auto blobV = createPngValidator();
    auto streamV = createPngStreamValidator();
    const fs::path file = m_dir / "case.png";
    std::string failures;
    size_t failed = 0;
    for (const auto& c : cases) {
      {
        std::ofstream out(file, std::ios::binary | std::ios::trunc);
        out.write(reinterpret_cast<const char*>(c.png.data()), static_cast<std::streamsize>(c.png.size()));
      }
      adam7::StderrCapture capture;
      auto b = blobV->validate(c.png.data(), c.png.size());
      auto s = streamV->validateFile(file);
      std::string warnings = capture.finish();

      std::string problem;
      if (b.valid != s.valid) {
        ++disagreements;
        problem = std::string("blob ") + (b.valid ? "accepts" : "rejects") + " but stream " +
                  (s.valid ? "accepts" : "rejects") + " (blob='" + b.errorMessage + "', stream='" + s.errorMessage +
                  "')";
      } else if (c.expect == adam7::Expect::Valid && !s.valid) {
        problem = "expected valid, rejected: blob='" + b.errorMessage + "', stream='" + s.errorMessage + "'";
      } else if (c.expect == adam7::Expect::Valid && warnings.find("libpng warning") != std::string::npos) {
        problem = "valid file made libpng warn: " + warnings;
      } else if (c.expect == adam7::Expect::Invalid && s.valid) {
        problem = "damaged file accepted by both validators";
      }
      if (!s.valid) {
        ++rejected;
        if (s.errorMessage.empty() || b.errorMessage.empty()) {
          problem += " rejection carries no message";
        }
      }
      if (!problem.empty() && ++failed <= 25) {
        failures += "\n  [" + c.label + "] " + problem;
      }
    }
    if (failed > 25) {
      failures += "\n  ... and " + std::to_string(failed - 25) + " more";
    }
    return failed ? std::to_string(failed) + " of " + std::to_string(cases.size()) + " cases failed:" + failures : "";
  }

public:
  void setUp() override {
    static std::atomic<int> n{0};
    m_dir = fs::temp_directory_path() / ("imager_adam7_" + std::to_string(::getpid()) + "_" + std::to_string(n++));
    fs::create_directories(m_dir);
  }

  void tearDown() override {
    std::error_code ec;
    fs::remove_all(m_dir, ec);
  }

  void testValidInterlacedAcceptedByBothWithoutWarnings() {
    auto cases = adam7::validCases();
    CPPUNIT_ASSERT_MESSAGE("valid matrix is not vacuous", cases.size() >= 150);
    size_t rejected = 0, disagreements = 0;
    std::string failures = run(cases, rejected, disagreements);
    CPPUNIT_ASSERT_MESSAGE(failures, failures.empty());
    CPPUNIT_ASSERT_EQUAL(size_t{0}, rejected);
  }

  /// Core regression: damage with correct CRCs in each pass (truncated deflate stream, short
  /// scanline data, invalid filter byte) is rejected by both validators.
  void testDamageInAnyPassRejectedByBoth() {
    auto cases = adam7::corruptCases();
    size_t rejected = 0, disagreements = 0;
    std::string failures = run(cases, rejected, disagreements);
    CPPUNIT_ASSERT_MESSAGE(failures, failures.empty());
    CPPUNIT_ASSERT_MESSAGE("damage matrix is not vacuous: rejected " + std::to_string(rejected), rejected >= 300);
  }

  /// Equivalence: whatever the verdict, blob and stream give the same one on valid and damaged
  /// interlaced inputs alike (including the cases whose outcome is left to libpng).
  void testBlobAndStreamAgreeOnEveryInterlacedCase() {
    std::vector<adam7::Case> cases = adam7::validCases();
    for (auto& c : adam7::corruptCases()) {
      cases.push_back(std::move(c));
    }
    size_t rejected = 0, disagreements = 0;
    run(cases, rejected, disagreements);
    CPPUNIT_ASSERT_EQUAL_MESSAGE(
      "blob/stream disagreements over " + std::to_string(cases.size()) + " cases", size_t{0}, disagreements
    );
    CPPUNIT_ASSERT(rejected > 0 && rejected < cases.size());
  }

  void testNonInterlacedControlsUnchanged() {
    auto cases = adam7::controlCases();
    size_t rejected = 0, disagreements = 0;
    std::string failures = run(cases, rejected, disagreements);
    CPPUNIT_ASSERT_MESSAGE(failures, failures.empty());
    CPPUNIT_ASSERT_MESSAGE("control damage is not vacuous", rejected >= 50);
  }
};

CPPUNIT_TEST_SUITE_REGISTRATION(PngAdam7Test);

int main() {
  CppUnit::TextUi::TestRunner runner;
  runner.addTest(CppUnit::TestFactoryRegistry::getRegistry().makeTest());
  return runner.run() ? 0 : 1;
}
