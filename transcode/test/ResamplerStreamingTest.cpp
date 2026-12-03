// Plan 0023 §4.2 / §11: the streaming row API and the whole-image wrapper must produce byte-identical output, for
// every push granularity (a previous project step shipped stream-vs-blob bugs that only direct equivalence tests
// caught).

#include <cppunit/TestFixture.h>
#include <cppunit/extensions/HelperMacros.h>
#include <cppunit/extensions/TestFactoryRegistry.h>

#include <string>
#include <vector>

#include "PixelFixtures.h"
#include "PixelSupport.h"

using namespace pixel_test;

namespace {

struct Size {
  int w, h;
  long edge;
};

const std::vector<std::vector<int>>& chunkPatterns() {
  static const std::vector<std::vector<int>> patterns = {
    {1},
    {2},
    {3},
    {7},
    {64},
    {1, 5, 2},
    {5, 1, 1, 9},
    {1000000},
  };
  return patterns;
}

std::string label(const Size& s, int ch, const std::vector<int>& chunks) {
  std::string c;
  for (int n : chunks) {
    c += std::to_string(n) + ",";
  }
  return std::to_string(s.w) + "x" + std::to_string(s.h) + "x" + std::to_string(ch) + " L=" + std::to_string(s.edge) +
         " chunks=" + c;
}

void expectEquivalent(const Img& src, const Size& s) {
  const ResampleResult whole = resample(src, s.edge);
  CPPUNIT_ASSERT_MESSAGE(label(s, src.ch, {}) + ": whole-image status", whole.status == Status::Ok);
  for (const auto& chunks : chunkPatterns()) {
    const ResampleResult streamed = resampleStreamed(src, s.edge, chunks);
    CPPUNIT_ASSERT_MESSAGE(label(s, src.ch, chunks) + ": status", streamed.status == Status::Ok);
    CPPUNIT_ASSERT_MESSAGE(
      label(s, src.ch, chunks) + ": " + describeDiff(whole.image, streamed.image), whole.image == streamed.image
    );
  }
}

} // namespace

class ResamplerStreamingTest: public CppUnit::TestFixture {
  CPPUNIT_TEST_SUITE(ResamplerStreamingTest);
  CPPUNIT_TEST(testNoiseEquivalenceWithLargeBoxFactor);
  CPPUNIT_TEST(testNoiseEquivalenceWithoutBoxStage);
  CPPUNIT_TEST(testNoiseEquivalenceWithPartialBoxBlocks);
  CPPUNIT_TEST(testSceneEquivalenceAllChannelCounts);
  CPPUNIT_TEST(testDegenerateGeometriesEquivalent);
  CPPUNIT_TEST(testNoUpscalePassThroughEquivalent);
  CPPUNIT_TEST(testPrimeSizesEquivalent);
  CPPUNIT_TEST(testRepeatedRunsAreIdentical);
  CPPUNIT_TEST_SUITE_END();

public:
  void testNoiseEquivalenceWithLargeBoxFactor() {
    for (int ch : {1, 3, 4}) {
      expectEquivalent(noise(640, 480, ch, 11), Size{640, 480, 100});
    }
  }

  void testNoiseEquivalenceWithoutBoxStage() {
    // 300x200 -> 250x167: k = 1, Lanczos only.
    for (int ch : {1, 3, 4}) {
      expectEquivalent(noise(300, 200, ch, 12), Size{300, 200, 250});
    }
  }

  void testNoiseEquivalenceWithPartialBoxBlocks() {
    // 1003x497 -> 100x50, k = 5: both axes end in a partial block.
    for (int ch : {1, 3, 4}) {
      expectEquivalent(noise(1003, 497, ch, 13), Size{1003, 497, 100});
      expectEquivalent(noise(497, 1003, ch, 14), Size{497, 1003, 100});
    }
  }

  void testSceneEquivalenceAllChannelCounts() {
    for (int ch : {1, 3, 4}) {
      expectEquivalent(asymmetricScene(800, 600, ch), Size{800, 600, 128});
      expectEquivalent(asymmetricScene(333, 777, ch), Size{333, 777, 64});
    }
  }

  void testDegenerateGeometriesEquivalent() {
    for (int ch : {1, 3, 4}) {
      expectEquivalent(noise(1, 500, ch, 15), Size{1, 500, 50});
      expectEquivalent(noise(500, 1, ch, 16), Size{500, 1, 50});
      expectEquivalent(noise(1, 1, ch, 17), Size{1, 1, 10});
      expectEquivalent(noise(2, 3, ch, 18), Size{2, 3, 1});
    }
  }

  void testNoUpscalePassThroughEquivalent() {
    for (int ch : {1, 3, 4}) {
      expectEquivalent(noise(50, 40, ch, 19), Size{50, 40, 100});
      expectEquivalent(noise(50, 40, ch, 20), Size{50, 40, 50});
    }
  }

  void testPrimeSizesEquivalent() {
    expectEquivalent(noise(997, 601, 3, 21), Size{997, 601, 61});
    expectEquivalent(noise(601, 997, 4, 22), Size{601, 997, 13});
    expectEquivalent(noise(101, 103, 1, 23), Size{101, 103, 2});
  }

  void testRepeatedRunsAreIdentical() {
    // No state may leak between uses of the library (static buffers, kernel caches).
    const Img src = noise(333, 222, 3, 24);
    const ResampleResult first = resampleStreamed(src, 70, {3});
    for (int i = 0; i < 3; ++i) {
      CPPUNIT_ASSERT(resampleStreamed(src, 70, {3}).image == first.image);
      CPPUNIT_ASSERT(resample(src, 70).image == first.image);
    }
  }
};

CPPUNIT_TEST_SUITE_REGISTRATION(ResamplerStreamingTest);
