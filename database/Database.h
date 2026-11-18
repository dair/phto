#pragma once

#include <database/File.h>
#include <database/Pagination.h>

#include <cstdint>
#include <filesystem>
#include <memory>
#include <optional>
#include <string>
#include <utility>
#include <vector>

namespace metrics {

class Metrics;

} // namespace metrics

namespace db {

// ---------------------------------------------------------------------------
// Database
// ---------------------------------------------------------------------------

class Database {
public:
  /// Open or create the database at @p dbPath.
  /// - If the path does not exist a new database is created and the schema
  ///   is initialised; throws DatabaseErrorCode::CreationFailed on failure.
  /// - If the path exists it is opened for read-write access; throws
  ///   DatabaseErrorCode::OpenFailed on failure.
  /// @p metrics optional — if non-null, read/write durations are recorded.
  explicit Database(const std::filesystem::path& dbPath, metrics::Metrics* metrics = nullptr);
  ~Database();

  Database(const Database&) = delete;
  Database& operator=(const Database&) = delete;
  Database(Database&&) noexcept;
  Database& operator=(Database&&) noexcept;

  // ---- File operations ------------------------------------------------

  /// Insert a new file record.  Throws ConstraintViolation if id exists.
  void addFile(const std::string& id, const std::string& name, uint64_t size, const std::string& ext);

  /// Remove a file and all its tag bindings.  Throws NotFound if absent.
  void deleteFile(const std::string& id);

  /// Rename a file.  Throws NotFound if the file does not exist.
  void editFileName(const std::string& id, const std::string& newName);

  /// Fetch a single file by id; returns nullopt when not found.
  std::optional<File> getFile(const std::string& id);

  /// Return all files, optionally paginated.
  std::vector<File> getAllFiles(std::optional<Pagination> page = std::nullopt);

  /// Check whether a file with this id exists.
  bool fileExists(const std::string& id);

  /// Return total number of files stored.
  uint64_t fileCount();

  // ---- Original name tracking -----------------------------------------

  /// Record that file @p fileId was originally at (@p sourceDir, @p baseName).
  /// All files (not just sidecars) are recorded here for efficient parent lookup.
  void addOriginalName(const std::string& sourceDir, const std::string& baseName, const std::string& fileId);

  /// Pairing keys owned by a file, used to restore deletion compensation.
  std::vector<std::pair<std::string, std::string>> getOriginalNamesForFile(const std::string& fileId);

  /// Find all files with a given (@p sourceDir, @p baseName) pairing key.
  /// Used to find parent candidates for a sidecar.
  std::vector<File> getFilesBySourceAndBaseName(const std::string& sourceDir, const std::string& baseName);

  // ---- Companion (sidecar) tracking ------------------------------------

  struct CompanionInfo {
    std::string fileId;
    std::optional<std::string> parentId; ///< nullopt if orphan
    std::string storageId;
  };

  /// Record a sidecar relationship. @p parentId may be nullopt for orphans.
  void addCompanion(
    const std::string& fileId, const std::optional<std::string>& parentId, const std::string& storageId
  );

  /// Get the companion record for a sidecar file. Returns nullopt for normal files.
  std::optional<CompanionInfo> getCompanion(const std::string& fileId);

  /// Find orphan sidecars matching a (@p sourceDir, @p baseName) pairing key.
  /// Used when a parent arrives and needs to resolve its orphan sidecars.
  std::vector<CompanionInfo> getOrphanCompanionsBySourceAndBaseName(
    const std::string& sourceDir, const std::string& baseName
  );

  /// Update a companion's parent and storage ID (used during orphan resolution).
  void updateCompanionParent(const std::string& fileId, const std::string& parentId, const std::string& storageId);

  /// Get all companions of a parent file.
  std::vector<CompanionInfo> getCompanionsForParent(const std::string& parentId);

  /// Number of companion rows other than @p excludeFileId that use @p storageId.
  /// Non-zero means the stored file is shared and must not be removed.
  uint64_t countCompanionsByStorageId(const std::string& storageId, const std::string& excludeFileId);

  // ---- Tag operations -------------------------------------------------

  /// Create a new tag.  Throws ConstraintViolation if name exists.
  void addTag(const std::string& name);

  /// Delete a tag and all its bindings.  Throws NotFound if absent.
  void deleteTag(const std::string& name);

  /// Delete only if the tag has no bindings, atomically; return whether deleted.
  /// Used by compensation so a newly adopted tag cannot lose its bindings.
  bool deleteTagIfUnbound(const std::string& name);

  /// Return all tags, optionally paginated.
  std::vector<std::string> getAllTags(std::optional<Pagination> page = std::nullopt);

  /// Check whether a tag with this name exists.
  bool tagExists(const std::string& name);

  /// Return total number of tags stored.
  uint64_t tagCount();

  // ---- Association operations -----------------------------------------

  /// Associate @p tagName with @p fileId.
  /// Throws ConstraintViolation if already bound or if either entity is missing.
  void bindTag(const std::string& fileId, const std::string& tagName);

  /// Remove the association between @p tagName and @p fileId.
  /// Throws NotFound if the binding does not exist.
  void unbindTag(const std::string& fileId, const std::string& tagName);

  /// Return all tags associated with @p fileId, optionally paginated.
  std::vector<std::string> getTagsForFile(const std::string& fileId, std::optional<Pagination> page = std::nullopt);

  /// Return all files that carry every tag in @p tagNames (AND semantics),
  /// optionally paginated.
  std::vector<File> getFilesByTags(
    const std::vector<std::string>& tagNames, std::optional<Pagination> page = std::nullopt
  );

  /// Return all files that have no tags, optionally paginated.
  std::vector<File> getUntaggedFiles(std::optional<Pagination> page = std::nullopt);

  /// Atomically replace all tag bindings for @p fileId with @p tags.
  /// Auto-creates any missing tags. Deduplicates input. All changes occur in
  /// a single SQLite transaction; throws QueryFailed on failure.
  void setTagsForFile(const std::string& fileId, const std::vector<std::string>& tags);

private:
  struct Impl;
  std::unique_ptr<Impl> m_impl;
};

} // namespace db
