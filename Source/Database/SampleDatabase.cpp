#include "SampleDatabase.h"
#include <sqlite3.h>
#include <algorithm>
#include <cmath>

namespace castingcouch
{

SampleDatabase::SampleDatabase() = default;

SampleDatabase::~SampleDatabase()
{
    close();
}

bool SampleDatabase::open(const juce::File& dbFile)
{
    const juce::ScopedLock sl(dbLock);
    close();

    dbFile.getParentDirectory().createDirectory();

    int flags = SQLITE_OPEN_READWRITE | SQLITE_OPEN_CREATE | SQLITE_OPEN_FULLMUTEX;
    if (sqlite3_open_v2(dbFile.getFullPathName().toUTF8(), &db, flags, nullptr) != SQLITE_OK)
    {
        db = nullptr;
        return false;
    }

    sqlite3_busy_timeout(db, 5000);
    return initializeSchema();
}

void SampleDatabase::close()
{
    const juce::ScopedLock sl(dbLock);
    if (db != nullptr)
    {
        sqlite3_close_v2(db);
        db = nullptr;
    }
}

bool SampleDatabase::initializeSchema()
{
    const char* schemaSql = R"SQL(
        PRAGMA journal_mode = WAL;
        PRAGMA synchronous = NORMAL;
        PRAGMA temp_store = MEMORY;
        PRAGMA mmap_size = 268435456;
        PRAGMA cache_size = -32000;

        CREATE TABLE IF NOT EXISTS samples (
            id INTEGER PRIMARY KEY AUTOINCREMENT,
            file_path TEXT UNIQUE NOT NULL,
            file_name TEXT NOT NULL,
            parent_folder TEXT NOT NULL,
            genre_folder TEXT NOT NULL DEFAULT '',
            root_pitch_class INTEGER,
            mode TEXT,
            bpm REAL,
            sample_type TEXT NOT NULL DEFAULT 'loop',
            metadata_source TEXT NOT NULL DEFAULT 'UNKNOWN',
            duration_sec REAL NOT NULL,
            sample_rate INTEGER NOT NULL,
            channels INTEGER NOT NULL,
            mtime INTEGER NOT NULL,
            file_size INTEGER NOT NULL DEFAULT 0
        );

        CREATE VIRTUAL TABLE IF NOT EXISTS sample_fts USING fts5(
            file_name,
            parent_folder,
            genre_folder,
            content='samples',
            content_rowid='id',
            tokenize='unicode61 remove_diacritics 2'
        );

        CREATE TRIGGER IF NOT EXISTS samples_ai AFTER INSERT ON samples BEGIN
            INSERT INTO sample_fts(rowid, file_name, parent_folder, genre_folder)
            VALUES (new.id, new.file_name, new.parent_folder, new.genre_folder);
        END;

        CREATE TRIGGER IF NOT EXISTS samples_ad AFTER DELETE ON samples BEGIN
            INSERT INTO sample_fts(sample_fts, rowid, file_name, parent_folder, genre_folder)
            VALUES ('delete', old.id, old.file_name, old.parent_folder, old.genre_folder);
        END;

        CREATE TRIGGER IF NOT EXISTS samples_au AFTER UPDATE ON samples BEGIN
            INSERT INTO sample_fts(sample_fts, rowid, file_name, parent_folder, genre_folder)
            VALUES ('delete', old.id, old.file_name, old.parent_folder, old.genre_folder);
            INSERT INTO sample_fts(rowid, file_name, parent_folder, genre_folder)
            VALUES (new.id, new.file_name, new.parent_folder, new.genre_folder);
        END;

        CREATE INDEX IF NOT EXISTS idx_samples_harmonic ON samples(root_pitch_class, mode);
        CREATE INDEX IF NOT EXISTS idx_samples_bpm ON samples(bpm);
        CREATE INDEX IF NOT EXISTS idx_samples_genre ON samples(genre_folder);
        CREATE INDEX IF NOT EXISTS idx_samples_type ON samples(sample_type);
    )SQL";

    char* errMsg = nullptr;
    int rc = sqlite3_exec(db, schemaSql, nullptr, nullptr, &errMsg);
    if (rc != SQLITE_OK)
    {
        if (errMsg != nullptr)
            sqlite3_free(errMsg);
        return false;
    }

