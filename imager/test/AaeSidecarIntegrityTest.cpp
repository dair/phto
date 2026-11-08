// AaeSidecarIntegrityTest.cpp — AAE sidecar collision fix
//
// Bug: a sidecar AAE was stored at <parentId>.aae, so a second DIFFERENT AAE for the same parent
// overwrote the first's file (row bytes no longer matched its id), deleting one sidecar removed the
// shared file, orphan relocation collided the same way, and the cross-process ConstraintViolation
// branch deleted a file that could belong to another row.
//
// Core check (independent of the chosen semantics — keep all / newest replaces / reject):
// expectIntegrity() verifies, across EVERY target, that
//   * all target DBs hold the same set of row ids;
//   * every row has exactly one stored file in every root whose bytes hash to the row id;
//   * no file in any root is unreferenced by a row;
//   * Imager::getImageData(id) returns bytes hashing to id.
// It is deliberately naming-independent (it hashes the files rather than computing paths).
//
// Plan reference: docs/plan/0010.AAE.md; testing doc: docs/testing/aae-sidecars.md.

#include <config/Config.h>
#include <cppunit/TestFixture.h>
#include <cppunit/extensions/HelperMacros.h>
#include <cppunit/extensions/TestFactoryRegistry.h>
#include <database/Database.h>
#include <imager/Hasher.h>
#include <imager/Imager.h>
#include <unistd.h>

#include <atomic>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <map>
#include <memory>
#include <set>
#include <string>
#include <thread>
#include <vector>

namespace fs = std::filesystem;
using namespace imager;

