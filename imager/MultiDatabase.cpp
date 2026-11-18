#include "MultiDatabase.h"

#include <coro/BlockOn.h>
#include <coro/WhenAll.h>
#include <database/DatabaseException.h>
#include <metrics/Metrics.h>

namespace imager {

// ---------------------------------------------------------------------------
// Constructor / destructor
// ---------------------------------------------------------------------------

MultiDatabase::MultiDatabase(
  const std::vector<config::TargetConfig>& targets, coro::ThreadPool& pool, metrics::Metrics& metrics
)
  : m_pool(pool),
    m_metrics(metrics) {
  m_dbs.reserve(targets.size());
  for (const auto& t : targets) {
    m_dbs.push_back(std::make_unique<db::Database>(t.database, &metrics));
  }
}

MultiDatabase::~MultiDatabase() = default;

// ---------------------------------------------------------------------------
// Internal helpers
// ---------------------------------------------------------------------------

template<typename Op, typename Compensate>
void MultiDatabase::parallelWriteAll(Op&& op, Compensate&& compensate) {
  // Track per-DB success/failure.
  const size_t n = m_dbs.size();
  std::vector<std::exception_ptr> errors(n);
  std::vector<uint8_t> succeeded(n, 0); // uint8_t avoids vector<bool> proxy issues

  // Run all operations in parallel, catching per-DB exceptions.
  auto runAll = [&]() -> coro::Task<void> {
    std::vector<coro::Task<void>> tasks;
    tasks.reserve(n);
    for (size_t i = 0; i < n; ++i) {
      tasks.push_back(
        [](
          coro::ThreadPool& pool,
          db::Database& db,
          Op& op_,
          uint8_t& ok,
          std::exception_ptr& err,
          metrics::Metrics& metrics
        ) -> coro::Task<void> {
          co_await pool.schedule();
          try {
            metrics::Timer t(metrics.db_insert_single);
            op_(db);
            ok = 1;
          } catch (...) {
            err = std::current_exception();
          }
        }(m_pool, *m_dbs[i], op, succeeded[i], errors[i], m_metrics)
      );
    }
    co_await coro::whenAll(std::move(tasks));
  };
  coro::blockOn(m_pool, runAll());

  // Check for failures.
  std::exception_ptr firstError;
  for (auto& ep : errors) {
    if (ep && !firstError) {
      firstError = ep;
    }
  }

  if (!firstError) {
    return; // all succeeded
  }

  // Compensate succeeded DBs in parallel.
  auto compensateAll = [&]() -> coro::Task<void> {
    std::vector<coro::Task<void>> tasks;
    tasks.reserve(n);
    for (size_t i = 0; i < n; ++i) {
      if (!succeeded[i]) {
        continue; // 0 = not succeeded
      }
      tasks.push_back([](coro::ThreadPool& pool, db::Database& db, Compensate& comp_, size_t idx) -> coro::Task<void> {
        co_await pool.schedule();
        try {
          comp_(db, idx);
        } catch (...) { /* double fault: ignore */
        }
      }(m_pool, *m_dbs[i], compensate, i));
    }
    if (!tasks.empty()) {
      co_await coro::whenAll(std::move(tasks));
    }
  };
  coro::blockOn(m_pool, compensateAll());

  std::rethrow_exception(firstError);
}

template<typename Op>
void MultiDatabase::parallelWriteAll(Op&& op) {
  parallelWriteAll(
    std::forward<Op>(op), [](db::Database&, size_t) {
    } // no-op compensation
  );
}

// ---------------------------------------------------------------------------
// Write operations
// ---------------------------------------------------------------------------

void MultiDatabase::addFile(const std::string& id, const std::string& name, uint64_t size, const std::string& ext) {
  parallelWriteAll(
    [&](db::Database& db) { db.addFile(id, name, size, ext); },
    [&](db::Database& db, size_t) {
      try {
        db.deleteFile(id);
      } catch (...) {}
    }
  );
}

void MultiDatabase::deleteFile(const std::string& id) {
  // Deletion cascades beyond file/tags. Preserve each replica's pairing keys
  // and ownership, including children whose parent FK becomes NULL.
  struct Snapshot {
    db::File file;
    std::vector<std::string> tags;
    std::vector<std::pair<std::string, std::string>> names;
    std::optional<db::Database::CompanionInfo> companion;
    std::vector<db::Database::CompanionInfo> children;
  };

  std::vector<Snapshot> snapshots;
  snapshots.reserve(m_dbs.size());
  for (const auto& db : m_dbs) {
    auto file = db->getFile(id);
    if (!file) {
      throw db::DatabaseException(db::DatabaseErrorCode::NotFound, "File not found: " + id);
    }
    snapshots.push_back(
      {*file,
       db->getTagsForFile(id),
       db->getOriginalNamesForFile(id),
       db->getCompanion(id),
       db->getCompanionsForParent(id)}
    );
  }

  parallelWriteAll(
    [&](db::Database& db) { db.deleteFile(id); },
    [&](db::Database& db, size_t index) {
      const auto& state = snapshots[index];
      const auto& file = state.file;
      db.addFile(file.id, file.name, file.size, file.ext);
      for (const auto& tag : state.tags) {
        db.bindTag(id, tag);
      }
      for (const auto& [source, base] : state.names) {
        db.addOriginalName(source, base, id);
      }
      if (state.companion) {
        db.addCompanion(id, state.companion->parentId, state.companion->storageId);
      }
      for (const auto& child : state.children) {
        db.updateCompanionParent(child.fileId, id, child.storageId);
      }
    }
  );
}

void MultiDatabase::editFileName(const std::string& id, const std::string& newName) {
  // Capture original name for rollback.
  auto file = m_dbs[0]->getFile(id);
  if (!file) {
    throw db::DatabaseException(db::DatabaseErrorCode::NotFound, "File not found: " + id);
  }
  const std::string originalName = file->name;

  parallelWriteAll(
    [&](db::Database& db) { db.editFileName(id, newName); },
    [&](db::Database& db, size_t) {
      try {
        db.editFileName(id, originalName);
      } catch (...) {}
    }
  );
}

void MultiDatabase::addTag(const std::string& name) {
  parallelWriteAll(
    [&](db::Database& db) { db.addTag(name); },
    [&](db::Database& db, size_t) {
      try {
        db.deleteTag(name);
      } catch (...) {}
    }
  );
}

void MultiDatabase::deleteTag(const std::string& name) {
  // Capture all file bindings for rollback.
  std::vector<std::string> boundFiles;
  {
    auto files = m_dbs[0]->getFilesByTags({name});
    for (const auto& f : files) {
      boundFiles.push_back(f.id);
    }
  }

  parallelWriteAll(
    [&](db::Database& db) { db.deleteTag(name); },
    [&](db::Database& db, size_t) {
      try {
        db.addTag(name);
        for (const auto& fid : boundFiles) {
          try {
            db.bindTag(fid, name);
          } catch (...) {}
        }
      } catch (...) {}
    }
  );
}

void MultiDatabase::bindTag(const std::string& fileId, const std::string& tagName) {
  parallelWriteAll(
    [&](db::Database& db) { db.bindTag(fileId, tagName); },
    [&](db::Database& db, size_t) {
      try {
        db.unbindTag(fileId, tagName);
      } catch (...) {}
    }
  );
}

void MultiDatabase::unbindTag(const std::string& fileId, const std::string& tagName) {
  parallelWriteAll(
    [&](db::Database& db) { db.unbindTag(fileId, tagName); },
    [&](db::Database& db, size_t) {
      try {
        db.bindTag(fileId, tagName);
      } catch (...) {}
    }
  );
}

void MultiDatabase::setTagsForFile(const std::string& fileId, const std::vector<std::string>& tags) {
  // Capture prior tag set from the primary DB for rollback compensation.
  const std::vector<std::string> priorTags = m_dbs[0]->getTagsForFile(fileId);

  // setTagsForFile also creates missing global tags. Restoring only bindings
  // leaves those tags on successful replicas after another target fails.
  // Remember ownership per target so compensation preserves pre-existing tags.
  std::vector<std::vector<std::string>> createdTags(m_dbs.size());
  for (size_t i = 0; i < m_dbs.size(); ++i) {
    for (const auto& tag : tags) {
      if (!m_dbs[i]->tagExists(tag)) {
        createdTags[i].push_back(tag);
      }
    }
  }

  parallelWriteAll(
    [&](db::Database& db) { db.setTagsForFile(fileId, tags); },
    [&](db::Database& db, size_t index) {
      try {
        db.setTagsForFile(fileId, priorTags);
        for (const auto& tag : createdTags[index]) {
          // A concurrent caller may have adopted a newly-created tag; never
          // cascade-delete another item's binding during compensation.
          db.deleteTagIfUnbound(tag);
        }
      } catch (...) {}
    }
  );
}

// ---------------------------------------------------------------------------
// Original name operations
// ---------------------------------------------------------------------------

void MultiDatabase::addOriginalName(
  const std::string& sourceDir, const std::string& baseName, const std::string& fileId
) {
  parallelWriteAll([&](db::Database& db) { db.addOriginalName(sourceDir, baseName, fileId); });
}

std::vector<db::File> MultiDatabase::getFilesBySourceAndBaseName(
  const std::string& sourceDir, const std::string& baseName
) {
  return m_dbs[0]->getFilesBySourceAndBaseName(sourceDir, baseName);
}

// ---------------------------------------------------------------------------
// Companion (sidecar) operations
// ---------------------------------------------------------------------------

void MultiDatabase::addCompanion(
  const std::string& fileId, const std::optional<std::string>& parentId, const std::string& storageId
) {
  parallelWriteAll([&](db::Database& db) { db.addCompanion(fileId, parentId, storageId); });
}

std::optional<db::Database::CompanionInfo> MultiDatabase::getCompanion(const std::string& fileId) {
  return m_dbs[0]->getCompanion(fileId);
}

std::vector<db::Database::CompanionInfo> MultiDatabase::getOrphanCompanionsBySourceAndBaseName(
  const std::string& sourceDir, const std::string& baseName
) {
  return m_dbs[0]->getOrphanCompanionsBySourceAndBaseName(sourceDir, baseName);
}

void MultiDatabase::updateCompanionParent(
  const std::string& fileId, const std::string& parentId, const std::string& storageId
) {
  parallelWriteAll([&](db::Database& db) { db.updateCompanionParent(fileId, parentId, storageId); });
}

std::vector<db::Database::CompanionInfo> MultiDatabase::getCompanionsForParent(const std::string& parentId) {
  return m_dbs[0]->getCompanionsForParent(parentId);
}

uint64_t MultiDatabase::countCompanionsByStorageId(const std::string& storageId, const std::string& excludeFileId) {
  return m_dbs[0]->countCompanionsByStorageId(storageId, excludeFileId);
}

// ---------------------------------------------------------------------------
// Read operations (first DB only)
// ---------------------------------------------------------------------------

std::optional<db::File> MultiDatabase::getFile(const std::string& id) {
  return m_dbs[0]->getFile(id);
}

std::vector<db::File> MultiDatabase::getAllFiles(std::optional<db::Pagination> page) {
  return m_dbs[0]->getAllFiles(page);
}

bool MultiDatabase::fileExists(const std::string& id) {
  return m_dbs[0]->fileExists(id);
}

uint64_t MultiDatabase::fileCount() {
  return m_dbs[0]->fileCount();
}

std::vector<std::string> MultiDatabase::getAllTags(std::optional<db::Pagination> page) {
  return m_dbs[0]->getAllTags(page);
}

bool MultiDatabase::tagExists(const std::string& name) {
  return m_dbs[0]->tagExists(name);
}

uint64_t MultiDatabase::tagCount() {
  return m_dbs[0]->tagCount();
}

std::vector<std::string> MultiDatabase::getTagsForFile(const std::string& fileId, std::optional<db::Pagination> page) {
  return m_dbs[0]->getTagsForFile(fileId, page);
}

std::vector<db::File> MultiDatabase::getFilesByTags(
  const std::vector<std::string>& tagNames, std::optional<db::Pagination> page
) {
  return m_dbs[0]->getFilesByTags(tagNames, page);
}

std::vector<db::File> MultiDatabase::getUntaggedFiles(std::optional<db::Pagination> page) {
  return m_dbs[0]->getUntaggedFiles(page);
}

} // namespace imager