    // Warm up FTS5 module and shadow table structures on DB open so typing has zero first-query lag
    sqlite3_exec(db, "SELECT rowid FROM sample_fts WHERE sample_fts MATCH 'a' LIMIT 1;", nullptr, nullptr, nullptr);

    return true;
}

std::unordered_map<std::string, std::pair<int64_t, int64_t>> SampleDatabase::getExistingFileMap()
{
    std::unordered_map<std::string, std::pair<int64_t, int64_t>> result;
    const juce::ScopedLock sl(dbLock);
    if (db == nullptr)
        return result;

    sqlite3_stmt* stmt = nullptr;
    const char* sql = "SELECT file_path, mtime, file_size FROM samples;";
    if (sqlite3_prepare_v2(db, sql, -1, &stmt, nullptr) == SQLITE_OK)
    {
        while (sqlite3_step(stmt) == SQLITE_ROW)
        {
            const char* path = reinterpret_cast<const char*>(sqlite3_column_text(stmt, 0));
            int64_t mtime = sqlite3_column_int64(stmt, 1);
            int64_t fsize = sqlite3_column_int64(stmt, 2);
            if (path != nullptr)
                result.emplace(std::string(path), std::make_pair(mtime, fsize));
        }
        sqlite3_finalize(stmt);
    }
    return result;
}

static const char* modeToSqlText(ScaleMode mode)
{
    switch (mode)
    {
        case ScaleMode::Major: return "major";
        case ScaleMode::Minor: return "minor";
        default: return nullptr;
    }
}

static ScaleMode sqlTextToMode(const char* txt)
{
    if (txt == nullptr)
        return ScaleMode::Unknown;
    juce::String s(txt);
    if (s.equalsIgnoreCase("major"))
        return ScaleMode::Major;
    if (s.equalsIgnoreCase("minor"))
        return ScaleMode::Minor;
    return ScaleMode::Unknown;
}

static const char* sourceToSqlText(MetadataSource src)
{
    switch (src)
    {
        case MetadataSource::Regex:    return "REGEX";
        case MetadataSource::Asd:      return "ASD";
        case MetadataSource::Header:   return "HEADER";
        case MetadataSource::Inferred: return "INFERRED";
        default:                       return "UNKNOWN";
    }
}

static MetadataSource sqlTextToSource(const char* txt)
{
    if (txt == nullptr)
        return MetadataSource::Unknown;
    juce::String s(txt);
    if (s == "REGEX")    return MetadataSource::Regex;
    if (s == "ASD")      return MetadataSource::Asd;
    if (s == "HEADER")   return MetadataSource::Header;
    if (s == "INFERRED") return MetadataSource::Inferred;
    return MetadataSource::Unknown;
}

