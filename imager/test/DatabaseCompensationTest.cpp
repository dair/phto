#include <config/Config.h>
#include <coro/ThreadPool.h>
#include <cppunit/TestFixture.h>
#include <cppunit/extensions/HelperMacros.h>
#include <database/DatabaseException.h>
#include <imager/MultiDatabase.h>
#include <metrics/Metrics.h>
#include <sqlite3.h>

#include <chrono>
#include <filesystem>
#include <memory>
#include <stdexcept>
#include <string>
#include <vector>

namespace {

// External connections ensure faults and observations bypass MultiDatabase's
// primary-only reads. SQL strings here are fixed test scripts, not user input.
class Connection {
public:
  explicit Connection(const std::filesystem::path& path) {
    if (sqlite3_open(path.c_str(), &m_db) != SQLITE_OK) {
      const std::string error = sqlite3_errmsg(m_db);
      sqlite3_close(m_db);
      throw std::runtime_error(error);
    }
    sqlite3_busy_timeout(m_db, 5000);
  }

  ~Connection() {
    sqlite3_close(m_db);
  }

  Connection(const Connection&) = delete;
  Connection& operator=(const Connection&) = delete;

  void exec(const std::string& sql) {
    char* error = nullptr;
    if (sqlite3_exec(m_db, sql.c_str(), nullptr, nullptr, &error) != SQLITE_OK) {
      const std::string message = error ? error : "sqlite error";
      sqlite3_free(error);
      throw std::runtime_error(message);
    }
  }

  std::vector<std::string> rows(const std::string& query) {
    sqlite3_stmt* raw = nullptr;
    if (sqlite3_prepare_v2(m_db, query.c_str(), -1, &raw, nullptr) != SQLITE_OK) {
      throw std::runtime_error(sqlite3_errmsg(m_db));
    }
    const std::unique_ptr<sqlite3_stmt, decltype(&sqlite3_finalize)> statement(raw, sqlite3_finalize);
    std::vector<std::string> result;
    int status;
    while ((status = sqlite3_step(raw)) == SQLITE_ROW) {
      std::string row;
      for (int c = 0; c < sqlite3_column_count(raw); ++c) {
        if (sqlite3_column_type(raw, c) == SQLITE_NULL) {
          row += "N;";
        } else {
          const auto* text = sqlite3_column_text(raw, c);
          const int length = sqlite3_column_bytes(raw, c);
          row += std::to_string(length) + ":" + std::string(reinterpret_cast<const char*>(text), length) + ";";
        }
      }
      result.push_back(std::move(row));
    }
    if (status != SQLITE_DONE) {
      throw std::runtime_error(sqlite3_errmsg(m_db));
    }
    return result;
  }

private:
  sqlite3* m_db = nullptr;
};

} // namespace

class DatabaseCompensationTest: public CppUnit::TestFixture {
  CPPUNIT_TEST_SUITE(DatabaseCompensationTest);
  CPPUNIT_TEST(testInsertCompensationEveryTarget);
  CPPUNIT_TEST(testTagReplacementCompensation);
  CPPUNIT_TEST(testGlobalTagDeletionCompensation);
  CPPUNIT_TEST(testNameEditCompensation);
  CPPUNIT_TEST(testUnboundCleanupPreservesAdoptedTag);
  CPPUNIT_TEST_SUITE_END();

  std::filesystem::path m_base;
  std::vector<config::TargetConfig> m_targets;
  metrics::Metrics m_metrics;
  std::unique_ptr<coro::ThreadPool> m_pool;
  std::unique_ptr<imager::MultiDatabase> m_databases;

  std::vector<std::string> snapshot(size_t index) {
    Connection connection(m_targets.at(index).database);
    std::vector<std::string> result;
    for (const auto* table : {"file", "tag", "file_tag", "original_name", "file_companion"}) {
      auto rows = connection.rows(
        std::string("SELECT * FROM ") + table + (std::string(table) == "tag" ? " ORDER BY 1" : " ORDER BY 1,2")
      );
      result.push_back(table);
      result.insert(result.end(), rows.begin(), rows.end());
    }
    CPPUNIT_ASSERT(connection.rows("PRAGMA integrity_check") == std::vector<std::string>{"2:ok;"});
    CPPUNIT_ASSERT(connection.rows("PRAGMA foreign_key_check").empty());
    return result;
  }

  void assertParity(const std::vector<std::string>& expected) {
    for (size_t i = 0; i < m_targets.size(); ++i) {
      CPPUNIT_ASSERT_MESSAGE("target " + std::to_string(i) + " changed unexpectedly", snapshot(i) == expected);
    }
  }

  void fault(size_t index, const std::string& mutation) {
    Connection connection(m_targets.at(index).database);
    connection.exec(
      "CREATE TRIGGER injected_failure BEFORE " + mutation +
      " BEGIN SELECT RAISE(ABORT,'injected compensation failure'); END"
    );
  }

