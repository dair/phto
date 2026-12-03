// Plan 0023 §8.2, decision 6: cancellation gives status Cancelled and no bytes, never an exception, at every point the
// pipeline polls (decode rows, resampling, LibRaw progress, before encode), for every source kind.

#include <cppunit/TestFixture.h>
#include <cppunit/extensions/HelperMacros.h>
#include <cppunit/extensions/TestFactoryRegistry.h>

#include <algorithm>

#include "NefFixtures.h"
#include "PipelineChecks.h"

using namespace pipe_test;

namespace {

struct Subject {
  std::string name;
  std::string path;
  Src kind;
  Pst preset;
};

constexpr Pst PRESETS[] = {Pst::Thumb, Pst::Preview, Pst::Full};

} // namespace

class PipelineCancelTest: public CppUnit::TestFixture {
  CPPUNIT_TEST_SUITE(PipelineCancelTest);
  CPPUNIT_TEST(testCancelBeforeAnyWorkIsReportedForEverySource);
  CPPUNIT_TEST(testCancelAtSeveralPollsIsReportedForEverySource);
  CPPUNIT_TEST(testCancelLateInAJpegDecodeIsHonoured);
  CPPUNIT_TEST(testCancelNeverThrowsAndNeverLeavesBytes);
  CPPUNIT_TEST(testPollsAreMadeBeforeAnyDecodeOfALargeSource);
  CPPUNIT_TEST(testAFullRunAfterACancelGivesTheSameBytesAsBefore);
  CPPUNIT_TEST(testCancelBeyondTheLastPollCompletes);
  CPPUNIT_TEST(testImmediateCancelStopsAfterTheFirstPoll);
  CPPUNIT_TEST(testThereIsAPollAfterTheLastRowBeforeTheEncode);
  CPPUNIT_TEST_SUITE_END();

  // Built once per process: the large fixtures are expensive and shared read-only by every test of this fixture.
  static const std::vector<Subject>& subjectList() {
    static const TempDir dir;
    static const std::vector<Subject> list = {
      {"jpeg", dir.write("a.jpg", jpegQuadrants(2200, 1500)), Src::Jpeg, Pst::Full},
      {"progressive jpeg", dir.write("p.jpg", jpegQuadrants(2200, 1500, 3, 1, true)), Src::Jpeg, Pst::Full},
      {"png", dir.write("a.png", pngQuadrants(1600, 1100, 3)), Src::Png, Pst::Full},
      {"adam7 png", dir.write("i.png", pngQuadrants(1000, 800, 3, 1, true)), Src::Png, Pst::Full},
      {"heic", dir.write("a.heic", heicQuadrants(1200, 800, {{768, 512}})), Src::Heic, Pst::Full},
      {"nef", nef_test::committedNefPath(), Src::Nef, Pst::Full},
    };
    return list;
  }

  static std::vector<Subject> subjects(Pst preset) {
    std::vector<Subject> list = subjectList();
    for (Subject& s : list) {
      s.preset = preset;
    }
    return list;
  }

  TempDir m_dir;

public:
  void testCancelBeforeAnyWorkIsReportedForEverySource() {
    for (const Pst preset : PRESETS) {
      for (const Subject& s : subjects(preset)) {
        const std::string what = s.name + " " + pstName(preset) + " cancelled at the first poll";
        const RunOut r = renderCancelledImmediately(s.path, s.kind, s.preset, Fmt::Jpeg);
        CPPUNIT_ASSERT_MESSAGE(what + ": must not fail: " + describe(r), !r.failed());
        CPPUNIT_ASSERT_MESSAGE(what + ": status must be Cancelled", r.cancelled);
        CPPUNIT_ASSERT_MESSAGE(what + ": no bytes", r.bytes.empty());
        CPPUNIT_ASSERT_MESSAGE(what + ": no fallback", !r.fellBack);
      }
    }
  }

  void testCancelAtSeveralPollsIsReportedForEverySource() {
    for (const Pst preset : {Pst::Thumb, Pst::Full}) {
      for (const Subject& s : subjects(preset)) {
        const RunOut clean = render(s.path, s.kind, s.preset, Fmt::Jpeg);
        CPPUNIT_ASSERT_MESSAGE(s.name + ": uncancelled run " + describe(clean), clean.ok());
        CPPUNIT_ASSERT_MESSAGE(s.name + ": the pipeline polls at least once", clean.polls >= 1);
        for (const long at : {1L, 2L, clean.polls / 2, clean.polls - 1, clean.polls}) {
          if (at < 1) {
            continue;
          }
          const std::string what = s.name + " " + pstName(preset) + " cancelled at poll " + std::to_string(at) +
                                   " of " + std::to_string(clean.polls);
          const RunOut r = render(s.path, s.kind, s.preset, Fmt::Jpeg, {}, at);
          CPPUNIT_ASSERT_MESSAGE(what + ": must not fail: " + describe(r), !r.failed());
          CPPUNIT_ASSERT_MESSAGE(what + ": status must be Cancelled", r.cancelled);
          CPPUNIT_ASSERT_MESSAGE(what + ": no bytes", r.bytes.empty());
        }
      }
    }
  }