bool SampleDatabase::upsertBatch(const std::vector<SampleRecord>& records)
{
    if (records.empty())
        return true;

    const juce::ScopedLock sl(dbLock);
    if (db == nullptr)
        return false;

    sqlite3_exec(db, "BEGIN IMMEDIATE TRANSACTION;", nullptr, nullptr, nullptr);

    const char* upsertSql = R"SQL(
        INSERT INTO samples (
            file_path, file_name, parent_folder, genre_folder,
            root_pitch_class, mode, bpm, sample_type, metadata_source,
            duration_sec, sample_rate, channels, mtime, file_size
        ) VALUES (?1, ?2, ?3, ?4, ?5, ?6, ?7, ?8, ?9, ?10, ?11, ?12, ?13, ?14)
        ON CONFLICT(file_path) DO UPDATE SET
            file_name = excluded.file_name,
            parent_folder = excluded.parent_folder,
            genre_folder = excluded.genre_folder,
            root_pitch_class = excluded.root_pitch_class,
            mode = excluded.mode,
            bpm = excluded.bpm,
            sample_type = excluded.sample_type,
            metadata_source = excluded.metadata_source,
            duration_sec = excluded.duration_sec,
            sample_rate = excluded.sample_rate,
            channels = excluded.channels,
            mtime = excluded.mtime,
            file_size = excluded.file_size;
    )SQL";

    sqlite3_stmt* stmt = nullptr;
    if (sqlite3_prepare_v2(db, upsertSql, -1, &stmt, nullptr) != SQLITE_OK)
    {
        sqlite3_exec(db, "ROLLBACK;", nullptr, nullptr, nullptr);
        return false;
    }

    for (const auto& rec : records)
    {
        sqlite3_reset(stmt);
        sqlite3_clear_bindings(stmt);

        sqlite3_bind_text(stmt, 1, rec.filePath.toUTF8(), -1, SQLITE_TRANSIENT);
        sqlite3_bind_text(stmt, 2, rec.fileName.toUTF8(), -1, SQLITE_TRANSIENT);
        sqlite3_bind_text(stmt, 3, rec.parentFolder.toUTF8(), -1, SQLITE_TRANSIENT);
        sqlite3_bind_text(stmt, 4, rec.genreFolder.toUTF8(), -1, SQLITE_TRANSIENT);

        if (rec.rootPitchClass.has_value())
            sqlite3_bind_int(stmt, 5, *rec.rootPitchClass);
        else
            sqlite3_bind_null(stmt, 5);

        const char* modeStr = modeToSqlText(rec.mode);
        if (modeStr != nullptr)
            sqlite3_bind_text(stmt, 6, modeStr, -1, SQLITE_STATIC);
        else
            sqlite3_bind_null(stmt, 6);

        if (rec.bpm.has_value())
            sqlite3_bind_double(stmt, 7, *rec.bpm);
        else
            sqlite3_bind_null(stmt, 7);

        const char* typeStr = (rec.sampleType == SampleType::OneShot) ? "oneshot" : "loop";
        sqlite3_bind_text(stmt, 8, typeStr, -1, SQLITE_STATIC);
        sqlite3_bind_text(stmt, 9, sourceToSqlText(rec.source), -1, SQLITE_STATIC);

        sqlite3_bind_double(stmt, 10, rec.durationSec);
        sqlite3_bind_int(stmt, 11, rec.sampleRate);
        sqlite3_bind_int(stmt, 12, rec.channels);
        sqlite3_bind_int64(stmt, 13, rec.mtime);
        sqlite3_bind_int64(stmt, 14, rec.fileSize);

        sqlite3_step(stmt);
    }

    sqlite3_finalize(stmt);
    sqlite3_exec(db, "COMMIT;", nullptr, nullptr, nullptr);
    cachedTotalCount.store(-1, std::memory_order_relaxed);
    return true;
}

static juce::String buildFtsMatchQuery(const juce::String& rawInput)
{
    juce::StringArray tokens;
    juce::String current;
    for (int i = 0; i < rawInput.length(); ++i)
    {
        auto ch = rawInput[i];
        if (juce::CharacterFunctions::isLetterOrDigit(ch))
        {
            current += ch;
        }
        else if (!current.isEmpty())
        {
            tokens.add(current);
            current.clear();
        }
    }
    if (!current.isEmpty())
        tokens.add(current);

    if (tokens.isEmpty())
        return {};

    juce::StringArray ftsParts;
    for (const auto& t : tokens)
        ftsParts.add("\"" + t + "\"*");

    return ftsParts.joinIntoString(" AND ");
}

static SampleRecord readSampleRecord(sqlite3_stmt* stmt)
{
    SampleRecord rec;
    rec.id = sqlite3_column_int64(stmt, 0);
    rec.filePath = juce::String::fromUTF8(reinterpret_cast<const char*>(sqlite3_column_text(stmt, 1)));
    rec.fileName = juce::String::fromUTF8(reinterpret_cast<const char*>(sqlite3_column_text(stmt, 2)));
    rec.parentFolder = juce::String::fromUTF8(reinterpret_cast<const char*>(sqlite3_column_text(stmt, 3)));
    rec.genreFolder = juce::String::fromUTF8(reinterpret_cast<const char*>(sqlite3_column_text(stmt, 4)));

    if (sqlite3_column_type(stmt, 5) != SQLITE_NULL)
        rec.rootPitchClass = sqlite3_column_int(stmt, 5);

    if (sqlite3_column_type(stmt, 6) != SQLITE_NULL)
        rec.mode = sqlTextToMode(reinterpret_cast<const char*>(sqlite3_column_text(stmt, 6)));

    if (sqlite3_column_type(stmt, 7) != SQLITE_NULL)
        rec.bpm = sqlite3_column_double(stmt, 7);

    const char* stype = reinterpret_cast<const char*>(sqlite3_column_text(stmt, 8));
    rec.sampleType = (stype != nullptr && juce::String(stype) == "oneshot")
                         ? SampleType::OneShot
                         : SampleType::Loop;

    rec.source = sqlTextToSource(reinterpret_cast<const char*>(sqlite3_column_text(stmt, 9)));
    rec.durationSec = sqlite3_column_double(stmt, 10);
    rec.sampleRate = sqlite3_column_int(stmt, 11);
    rec.channels = sqlite3_column_int(stmt, 12);
    rec.mtime = sqlite3_column_int64(stmt, 13);
    rec.fileSize = sqlite3_column_int64(stmt, 14);
    return rec;
}

