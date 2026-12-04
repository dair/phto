// auth_media_url_tests — UserStore::credentialTag, the account-state half of a signed media URL
// (plan 0023 §6; plan 0027 §7 "Media lifetime"): 16 lowercase hex characters, absent user = nullopt, changes whenever
// the stored password record changes (password change, same password re-salted, delete + recreate), unaffected by
// everything else (enable/disable, promote, rename), and never contains the hash itself.

#include <auth/PasswordHash.h>
#include <auth/UserStore.h>
#include <auth/types/User.h>
#include <cppunit/TestFixture.h>
#include <cppunit/extensions/HelperMacros.h>
#include <cppunit/extensions/TestFactoryRegistry.h>

#include <algorithm>
#include <filesystem>
#include <memory>
#include <set>
#include <string>

using auth::hashPassword;
using auth::PasswordRecord;
using auth::UserStore;

class MediaUrlCredentialTagTest: public CppUnit::TestFixture {
  CPPUNIT_TEST_SUITE(MediaUrlCredentialTagTest);
  CPPUNIT_TEST(testTagIsSixteenLowercaseHexCharacters);
  CPPUNIT_TEST(testAbsentUserHasNoTag);
  CPPUNIT_TEST(testTagIsStableAcrossCalls);
  CPPUNIT_TEST(testSetPasswordChangesTheTag);
  CPPUNIT_TEST(testSettingTheSamePasswordAgainChangesTheTag);
  CPPUNIT_TEST(testUpdateWithPasswordChangesTheTag);
  CPPUNIT_TEST(testOtherUpdatesLeaveTheTagAndGenerationAlone);
  CPPUNIT_TEST(testDeleteAndRecreateWithTheSamePasswordChangesTheTag);
  CPPUNIT_TEST(testUsersDiffer);
  CPPUNIT_TEST(testTagDoesNotRevealTheHash);
  CPPUNIT_TEST_SUITE_END();

public:
  void setUp() override {
    m_dbPath = std::filesystem::temp_directory_path() / "auth_media_url_credential_tag_test.db";
    std::filesystem::remove(m_dbPath);
    m_store = std::make_unique<UserStore>(m_dbPath);
  }

  void tearDown() override {
    m_store.reset();
    std::filesystem::remove(m_dbPath);
  }

  static PasswordRecord pw(const std::string& password) {
    return hashPassword(password, 1000);
  }

  void add(const std::string& login, const std::string& password = "secret-pw", bool admin = false) {
    m_store->create(login, "Name " + login, pw(password), admin);
  }

  std::string tag(const std::string& login) {
    const auto t = m_store->credentialTag(login);
    CPPUNIT_ASSERT_MESSAGE("no tag for " + login, t.has_value());
    return *t;
  }

  void testTagIsSixteenLowercaseHexCharacters() {
    add("alice");
    const std::string t = tag("alice");
    CPPUNIT_ASSERT_EQUAL(size_t{16}, t.size());
    CPPUNIT_ASSERT(std::ranges::all_of(t, [](char c) { return (c >= '0' && c <= '9') || (c >= 'a' && c <= 'f'); }));
  }

  void testAbsentUserHasNoTag() {
    CPPUNIT_ASSERT(!m_store->credentialTag("nobody").has_value());
    add("alice");
    m_store->removeGuarded("alice");
    CPPUNIT_ASSERT(!m_store->credentialTag("alice").has_value());
  }

  void testTagIsStableAcrossCalls() {
    add("alice");
    CPPUNIT_ASSERT_EQUAL(tag("alice"), tag("alice"));
    m_store.reset();
    m_store = std::make_unique<UserStore>(m_dbPath); // reopening the database changes nothing
    CPPUNIT_ASSERT_EQUAL(tag("alice"), tag("alice"));
  }

  void testSetPasswordChangesTheTag() {
    add("alice", "first-pw");
    const std::string before = tag("alice");
    m_store->setPassword("alice", pw("second-pw"));
    CPPUNIT_ASSERT(tag("alice") != before);
  }

  void testSettingTheSamePasswordAgainChangesTheTag() {
    // a fresh salt makes a new record even for an unchanged password: URLs die on every password write
    add("alice", "same-pw");
    const std::string before = tag("alice");
    m_store->setPassword("alice", pw("same-pw"));
    CPPUNIT_ASSERT(tag("alice") != before);
  }

  void testUpdateWithPasswordChangesTheTag() {
    add("alice", "first-pw");
    const std::string before = tag("alice");
    auth::UserUpdate u;
    u.password = pw("other-pw");
    m_store->update("alice", u);
    CPPUNIT_ASSERT(tag("alice") != before);
  }

  void testOtherUpdatesLeaveTheTagAndGenerationAlone() {
    add("alice", "pw-alice", true);
    add("bob", "pw-bob", true); // keeps the last-admin guard out of the way
    const std::string before = tag("alice");
    const auto created = m_store->get("alice")->createdAt;
    auth::UserUpdate u;
    u.enabled = false;
    m_store->update("alice", u);
    u = {};
    u.enabled = true;
    m_store->update("alice", u);
    u = {};
    u.isAdmin = false;
    u.fullName = "Renamed";
    m_store->update("alice", u);
    CPPUNIT_ASSERT_EQUAL(before, tag("alice"));
    CPPUNIT_ASSERT_EQUAL(created, m_store->get("alice")->createdAt);
  }

  void testDeleteAndRecreateWithTheSamePasswordChangesTheTag() {
    add("alice", "pw-alice");
    add("bob", "pw-bob", true);
    const std::string before = tag("alice");
    m_store->removeGuarded("alice");
    add("alice", "pw-alice");
    CPPUNIT_ASSERT(tag("alice") != before);
  }

  void testUsersDiffer() {
    std::set<std::string> tags;
    for (const std::string login : {"a", "b", "c", "d", "e", "f"}) {
      add(login, "pw-" + login);
      tags.insert(tag(login));
    }
    CPPUNIT_ASSERT_EQUAL(size_t{6}, tags.size());
    add("g", "pw-a");
    CPPUNIT_ASSERT_MESSAGE("same password, different salt", tags.insert(tag("g")).second);
  }

  void testTagDoesNotRevealTheHash() {
    add("alice");
    const auto rec = m_store->getPassword("alice");
    const std::string t = tag("alice");
    static constexpr char HEX[] = "0123456789abcdef";
    std::string hashHex;
    for (const uint8_t byte : rec->hash) {
      hashHex += HEX[byte >> 4];
      hashHex += HEX[byte & 0xF];
    }
    CPPUNIT_ASSERT(hashHex.find(t) == std::string::npos);
    CPPUNIT_ASSERT(hashHex.substr(0, 16) != t);
  }

private:
  std::filesystem::path m_dbPath;
  std::unique_ptr<UserStore> m_store;
};

CPPUNIT_TEST_SUITE_REGISTRATION(MediaUrlCredentialTagTest);
