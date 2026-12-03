#include "PipelineMatrix.h"

#include <cppunit/extensions/HelperMacros.h>

#include "PipelineChecks.h"

namespace pipe_test {

namespace {

constexpr Pst PRESETS[] = {Pst::Thumb, Pst::Preview, Pst::Full};
constexpr Fmt FORMATS[] = {Fmt::Jpeg, Fmt::Png};

} // namespace

void runAllCombos(const Source& s) {
  for (const Pst preset : PRESETS) {
    for (const Fmt fmt : FORMATS) {
      if (s.skipFullPng && preset == Pst::Full && fmt == Fmt::Png) {
        continue;
      }
      const std::string what = s.name + " " + pstName(preset) + " -> " + fmtName(fmt);
      const RunOut r = render(s.path, s.kind, preset, fmt);
      auto dec = s.decoded[static_cast<std::size_t>(preset)];
      if (dec.first == 0) {
        dec = {s.w, s.h};
      }
      const auto [w, h] = refTarget(dec.first, dec.second, presetEdge(preset));
      Want want;
      want.fmt = fmt;
      want.preset = preset;
      want.w = w;
      want.h = h;
      want.slack = (s.kind == Src::Jpeg || s.kind == Src::Nef) && preset != Pst::Full ? 1 : 0;
      want.srcChannels = s.channels;
      want.grayPattern = s.grayPattern;
      want.icc = s.icc;
      want.orientation = s.reference.px.empty() ? 1 : 0;
      checkRendition(what, r, want);
      if (!s.reference.px.empty()) {
        const double diff = gridDiff(decodeOutput(r.bytes, fmt), s.reference, 4);
        CPPUNIT_ASSERT_MESSAGE(
          what + ": coarse 4x4 grid differs from the reference by " + std::to_string(diff), diff <= s.gridTol
        );
      }
      CPPUNIT_ASSERT_MESSAGE(what + ": no fallback on a healthy file", !r.fellBack);
      CPPUNIT_ASSERT_EQUAL_MESSAGE(
        what + ": the planned path is the path taken",
        std::string(pathName(r.plannedPath)),
        std::string(pathName(r.path))
      );
      CPPUNIT_ASSERT_MESSAGE(what + ": no ICC drop", !r.iccDropped);
      CPPUNIT_ASSERT_MESSAGE(what + ": no wide-gamut flag", !r.wideGamutUntagged);
      const Path expectPath = preset == Pst::Thumb ? s.pathThumb : s.pathOther;
      if (expectPath != Path::Unknown) {
        CPPUNIT_ASSERT_EQUAL_MESSAGE(
          what + ": decode path", std::string(pathName(expectPath)), std::string(pathName(r.path))
        );
      }
    }
  }
}

} // namespace pipe_test