std::optional<SampleRecord> SampleDatabase::getSampleByFilePath(const juce::String& filePath)
{
    const juce::ScopedLock sl(dbLock);
    if (db == nullptr || filePath.isEmpty())
        return std::nullopt;

    sqlite3_stmt* stmt = nullptr;
    const char* sql = "SELECT s.id, s.file_path, s.file_name, s.parent_folder, s.genre_folder, "
                      "s.root_pitch_class, s.mode, s.bpm, s.sample_type, s.metadata_source, "
                      "s.duration_sec, s.sample_rate, s.channels, s.mtime, s.file_size "
                      "FROM samples s WHERE s.file_path = ?1 LIMIT 1;";
    if (sqlite3_prepare_v2(db, sql, -1, &stmt, nullptr) != SQLITE_OK)
        return std::nullopt;

    sqlite3_bind_text(stmt, 1, filePath.toUTF8(), -1, SQLITE_TRANSIENT);
    std::optional<SampleRecord> result;
    if (sqlite3_step(stmt) == SQLITE_ROW)
        result = readSampleRecord(stmt);

    sqlite3_finalize(stmt);
    return result;
}

std::vector<SampleRecord> SampleDatabase::getSamplesInDirectory(const juce::String& directoryPath)
{
    std::vector<SampleRecord> results;
    const juce::ScopedLock sl(dbLock);
    if (db == nullptr || directoryPath.isEmpty())
        return results;

    juce::String pattern = directoryPath;
    if (!pattern.endsWithChar('\\') && !pattern.endsWithChar('/'))
        pattern += "\\";
    pattern += "%";

    sqlite3_stmt* stmt = nullptr;
    const char* sql = "SELECT s.id, s.file_path, s.file_name, s.parent_folder, s.genre_folder, "
                      "s.root_pitch_class, s.mode, s.bpm, s.sample_type, s.metadata_source, "
                      "s.duration_sec, s.sample_rate, s.channels, s.mtime, s.file_size "
                      "FROM samples s WHERE s.file_path LIKE ?1;";
    if (sqlite3_prepare_v2(db, sql, -1, &stmt, nullptr) != SQLITE_OK)
        return results;

    sqlite3_bind_text(stmt, 1, pattern.toUTF8(), -1, SQLITE_TRANSIENT);
    while (sqlite3_step(stmt) == SQLITE_ROW)
        results.push_back(readSampleRecord(stmt));

    sqlite3_finalize(stmt);
    return results;
}