  void removeFault(size_t index) {
    Connection connection(m_targets.at(index).database);
    connection.exec("DROP TRIGGER injected_failure");
  }

public:
  void setUp() override {
    m_base = std::filesystem::temp_directory_path() /
             ("imager_compensation_" + std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));
    std::filesystem::create_directories(m_base);
    for (size_t i = 0; i < 3; ++i) {
      m_targets.push_back({m_base / ("root" + std::to_string(i)), m_base / ("db" + std::to_string(i))});
    }
    m_pool = std::make_unique<coro::ThreadPool>(4, &m_metrics);
    m_databases = std::make_unique<imager::MultiDatabase>(m_targets, *m_pool, m_metrics);
  }

  void tearDown() override {
    m_databases.reset();
    m_pool.reset();
    m_targets.clear();
    std::filesystem::remove_all(m_base);
  }

  void testInsertCompensationEveryTarget() {
    const auto baseline = snapshot(0);
    for (size_t target = 0; target < m_targets.size(); ++target) {
      fault(target, "INSERT ON file");
      CPPUNIT_ASSERT_THROW(m_databases->addFile(std::string(64, 'a'), "photo.jpg", 123, ".jpg"), db::DatabaseException);
      assertParity(baseline);
      removeFault(target);
    }
    m_databases->addFile(std::string(64, 'a'), "photo.jpg", 123, ".jpg");
    CPPUNIT_ASSERT_EQUAL(uint64_t(1), m_databases->fileCount());
    assertParity(snapshot(0));
  }

  void testTagReplacementCompensation() {
    const std::string id(64, 'b');
    m_databases->addFile(id, "photo.jpg", 123, ".jpg");
    m_databases->setTagsForFile(id, {"old"});
    const std::string otherId(64, 'a');
    m_databases->addFile(otherId, "other.jpg", 456, ".jpg");
    m_databases->setTagsForFile(otherId, {"already-bound"});
    const auto baseline = snapshot(0);
    fault(1, "INSERT ON file_tag WHEN NEW.tag_name='new'");
    CPPUNIT_ASSERT_THROW(m_databases->setTagsForFile(id, {"new", "new", "already-bound"}), db::DatabaseException);
    assertParity(baseline);
    removeFault(1);
    m_databases->setTagsForFile(id, {"new"});
    CPPUNIT_ASSERT(m_databases->getTagsForFile(id) == std::vector<std::string>{"new"});
    assertParity(snapshot(0));
  }

  void testGlobalTagDeletionCompensation() {
    const std::string first(64, 'c'), second(64, 'd');
    m_databases->addFile(first, "first.jpg", 123, ".jpg");
    m_databases->addFile(second, "second.jpg", 456, ".jpg");
    m_databases->setTagsForFile(first, {"keep", "delete-me"});
    m_databases->setTagsForFile(second, {"delete-me"});
    const auto baseline = snapshot(0);
    fault(2, "DELETE ON tag WHEN OLD.name='delete-me'");
    CPPUNIT_ASSERT_THROW(m_databases->deleteTag("delete-me"), db::DatabaseException);
    assertParity(baseline);
    removeFault(2);
    m_databases->deleteTag("delete-me");
    CPPUNIT_ASSERT(m_databases->getTagsForFile(first) == std::vector<std::string>{"keep"});
    CPPUNIT_ASSERT(m_databases->getTagsForFile(second).empty());
    assertParity(snapshot(0));
  }

  void testNameEditCompensation() {
    const std::string id(64, 'e');
    m_databases->addFile(id, "before.jpg", 123, ".jpg");
    const auto baseline = snapshot(0);
    fault(1, "UPDATE ON file");
    CPPUNIT_ASSERT_THROW(m_databases->editFileName(id, "after.jpg"), db::DatabaseException);
    assertParity(baseline);
    removeFault(1);
    m_databases->editFileName(id, "after.jpg");
    CPPUNIT_ASSERT_EQUAL(std::string("after.jpg"), m_databases->getFile(id)->name);
    assertParity(snapshot(0));
  }

  void testUnboundCleanupPreservesAdoptedTag() {
    const std::string id(64, 'f');
    db::Database observer(m_targets[0].database);
    observer.addFile(id, "adopter.jpg", 123, ".jpg");
    observer.addTag("newly-created");
    // Simulate another operation adopting a tag before compensation cleans it.
    observer.bindTag(id, "newly-created");
    CPPUNIT_ASSERT(!observer.deleteTagIfUnbound("newly-created"));
    CPPUNIT_ASSERT(observer.getTagsForFile(id) == std::vector<std::string>{"newly-created"});
    observer.unbindTag(id, "newly-created");
    CPPUNIT_ASSERT(observer.deleteTagIfUnbound("newly-created"));
    CPPUNIT_ASSERT(!observer.tagExists("newly-created"));
    CPPUNIT_ASSERT(!observer.deleteTagIfUnbound("newly-created"));
  }
};

CPPUNIT_TEST_SUITE_REGISTRATION(DatabaseCompensationTest);