  void testCancelLateInAJpegDecodeIsHonoured() {
    // A tall JPEG polls per row: a cancel in the middle of ~1700 rows stops the job well before the end.
    const std::string path = m_dir.write("tall.jpg", jpegQuadrants(1000, 3000));
    const RunOut clean = render(path, Src::Jpeg, Pst::Full, Fmt::Jpeg);
    CPPUNIT_ASSERT_MESSAGE(describe(clean), clean.ok());
    CPPUNIT_ASSERT_MESSAGE("a 3000-row source is polled more than once per few rows", clean.polls >= 100);
    const RunOut r = render(path, Src::Jpeg, Pst::Full, Fmt::Jpeg, {}, clean.polls / 2);
    CPPUNIT_ASSERT_MESSAGE(describe(r), !r.failed() && r.cancelled && r.bytes.empty());
    CPPUNIT_ASSERT_MESSAGE("the cancelled job stopped polling soon after the cancel", r.polls <= clean.polls / 2 + 8);
  }

  void testCancelNeverThrowsAndNeverLeavesBytes() {
    for (const Fmt fmt : {Fmt::Jpeg, Fmt::Png}) {
      for (const Subject& s : subjects(Pst::Preview)) {
        const RunOut r = render(s.path, s.kind, s.preset, fmt, {}, 1);
        CPPUNIT_ASSERT_MESSAGE(
          s.name + " -> " + fmtName(fmt) + ": " + describe(r), r.cancelled && !r.failed() && r.bytes.empty()
        );
        CPPUNIT_ASSERT_MESSAGE(s.name + ": no size reported for nothing", !r.iccDropped && !r.fellBack);
      }
    }
  }

  void testPollsAreMadeBeforeAnyDecodeOfALargeSource() {
    // The first poll happens before the (uninterruptible) HEIC decode and before LibRaw unpacks: cancelling there skips
    // the decode entirely. Observable as a short run: a cancelled HEIC/NEF job polls only a few times.
    for (const Subject& s : subjects(Pst::Full)) {
      if (s.kind != Src::Heic && s.kind != Src::Nef) {
        continue;
      }
      const RunOut r = render(s.path, s.kind, s.preset, Fmt::Jpeg, {}, 1);
      CPPUNIT_ASSERT_MESSAGE(s.name + ": " + describe(r), r.cancelled);
      CPPUNIT_ASSERT_MESSAGE(s.name + ": stops promptly after the first poll", r.polls <= 8);
    }
  }

  void testAFullRunAfterACancelGivesTheSameBytesAsBefore() {
    for (const Subject& s : subjects(Pst::Thumb)) {
      const RunOut before = render(s.path, s.kind, s.preset, Fmt::Jpeg);
      CPPUNIT_ASSERT_MESSAGE(s.name + ": " + describe(before), before.ok());
      const RunOut cancelled = render(s.path, s.kind, s.preset, Fmt::Jpeg, {}, std::max(1L, before.polls / 2));
      CPPUNIT_ASSERT_MESSAGE(s.name + ": cancelled", cancelled.cancelled);
      const RunOut after = render(s.path, s.kind, s.preset, Fmt::Jpeg);
      CPPUNIT_ASSERT_MESSAGE(s.name + ": " + describe(after), after.ok());
      CPPUNIT_ASSERT_MESSAGE(
        s.name + ": a cancel must leave no state behind (output differs)", before.bytes == after.bytes
      );
    }
  }

  void testImmediateCancelStopsAfterTheFirstPoll() {
    // A check that is true from the first poll cancels at the start of runRendition: no decoder, no further poll.
    for (const Subject& s : subjects(Pst::Thumb)) {
      const RunOut r = render(s.path, s.kind, s.preset, Fmt::Jpeg, {}, 1);
      CPPUNIT_ASSERT_MESSAGE(s.name + ": " + describe(r), r.cancelled && !r.failed() && r.bytes.empty());
      CPPUNIT_ASSERT_EQUAL_MESSAGE(s.name + ": polls after an immediate cancel", 1L, r.polls);
    }
  }

  void testThereIsAPollAfterTheLastRowBeforeTheEncode() {
    // 24 rows: a poll at the start, one per pushed row and more after the last row, the last one before the encode.
    const std::string path = m_dir.write("tiny.png", pngQuadrants(24, 24, 3));
    const RunOut clean = render(path, Src::Png, Pst::Full, Fmt::Png);
    CPPUNIT_ASSERT_MESSAGE(describe(clean), clean.ok());
    // Measured on the step 5 pipeline: H + 3 polls (start, one per row, the finish of the resampler, before the
    // encode). A lower bound only: dropping the poll before the encode (cancel arriving after the last row could no
    // longer stop the encode) is the regression this guards.
    CPPUNIT_ASSERT_MESSAGE("polls " + std::to_string(clean.polls) + " for 24 rows", clean.polls >= 24 + 3);
    const RunOut r = render(path, Src::Png, Pst::Full, Fmt::Png, {}, clean.polls);
    CPPUNIT_ASSERT_MESSAGE(
      "a check true from the last poll on: " + describe(r), r.cancelled && !r.failed() && r.bytes.empty()
    );
  }

  void testCancelBeyondTheLastPollCompletes() {
    for (const Subject& s : subjects(Pst::Thumb)) {
      const RunOut clean = render(s.path, s.kind, s.preset, Fmt::Jpeg);
      CPPUNIT_ASSERT_MESSAGE(describe(clean), clean.ok());
      const RunOut late = render(s.path, s.kind, s.preset, Fmt::Jpeg, {}, clean.polls + 1);
      CPPUNIT_ASSERT_MESSAGE(
        s.name + ": a cancel that never fires must not change the result: " + describe(late), late.ok()
      );
      CPPUNIT_ASSERT_MESSAGE(s.name + ": same bytes", late.bytes == clean.bytes);
    }
  }
};

CPPUNIT_TEST_SUITE_REGISTRATION(PipelineCancelTest);