std::vector<SampleRecord> SampleDatabase::querySamples(const HarmonicQuery& query)
{
    std::vector<SampleRecord> results;
    const juce::ScopedLock sl(dbLock);
    if (db == nullptr)
        return results;

    juce::String ftsExpr = buildFtsMatchQuery(query.searchText.trim());
    bool useFts = ftsExpr.isNotEmpty();

    juce::String sql = "SELECT s.id, s.file_path, s.file_name, s.parent_folder, s.genre_folder, "
                       "s.root_pitch_class, s.mode, s.bpm, s.sample_type, s.metadata_source, "
                       "s.duration_sec, s.sample_rate, s.channels, s.mtime, s.file_size ";

    if (useFts)
        sql += "FROM sample_fts f CROSS JOIN samples s ON s.id = f.rowid ";
    else
        sql += "FROM samples s ";

    juce::StringArray whereClauses;
    if (useFts)
        whereClauses.add("sample_fts MATCH ?1");

    if (query.genreFilter.isNotEmpty() && !query.genreFilter.equalsIgnoreCase("All"))
        whereClauses.add("s.genre_folder = ?2");

    if (query.sampleTypeFilter == 1)
        whereClauses.add("s.sample_type = 'loop'");
    else if (query.sampleTypeFilter == 2)
        whereClauses.add("s.sample_type = 'oneshot'");

    // Key scope filter pushed into SQL so results are complete (not truncated alphabetically)
    if (query.filterByKey && query.targetRootPitchClass >= 0)
    {
        if (query.keyScope == KeyScope::AtonalOnly)
        {
            whereClauses.add("s.root_pitch_class IS NULL");
        }
        else
        {
            juce::StringArray roots;
            const int tol = juce::jlimit(0, 6, query.maxSemitoneDistance);
            for (int pc = 0; pc < 12; ++pc)
                if (std::abs(PitchUtils::minimalSemitoneDistance(query.targetRootPitchClass, pc)) <= tol)
                    roots.add(juce::String(pc));
            whereClauses.add("s.root_pitch_class IN (" + roots.joinIntoString(",") + ")");

            const char* modeStr = (query.targetMode == ScaleMode::Major) ? "major" : "minor";
            if (query.keyScope == KeyScope::SameModeOnly)
                whereClauses.add(juce::String("s.mode = '") + modeStr + "'");
            else if (query.keyScope == KeyScope::SameModeAndUnflagged)
                whereClauses.add(juce::String("(s.mode = '") + modeStr + "' OR s.mode IS NULL)");
        }
    }

    // BPM window: +/- tolerance around the target, comparing folded (listed) tempos. Folded values
    // live in [kLower, kUpper], so a window that spills past either edge wraps into the other end.
    if (query.filterByBpm && query.targetBpm > 20.0)
    {
        const double target = BpmUtils::normalise(query.targetBpm);
        const double delta = target * (query.bpmTolerancePercent / 100.0);
        const double lo = target - delta;
        const double hi = target + delta;
        const juce::String folded = BpmUtils::sqlNormalised("s.bpm");
        auto range = [&folded](double a, double b)
        {
            return folded + " BETWEEN " + juce::String(a, 3) + " AND " + juce::String(b, 3);
        };

        juce::StringArray ranges;
        ranges.add(range(lo, hi));
        if (hi > BpmUtils::kUpper)
            ranges.add(range(BpmUtils::kLower, hi / 2.0));
        if (lo < BpmUtils::kLower)
            ranges.add(range(lo * 2.0, BpmUtils::kUpper));
        whereClauses.add("(" + ranges.joinIntoString(" OR ") + ")");
    }

    if (!whereClauses.isEmpty())
        sql += "WHERE " + whereClauses.joinIntoString(" AND ") + " ";

    sql += "LIMIT 25000;";

    sqlite3_stmt* stmt = nullptr;
    if (sqlite3_prepare_v2(db, sql.toUTF8(), -1, &stmt, nullptr) != SQLITE_OK)
        return results;

    if (useFts)
        sqlite3_bind_text(stmt, 1, ftsExpr.toUTF8(), -1, SQLITE_TRANSIENT);

    if (query.genreFilter.isNotEmpty() && !query.genreFilter.equalsIgnoreCase("All"))
        sqlite3_bind_text(stmt, 2, query.genreFilter.toUTF8(), -1, SQLITE_TRANSIENT);

    while (sqlite3_step(stmt) == SQLITE_ROW)
    {
        SampleRecord rec = readSampleRecord(stmt);

        if (query.filterByKey && query.targetRootPitchClass >= 0)
        {
            int shift = 0;
            if (!PitchUtils::evaluateKeyScope(rec.rootPitchClass,
                                              rec.mode,
                                              query.targetRootPitchClass,
                                              query.targetMode,
                                              query.maxSemitoneDistance,
                                              query.keyScope,
                                              shift))
            {
                continue;
            }
            rec.calculatedSemitoneShift = shift;
        }
        else if (rec.rootPitchClass.has_value() && query.targetRootPitchClass >= 0)
        {
            rec.calculatedSemitoneShift = PitchUtils::minimalSemitoneDistance(
                query.targetRootPitchClass, *rec.rootPitchClass);
        }
        else
        {
            rec.calculatedSemitoneShift = 0;
        }

        results.push_back(std::move(rec));
    }

    sqlite3_finalize(stmt);

    // Sort pitched samples with smallest semitone shift first, then BPM closeness
    if (query.filterByKey)
    {
        std::stable_sort(results.begin(), results.end(), [&query](const SampleRecord& a, const SampleRecord& b)
        {
            bool aHasKey = a.rootPitchClass.has_value();
            bool bHasKey = b.rootPitchClass.has_value();
            if (aHasKey != bHasKey)
                return aHasKey > bHasKey;

            int absA = std::abs(a.calculatedSemitoneShift);
            int absB = std::abs(b.calculatedSemitoneShift);
            if (absA != absB)
                return absA < absB;

            if (a.bpm.has_value() && b.bpm.has_value() && query.targetBpm > 0.0)
            {
                double diffA = BpmUtils::distance(*a.bpm, query.targetBpm);
                double diffB = BpmUtils::distance(*b.bpm, query.targetBpm);
                if (std::abs(diffA - diffB) > 0.5)
                    return diffA < diffB;
            }
            return a.fileName.compareNatural(b.fileName) < 0;
        });
    }
    else
    {
        std::stable_sort(results.begin(), results.end(), [](const SampleRecord& a, const SampleRecord& b)
        {
            return a.fileName.compareNatural(b.fileName) < 0;
        });
    }

    if (static_cast<int>(results.size()) > query.maxResults)
        results.resize(static_cast<size_t>(query.maxResults));

    return results;
}