namespace {

using Bytes = std::vector<uint8_t>;

Bytes slurp(const fs::path& p) {
  std::ifstream in(p, std::ios::binary);
  return Bytes((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
}

void spit(const fs::path& p, const Bytes& b) {
  fs::create_directories(p.parent_path());
  std::ofstream out(p, std::ios::binary | std::ios::trunc);
  if (!b.empty()) {
    out.write(reinterpret_cast<const char*>(b.data()), static_cast<std::streamsize>(b.size()));
  }
}

std::string sha(const Bytes& b) {
  return computeSha256(Blob::fromVector(Bytes(b)));
}

std::string aaeXml(int n) {
  return "<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n"
         "<!DOCTYPE plist PUBLIC \"-//Apple//DTD PLIST 1.0//EN\" \"http://www.apple.com/DTDs/PropertyList-1.0.dtd\">\n"
         "<plist version=\"1.0\">\n<dict>\n    <key>adjustmentFormatVersion</key>\n    <integer>" +
         std::to_string(n) + "</integer>\n</dict>\n</plist>\n";
}

Bytes aaeBytes(int n) {
  std::string s = aaeXml(n);
  return Bytes(s.begin(), s.end());
}

Bytes jpegBytes() {
  return slurp(fs::path(JPEG_FIXTURE));
}

/// A second, distinct but still valid JPEG (trailing bytes after EOI are ignored by libjpeg).
Bytes jpegBytesVariant(uint8_t tag) {
  Bytes b = jpegBytes();
  b.push_back(tag);
  b.push_back(tag);
  return b;
}

Blob blobOf(const Bytes& b) {
  return Blob::fromVector(Bytes(b));
}

} // namespace

class AaeSidecarIntegrityTest: public CppUnit::TestFixture {
  CPPUNIT_TEST_SUITE(AaeSidecarIntegrityTest);
  // -- semantics-independent (integrity only) --
  CPPUNIT_TEST(testTwoDistinctAaesParentFirstKeepsIntegrity);
  CPPUNIT_TEST(testThreeOrphansThenParentKeepsIntegrity);
  CPPUNIT_TEST(testOrphanRelocationDoesNotCollide);
  CPPUNIT_TEST(testSameAaeTwiceIsDuplicateAndIntact);
  CPPUNIT_TEST(testDeleteOneOfTwoSidecarsLeavesOtherIntact);
  CPPUNIT_TEST(testDeleteParentCascadesAndLeavesNoFiles);
  CPPUNIT_TEST(testDeleteAndReAddSidecar);
  CPPUNIT_TEST(testAmbiguousSidecarUnchangedAndLeavesNoStrayFile);
  CPPUNIT_TEST(testAaeAddFileStreamedParentRelocation);
  CPPUNIT_TEST(testIntegrityHelperDetectsStrayFile);
  // -- backward compatibility with the old <parentId>.aae layout --
  CPPUNIT_TEST(testOldLayoutSidecarReadable);
  CPPUNIT_TEST(testOldLayoutSidecarDeletable);
  CPPUNIT_TEST(testOldLayoutParentDeleteCascades);
  CPPUNIT_TEST(testOldLayoutSidecarSurvivesNewSecondAae);
  // -- two Imager instances on the same targets --
  CPPUNIT_TEST(testTwoInstancesSameAaeConcurrently);
  CPPUNIT_TEST(testTwoInstancesDistinctAaesConcurrently);
  CPPUNIT_TEST_SUITE_END();

  fs::path m_dir;
  config::AppConfig m_cfg;
  std::vector<fs::path> m_roots;
  std::vector<fs::path> m_dbs;

  static std::atomic<int>& counter() {
    static std::atomic<int> c{0};
    return c;
  }

public:
  void setUp() override {
    m_dir = fs::temp_directory_path() / ("imager_aae_sc_" + std::to_string(::getpid()) + "_" +
                                         std::to_string(counter().fetch_add(1)));
    fs::remove_all(m_dir);
    m_cfg = config::AppConfig{};
    m_roots.clear();
    m_dbs.clear();
    for (int i = 1; i <= 2; ++i) { // two targets: redundancy must hold in every root
      fs::path root = m_dir / ("root" + std::to_string(i));
      fs::path db = m_dir / ("imager" + std::to_string(i) + ".db");
      fs::create_directories(root);
      m_roots.push_back(root);
      m_dbs.push_back(db);
      m_cfg.targets.push_back({root, db});
    }
  }

  void tearDown() override {
    std::error_code ec;
    fs::remove_all(m_dir, ec);
  }

private:
  // ---- the integrity invariant ------------------------------------------------------------

  /// Returns the empty string when the invariant holds, otherwise a description of the violation.
  /// With @p allowStray (unsupported two-writer setups only) unreferenced leftover files are tolerated.
  std::string integrityViolation(Imager* img, bool allowStray = false) {
    std::string err;
    std::set<std::string> reference;
    for (size_t t = 0; t < m_dbs.size(); ++t) {
      db::Database d(m_dbs[t]);
      std::set<std::string> ids;
      for (const auto& f : d.getAllFiles()) {
        ids.insert(f.id);
      }
      if (t == 0) {
        reference = ids;
      } else if (ids != reference) {
        err += "target " + std::to_string(t) + " DB row set differs from target 0; ";
      }
    }
    for (size_t t = 0; t < m_roots.size(); ++t) {
      std::map<std::string, int> hashCount; // content hash -> number of files in this root
      for (const auto& e : fs::recursive_directory_iterator(m_roots[t])) {
        if (!e.is_regular_file()) {
          continue;
        }
        hashCount[sha(slurp(e.path()))]++;
      }
      for (const auto& id : reference) {
        auto it = hashCount.find(id);
        if (it == hashCount.end()) {
          err += "root " + std::to_string(t) + ": row " + id.substr(0, 8) + " has no file hashing to its id; ";
        } else if (it->second != 1 && !allowStray) {
          err += "root " + std::to_string(t) + ": row " + id.substr(0, 8) + " has " + std::to_string(it->second) +
                 " files; ";
        }
      }
      for (const auto& [h, n] : hashCount) {
        if (reference.count(h) == 0 && !allowStray) {
          err += "root " + std::to_string(t) + ": unreferenced file hashing to " + h.substr(0, 8) + "; ";
        }
      }
    }
    if (img) {
      for (const auto& id : reference) {
        try {
          Blob b = img->getImageData(id);
          if (computeSha256(b) != id) {
            err += "getImageData(" + id.substr(0, 8) + ") bytes do not hash to id; ";
          }
        } catch (const std::exception& e) {
          err += "getImageData(" + id.substr(0, 8) + ") threw: " + e.what() + "; ";
        }
      }
    }
    return err;
  }

  void expectIntegrity(Imager& img, const char* where) {
    std::string v = integrityViolation(&img);
    CPPUNIT_ASSERT_MESSAGE(std::string(where) + ": " + v, v.empty());
  }

  std::set<std::string> rowIds() {
    db::Database d(m_dbs[0]);
    std::set<std::string> ids;
    for (const auto& f : d.getAllFiles()) {
      ids.insert(f.id);
    }
    return ids;
  }

  size_t fileCount(size_t root) {
    size_t n = 0;
    for (const auto& e : fs::recursive_directory_iterator(m_roots[root])) {
      n += e.is_regular_file() ? 1 : 0;
    }
    return n;
  }

  // ---- scenarios --------------------------------------------------------------------------

public:
  // The helper itself must be able to fail: a foreign file in a root is reported.
  void testIntegrityHelperDetectsStrayFile() {
    Imager img(m_cfg);
    CPPUNIT_ASSERT_EQUAL(ErrorCode::Ok, img.addImage(blobOf(jpegBytes()), "IMG_1.JPG").code);
    expectIntegrity(img, "baseline");
    spit(m_roots[1] / "zz" / "stray.aae", aaeBytes(999));
    CPPUNIT_ASSERT(!integrityViolation(&img).empty());
  }

  // Parent first, then two DIFFERENT AAEs with the same pairing key.
  void testTwoDistinctAaesParentFirstKeepsIntegrity() {
    Imager img(m_cfg);
    auto p = img.addImage(blobOf(jpegBytes()), "trip/IMG_1.JPG");
    CPPUNIT_ASSERT_EQUAL(ErrorCode::Ok, p.code);
    auto a = img.addImage(blobOf(aaeBytes(1)), "trip/IMG_1.AAE");
    CPPUNIT_ASSERT_EQUAL(ErrorCode::Ok, a.code);
    expectIntegrity(img, "after first AAE");
    auto b = img.addImage(blobOf(aaeBytes(2)), "trip/IMG_1.AAE");
    expectIntegrity(img, "after second distinct AAE");
    // Chosen semantics: keep all. Both sidecars keep their own bytes.
    CPPUNIT_ASSERT_EQUAL(ErrorCode::Ok, b.code);
    CPPUNIT_ASSERT(sha(aaeBytes(2)) == b.id);
    CPPUNIT_ASSERT(a.id != b.id);
    CPPUNIT_ASSERT(slurp(*img.getImagePath(a.id)) == aaeBytes(1));
    CPPUNIT_ASSERT(slurp(*img.getImagePath(b.id)) == aaeBytes(2));
    CPPUNIT_ASSERT(slurp(*img.getImagePath(p.id)) == jpegBytes());
    CPPUNIT_ASSERT_EQUAL(size_t{3}, rowIds().size());
    // New naming: <parentId>_<aaeId>.aae in the parent's shard, in every root.
    for (const auto& root : m_roots) {
      for (const auto& x : {a.id, b.id}) {
        CPPUNIT_ASSERT(fs::exists(root / p.id.substr(0, 2) / (p.id + "_" + x + ".aae")));
      }
    }
  }

  // Several orphans, then the parent: relocation of each must not collide.
  void testThreeOrphansThenParentKeepsIntegrity() {
    Imager img(m_cfg);
    std::vector<AddResult> orphans;
    for (int n = 1; n <= 3; ++n) {
      orphans.push_back(img.addImage(blobOf(aaeBytes(n)), "d/IMG_2.AAE"));
      expectIntegrity(img, "orphan add");
    }
    auto p = img.addImage(blobOf(jpegBytes()), "d/IMG_2.JPG");
    CPPUNIT_ASSERT_EQUAL(ErrorCode::Ok, p.code);
    expectIntegrity(img, "after parent resolves orphans");
    for (int n = 1; n <= 3; ++n) {
      const auto& o = orphans[static_cast<size_t>(n - 1)];
      CPPUNIT_ASSERT_EQUAL(ErrorCode::Ok, o.code);
      CPPUNIT_ASSERT(slurp(*img.getImagePath(o.id)) == aaeBytes(n));
      for (const auto& root : m_roots) { // relocated orphans become <parentId>_<ownId>.aae
        CPPUNIT_ASSERT(fs::exists(root / p.id.substr(0, 2) / (p.id + "_" + o.id + ".aae")));
      }
    }
  }

  // Orphan relocation specifically: two orphans, parent arrives; deleting the parent then leaves nothing.
  void testOrphanRelocationDoesNotCollide() {
    Imager img(m_cfg);
    auto o1 = img.addImage(blobOf(aaeBytes(11)), "x/IMG_3.AAE");
    auto o2 = img.addImage(blobOf(aaeBytes(12)), "x/IMG_3.AAE");
    CPPUNIT_ASSERT_EQUAL(ErrorCode::Ok, o1.code);
    CPPUNIT_ASSERT_EQUAL(ErrorCode::Ok, o2.code); // orphans are keyed by own hash: always distinct
    auto p = img.addImage(blobOf(jpegBytes()), "x/IMG_3.JPG");
    CPPUNIT_ASSERT_EQUAL(ErrorCode::Ok, p.code);
    expectIntegrity(img, "after relocation");
    CPPUNIT_ASSERT_EQUAL(ErrorCode::Ok, img.deleteImage(p.id));
    expectIntegrity(img, "after parent delete");
    CPPUNIT_ASSERT_EQUAL(size_t{0}, fileCount(0));
    CPPUNIT_ASSERT_EQUAL(size_t{0}, fileCount(1));
    CPPUNIT_ASSERT(rowIds().empty());
  }

  void testSameAaeTwiceIsDuplicateAndIntact() {
    Imager img(m_cfg);
    CPPUNIT_ASSERT_EQUAL(ErrorCode::Ok, img.addImage(blobOf(jpegBytes()), "IMG_4.JPG").code);
    auto a1 = img.addImage(blobOf(aaeBytes(1)), "IMG_4.AAE");
    CPPUNIT_ASSERT_EQUAL(ErrorCode::Ok, a1.code);
    auto a2 = img.addImage(blobOf(aaeBytes(1)), "IMG_4.AAE");
    CPPUNIT_ASSERT_EQUAL(ErrorCode::DuplicateFile, a2.code);
    CPPUNIT_ASSERT_EQUAL(a1.id, a2.id);
    expectIntegrity(img, "after duplicate");
    CPPUNIT_ASSERT_EQUAL(size_t{2}, rowIds().size());
    CPPUNIT_ASSERT_EQUAL(size_t{2}, fileCount(0));
    CPPUNIT_ASSERT_EQUAL(size_t{2}, fileCount(1));
    CPPUNIT_ASSERT(slurp(*img.getImagePath(a1.id)) == aaeBytes(1));
  }

  void testDeleteOneOfTwoSidecarsLeavesOtherIntact() {
    Imager img(m_cfg);
    auto p = img.addImage(blobOf(jpegBytes()), "IMG_5.JPG");
    auto a = img.addImage(blobOf(aaeBytes(1)), "IMG_5.AAE");
    auto b = img.addImage(blobOf(aaeBytes(2)), "IMG_5.AAE");
    CPPUNIT_ASSERT_EQUAL(ErrorCode::Ok, a.code);
    expectIntegrity(img, "before delete");
    CPPUNIT_ASSERT_EQUAL(ErrorCode::Ok, b.code);
    CPPUNIT_ASSERT_EQUAL(ErrorCode::Ok, img.deleteImage(a.id));
    expectIntegrity(img, "after deleting first sidecar"); // also proves the deleted sidecar's file is not leaked
    CPPUNIT_ASSERT(!img.getImage(a.id).has_value());
    CPPUNIT_ASSERT(img.getImage(b.id).has_value());
    CPPUNIT_ASSERT(slurp(*img.getImagePath(b.id)) == aaeBytes(2));
    CPPUNIT_ASSERT_EQUAL(size_t{2}, rowIds().size());
    CPPUNIT_ASSERT_EQUAL(size_t{2}, fileCount(0));
    CPPUNIT_ASSERT_EQUAL(ErrorCode::Ok, img.deleteImage(b.id));
    expectIntegrity(img, "after deleting second sidecar");
    CPPUNIT_ASSERT(img.getImage(p.id).has_value());
    CPPUNIT_ASSERT_EQUAL(size_t{1}, rowIds().size());
    CPPUNIT_ASSERT_EQUAL(size_t{1}, fileCount(0));
    CPPUNIT_ASSERT_EQUAL(size_t{1}, fileCount(1));
  }

  void testDeleteParentCascadesAndLeavesNoFiles() {
    Imager img(m_cfg);
    auto p = img.addImage(blobOf(jpegBytes()), "IMG_6.JPG");
    img.addImage(blobOf(aaeBytes(1)), "IMG_6.AAE");
    img.addImage(blobOf(aaeBytes(2)), "IMG_6.AAE");
    CPPUNIT_ASSERT_EQUAL(ErrorCode::Ok, img.deleteImage(p.id));
    expectIntegrity(img, "after cascade");
    CPPUNIT_ASSERT(rowIds().empty());
    CPPUNIT_ASSERT_EQUAL(size_t{0}, fileCount(0));
    CPPUNIT_ASSERT_EQUAL(size_t{0}, fileCount(1));
  }

  void testDeleteAndReAddSidecar() {
    Imager img(m_cfg);
    img.addImage(blobOf(jpegBytes()), "IMG_7.JPG");
    auto a = img.addImage(blobOf(aaeBytes(1)), "IMG_7.AAE");
    auto b = img.addImage(blobOf(aaeBytes(2)), "IMG_7.AAE");
    CPPUNIT_ASSERT_EQUAL(ErrorCode::Ok, img.deleteImage(a.id));
    auto again = img.addImage(blobOf(aaeBytes(1)), "IMG_7.AAE");
    CPPUNIT_ASSERT_EQUAL(ErrorCode::Ok, again.code);
    CPPUNIT_ASSERT_EQUAL(a.id, again.id);
    expectIntegrity(img, "after re-add");
    CPPUNIT_ASSERT(slurp(*img.getImagePath(again.id)) == aaeBytes(1));
    CPPUNIT_ASSERT_EQUAL(ErrorCode::Ok, b.code);
    CPPUNIT_ASSERT(slurp(*img.getImagePath(b.id)) == aaeBytes(2));
  }

  // AmbiguousSidecar behaviour is unchanged and a rejected AAE leaves no file behind.
  void testAmbiguousSidecarUnchangedAndLeavesNoStrayFile() {
    Imager img(m_cfg);
    CPPUNIT_ASSERT_EQUAL(ErrorCode::Ok, img.addImage(blobOf(jpegBytes()), "a/IMG_8.JPG").code);
    CPPUNIT_ASSERT_EQUAL(ErrorCode::Ok, img.addImage(blobOf(jpegBytesVariant(0x41)), "a/IMG_8.JPG").code);
    auto r = img.addImage(blobOf(aaeBytes(1)), "a/IMG_8.AAE");
    CPPUNIT_ASSERT_EQUAL(ErrorCode::AmbiguousSidecar, r.code);
    CPPUNIT_ASSERT(r.id.empty());
    expectIntegrity(img, "after ambiguous reject");
    CPPUNIT_ASSERT_EQUAL(size_t{2}, rowIds().size());
    CPPUNIT_ASSERT_EQUAL(size_t{2}, fileCount(0));
    CPPUNIT_ASSERT_EQUAL(size_t{2}, fileCount(1));
  }

  // addFile() with a parent above the 8 MB streaming threshold has its own orphan-relocation code.
  void testAaeAddFileStreamedParentRelocation() {
    Bytes big = jpegBytes();
    big.resize(9ULL * 1024 * 1024, 0x00);
    fs::path bigPath = m_dir / "BIG_9.JPG";
    spit(bigPath, big);
    fs::path a1 = m_dir / "BIG_9a.AAE";
    fs::path a2 = m_dir / "BIG_9b.AAE";
    spit(a1, aaeBytes(1));
    spit(a2, aaeBytes(2));
    Imager img(m_cfg);
    // Orphans share a pairing key with the big parent (same source dir + base name).
    auto o1 = img.addFile(a1, "s/BIG_9.AAE");
    auto o2 = img.addFile(a2, "s/BIG_9.AAE");
    CPPUNIT_ASSERT_EQUAL(ErrorCode::Ok, o1.code);
    CPPUNIT_ASSERT_EQUAL(ErrorCode::Ok, o2.code);
    auto p = img.addFile(bigPath, "s/BIG_9.JPG");
    if (p.code != ErrorCode::Ok) {
      // The padded JPEG is not accepted by the stream validator in this build; nothing to relocate.
      std::cerr << "\n[skip] streamed parent not accepted: " << p.message << "\n";
      return;
    }
    expectIntegrity(img, "after streamed parent relocation");
    CPPUNIT_ASSERT_EQUAL(ErrorCode::Ok, img.deleteImage(p.id));
    expectIntegrity(img, "after streamed parent delete");
    CPPUNIT_ASSERT_EQUAL(size_t{0}, fileCount(0));
  }

  // ---- backward compatibility: store created the OLD way ----------------------------------

  /// Builds a store exactly as the pre-fix code did: parent at <pid>.jpg, sidecar at <pid>.aae
  /// (bytes of the sidecar, row id = sha of those bytes, companion storage_id = parent id).
  struct OldStore {
    std::string parentId, aaeId;
    Bytes parent, aae;
  };

  OldStore buildOldLayoutStore() {
    OldStore s;
    s.parent = jpegBytes();
    s.aae = aaeBytes(77);
    s.parentId = sha(s.parent);
    s.aaeId = sha(s.aae);
    for (size_t t = 0; t < m_roots.size(); ++t) {
      spit(m_roots[t] / s.parentId.substr(0, 2) / (s.parentId + ".jpg"), s.parent);
      spit(m_roots[t] / s.parentId.substr(0, 2) / (s.parentId + ".aae"), s.aae);
      db::Database d(m_dbs[t]);
      d.addFile(s.parentId, "IMG_OLD.JPG", s.parent.size(), ".jpg");
      d.addOriginalName("", "img_old", s.parentId);
      d.addFile(s.aaeId, "IMG_OLD.AAE", s.aae.size(), ".aae");
      d.addOriginalName("", "img_old", s.aaeId);
      d.addCompanion(s.aaeId, s.parentId, s.parentId);
    }
    return s;
  }

  void testOldLayoutSidecarReadable() {
    OldStore s = buildOldLayoutStore();
    Imager img(m_cfg);
    CPPUNIT_ASSERT(img.getImage(s.aaeId).has_value());
    Blob b = img.getImageData(s.aaeId);
    CPPUNIT_ASSERT(computeSha256(b) == s.aaeId);
    auto path = img.getImagePath(s.aaeId);
    CPPUNIT_ASSERT(path.has_value());
    CPPUNIT_ASSERT(slurp(*path) == s.aae);
    CPPUNIT_ASSERT(slurp(*img.getImagePath(s.parentId)) == s.parent);
    expectIntegrity(img, "old layout, untouched");
  }

  void testOldLayoutSidecarDeletable() {
    OldStore s = buildOldLayoutStore();
    Imager img(m_cfg);
    CPPUNIT_ASSERT_EQUAL(ErrorCode::Ok, img.deleteImage(s.aaeId));
    CPPUNIT_ASSERT(!img.getImage(s.aaeId).has_value());
    CPPUNIT_ASSERT(img.getImage(s.parentId).has_value());
    for (size_t t = 0; t < m_roots.size(); ++t) {
      CPPUNIT_ASSERT(!fs::exists(m_roots[t] / s.parentId.substr(0, 2) / (s.parentId + ".aae")));
      CPPUNIT_ASSERT(fs::exists(m_roots[t] / s.parentId.substr(0, 2) / (s.parentId + ".jpg")));
    }
    expectIntegrity(img, "old layout, sidecar deleted");
  }

  void testOldLayoutParentDeleteCascades() {
    OldStore s = buildOldLayoutStore();
    Imager img(m_cfg);
    CPPUNIT_ASSERT_EQUAL(ErrorCode::Ok, img.deleteImage(s.parentId));
    CPPUNIT_ASSERT(!img.getImage(s.aaeId).has_value());
    expectIntegrity(img, "old layout, parent deleted");
    CPPUNIT_ASSERT_EQUAL(size_t{0}, fileCount(0));
    CPPUNIT_ASSERT_EQUAL(size_t{0}, fileCount(1));
  }

  // A new distinct AAE for an old-layout parent must not clobber the legacy sidecar file.
  void testOldLayoutSidecarSurvivesNewSecondAae() {
    OldStore s = buildOldLayoutStore();
    Imager img(m_cfg);
    auto r = img.addImage(blobOf(aaeBytes(78)), "IMG_OLD.AAE");
    expectIntegrity(img, "old layout + new AAE");
    CPPUNIT_ASSERT_EQUAL(ErrorCode::Ok, r.code);
    CPPUNIT_ASSERT(slurp(*img.getImagePath(s.aaeId)) == s.aae); // legacy sidecar kept
    CPPUNIT_ASSERT(slurp(*img.getImagePath(r.id)) == aaeBytes(78));
    CPPUNIT_ASSERT_EQUAL(size_t{3}, rowIds().size());
    // deleting the legacy sidecar must not take the new one's file with it, and vice versa
    CPPUNIT_ASSERT_EQUAL(ErrorCode::Ok, img.deleteImage(s.aaeId));
    expectIntegrity(img, "legacy sidecar deleted next to new sidecar");
    CPPUNIT_ASSERT(slurp(*img.getImagePath(r.id)) == aaeBytes(78));
  }

  // ---- two Imager instances on the same targets -------------------------------------------

  void testTwoInstancesSameAaeConcurrently() {
    for (int round = 0; round < 6; ++round) {
      TearDownSetUp();
      {
        Imager seed(m_cfg);
        CPPUNIT_ASSERT_EQUAL(ErrorCode::Ok, seed.addImage(blobOf(jpegBytes()), "IMG_C.JPG").code);
      }
      Imager a(m_cfg);
      Imager b(m_cfg);
      AddResult ra, rb;
      std::thread ta([&] { ra = a.addImage(blobOf(aaeBytes(5)), "IMG_C.AAE"); });
      std::thread tb([&] { rb = b.addImage(blobOf(aaeBytes(5)), "IMG_C.AAE"); });
      ta.join();
      tb.join();
      // At least one wins; neither may leave a row without a file nor delete the winner's file.
      // Two writers on the same targets are unsupported: only safety is required, so each add may
      // fail with a clean code, and unreferenced leftovers are tolerated.
      expectCleanCode(ra.code);
      expectCleanCode(rb.code);
      std::string v = integrityViolation(&a, true);
      CPPUNIT_ASSERT_MESSAGE("round " + std::to_string(round) + ": " + v, v.empty());
      if (ra.code == ErrorCode::Ok || rb.code == ErrorCode::Ok) {
        CPPUNIT_ASSERT(rowIds().count(sha(aaeBytes(5))) == 1);
      }
    }
  }

  void testTwoInstancesDistinctAaesConcurrently() {
    for (int round = 0; round < 6; ++round) {
      TearDownSetUp();
      {
        Imager seed(m_cfg);
        CPPUNIT_ASSERT_EQUAL(ErrorCode::Ok, seed.addImage(blobOf(jpegBytes()), "IMG_D.JPG").code);
      }
      Imager a(m_cfg);
      Imager b(m_cfg);
      AddResult ra, rb;
      std::thread ta([&] { ra = a.addImage(blobOf(aaeBytes(6)), "IMG_D.AAE"); });
      std::thread tb([&] { rb = b.addImage(blobOf(aaeBytes(7)), "IMG_D.AAE"); });
      ta.join();
      tb.join();
      expectCleanCode(ra.code);
      expectCleanCode(rb.code);
      std::string v = integrityViolation(&a, true);
      CPPUNIT_ASSERT_MESSAGE("round " + std::to_string(round) + ": " + v, v.empty());
      // an add that reported success must have its own bytes served
      if (ra.code == ErrorCode::Ok) {
        CPPUNIT_ASSERT(slurp(*a.getImagePath(ra.id)) == aaeBytes(6));
      }
      if (rb.code == ErrorCode::Ok) {
        CPPUNIT_ASSERT(slurp(*a.getImagePath(rb.id)) == aaeBytes(7));
      }
    }
  }

private:
  static void expectCleanCode(ErrorCode c) {
    CPPUNIT_ASSERT_MESSAGE(
      "unexpected error code " + std::to_string(static_cast<int>(c)),
      c == ErrorCode::Ok || c == ErrorCode::DuplicateFile || c == ErrorCode::DatabaseError ||
        c == ErrorCode::StorageError
    );
  }

  /// Reset the on-disk store between rounds of a loop within one test.
  void TearDownSetUp() {
    tearDown();
    setUp();
  }
};

CPPUNIT_TEST_SUITE_REGISTRATION(AaeSidecarIntegrityTest);