juce::StringArray SampleDatabase::getGenreFolders()
{
    juce::StringArray genres;
    genres.add("All");

    const juce::ScopedLock sl(dbLock);
    if (db == nullptr)
        return genres;

    sqlite3_stmt* stmt = nullptr;
    const char* sql = "SELECT DISTINCT genre_folder FROM samples WHERE genre_folder != '' ORDER BY genre_folder ASC;";
    if (sqlite3_prepare_v2(db, sql, -1, &stmt, nullptr) == SQLITE_OK)
    {
        while (sqlite3_step(stmt) == SQLITE_ROW)
        {
            const char* g = reinterpret_cast<const char*>(sqlite3_column_text(stmt, 0));
            if (g != nullptr && g[0] != '\0')
                genres.add(juce::String::fromUTF8(g));
        }
        sqlite3_finalize(stmt);
    }
    return genres;
}

int SampleDatabase::getTotalSampleCount()
{
    int cached = cachedTotalCount.load(std::memory_order_relaxed);
    if (cached >= 0)
        return cached;

    const juce::ScopedLock sl(dbLock);
    if (db == nullptr)
        return 0;

    int count = 0;
    sqlite3_stmt* stmt = nullptr;
    if (sqlite3_prepare_v2(db, "SELECT COUNT(*) FROM samples;", -1, &stmt, nullptr) == SQLITE_OK)
    {
        if (sqlite3_step(stmt) == SQLITE_ROW)
            count = sqlite3_column_int(stmt, 0);
        sqlite3_finalize(stmt);
    }
    cachedTotalCount.store(count, std::memory_order_relaxed);
    return count;
}

bool SampleDatabase::deleteSampleByFilePath(const juce::String& filePath)
{
    const juce::ScopedLock sl(dbLock);
    if (db == nullptr)
        return false;

    const char* sql = "DELETE FROM samples WHERE file_path = ?1;";
    sqlite3_stmt* stmt = nullptr;
    if (sqlite3_prepare_v2(db, sql, -1, &stmt, nullptr) != SQLITE_OK)
        return false;

    sqlite3_bind_text(stmt, 1, filePath.toRawUTF8(), -1, SQLITE_TRANSIENT);
    const int rc = sqlite3_step(stmt);
    sqlite3_finalize(stmt);

    if (rc == SQLITE_DONE)
    {
        cachedTotalCount.store(-1, std::memory_order_relaxed);
        return sqlite3_changes(db) > 0;
    }

    return false;
}

void SampleDatabase::clearAll()
{
    const juce::ScopedLock sl(dbLock);
    if (db != nullptr)
    {
        sqlite3_exec(db, "DELETE FROM samples;", nullptr, nullptr, nullptr);
        cachedTotalCount.store(0, std::memory_order_relaxed);
    }
}

} // namespace castingcouch
