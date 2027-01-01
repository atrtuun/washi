#include "storage.h"

#include "config.h"

#include <QDir>
#include <QFileInfo>
#include <QStandardPaths>

#include <sqlite3.h>
#include <stdexcept>
#include <string>

namespace washi::storage {

namespace {

std::mutex g_singletonMutex;
std::shared_ptr<NoteDatabase> g_dbInstance;

void execSql(sqlite3 *db, const char *sql) {
    char *errMsg = nullptr;
    const int rc = ::sqlite3_exec(db, sql, nullptr, nullptr, &errMsg);
    if (rc != SQLITE_OK) {
        std::string msg = errMsg ? std::string(errMsg) : ::sqlite3_errmsg(db);
        if (errMsg) {
            ::sqlite3_free(errMsg);
        }
        throw std::runtime_error("SQLite error: " + msg);
    }
}

struct StmtGuard {
    sqlite3_stmt *stmt = nullptr;
    ~StmtGuard() {
        if (stmt) {
            ::sqlite3_finalize(stmt);
        }
    }
};

void bindText(sqlite3_stmt *stmt, int idx, const QString &text) {
    const QByteArray utf8 = text.toUtf8();
    ::sqlite3_bind_text(stmt, idx, utf8.constData(), utf8.size(), SQLITE_TRANSIENT);
}

void bindOptionalText(sqlite3_stmt *stmt, int idx, const std::optional<QString> &text) {
    if (!text.has_value()) {
        ::sqlite3_bind_null(stmt, idx);
    } else {
        bindText(stmt, idx, *text);
    }
}

QString colText(sqlite3_stmt *stmt, int idx) {
    if (::sqlite3_column_type(stmt, idx) == SQLITE_NULL) {
        return {};
    }
    const auto *txt = reinterpret_cast<const char *>(::sqlite3_column_text(stmt, idx));
    const int len = ::sqlite3_column_bytes(stmt, idx);
    return txt ? QString::fromUtf8(txt, len) : QString();
}

std::optional<QString> colOptText(sqlite3_stmt *stmt, int idx) {
    if (::sqlite3_column_type(stmt, idx) == SQLITE_NULL) {
        return std::nullopt;
    }
    const auto *txt = reinterpret_cast<const char *>(::sqlite3_column_text(stmt, idx));
    const int len = ::sqlite3_column_bytes(stmt, idx);
    return txt ? std::optional<QString>(QString::fromUtf8(txt, len))
               : std::optional<QString>(QString());
}

}  // namespace

QString getDefaultDbPath() {
    QString dataDir = QStandardPaths::writableLocation(QStandardPaths::AppDataLocation);
    if (dataDir.isEmpty()) {
        dataDir = QStandardPaths::writableLocation(QStandardPaths::AppConfigLocation);
    }
    if (dataDir.isEmpty()) {
        dataDir = QDir::homePath() + QStringLiteral("/.local/share/washi");
    }
    QDir().mkpath(dataDir);
    return QDir(dataDir).filePath(QStringLiteral("notes.db"));
}

NoteDatabase::NoteDatabase(const QString &dbPath)
    : m_dbPath(dbPath.isEmpty() ? getDefaultDbPath() : dbPath) {
    const QFileInfo fi(m_dbPath);
    if (!fi.dir().path().isEmpty() && fi.dir().path() != QStringLiteral(".")) {
        QDir().mkpath(fi.absolutePath());
    }
    const QByteArray pathUtf8 = m_dbPath.toUtf8();
    const int rc = ::sqlite3_open_v2(
        pathUtf8.constData(),
        &m_db,
        SQLITE_OPEN_READWRITE | SQLITE_OPEN_CREATE | SQLITE_OPEN_FULLMUTEX,
        nullptr);
    if (rc != SQLITE_OK) {
        std::string msg = m_db ? ::sqlite3_errmsg(m_db) : "sqlite3_open_v2 failed";
        if (m_db) {
            ::sqlite3_close(m_db);
            m_db = nullptr;
        }
        throw std::runtime_error(msg);
    }
    ::sqlite3_busy_timeout(m_db, 5000);
    initDb();
}

NoteDatabase::~NoteDatabase() {
    close();
}

void NoteDatabase::initDb() {
    std::lock_guard<std::mutex> lock(m_mutex);
    execSql(m_db, "PRAGMA journal_mode=WAL;");
    execSql(m_db, "PRAGMA synchronous=NORMAL;");
    execSql(m_db, "PRAGMA wal_autocheckpoint=128;");
    execSql(m_db, "PRAGMA journal_size_limit=524288;");
    execSql(
        m_db,
        "CREATE TABLE IF NOT EXISTS notes ("
        "    id TEXT PRIMARY KEY,"
        "    content TEXT NOT NULL DEFAULT '',"
        "    geometry BLOB,"
        "    theme TEXT NOT NULL DEFAULT 'yellow',"
        "    collapsed INTEGER NOT NULL DEFAULT 0,"
        "    title TEXT,"
        "    last_edited TEXT,"
        "    pinned INTEGER NOT NULL DEFAULT 0,"
        "    decorated TEXT NOT NULL DEFAULT 'none',"
        "    decorator_size REAL NOT NULL DEFAULT 0.35,"
        "    decorator_opacity REAL NOT NULL DEFAULT 0.85,"
        "    decorator_anchor TEXT NOT NULL DEFAULT 'bottom_right',"
        "    decorator_flip_h INTEGER NOT NULL DEFAULT 0,"
        "    decorator_flip_v INTEGER NOT NULL DEFAULT 0,"
        "    expanded_width INTEGER NOT NULL DEFAULT 0,"
        "    expanded_height INTEGER NOT NULL DEFAULT 0,"
        "    is_open INTEGER NOT NULL DEFAULT 1,"
        "    keep_on_desktop INTEGER NOT NULL DEFAULT 0"
        ");");
    execSql(
        m_db,
        "CREATE INDEX IF NOT EXISTS idx_notes_last_edited_desc "
        "ON notes(last_edited DESC);");

    static constexpr const char *kAlterStatements[] = {
        "ALTER TABLE notes ADD COLUMN decorated TEXT NOT NULL DEFAULT 'none';",
        "ALTER TABLE notes ADD COLUMN decorator_size REAL NOT NULL DEFAULT 0.35;",
        "ALTER TABLE notes ADD COLUMN decorator_opacity REAL NOT NULL DEFAULT 0.85;",
        "ALTER TABLE notes ADD COLUMN decorator_anchor TEXT NOT NULL DEFAULT 'bottom_right';",
        "ALTER TABLE notes ADD COLUMN decorator_flip_h INTEGER NOT NULL DEFAULT 0;",
        "ALTER TABLE notes ADD COLUMN decorator_flip_v INTEGER NOT NULL DEFAULT 0;",
        "ALTER TABLE notes ADD COLUMN expanded_width INTEGER NOT NULL DEFAULT 0;",
        "ALTER TABLE notes ADD COLUMN expanded_height INTEGER NOT NULL DEFAULT 0;",
        "ALTER TABLE notes ADD COLUMN is_open INTEGER NOT NULL DEFAULT 1;",
        "ALTER TABLE notes ADD COLUMN keep_on_desktop INTEGER NOT NULL DEFAULT 0;",
    };
    for (const char *sql : kAlterStatements) {
        char *errMsg = nullptr;
        if (::sqlite3_exec(m_db, sql, nullptr, nullptr, &errMsg) != SQLITE_OK) {
            if (errMsg) {
                ::sqlite3_free(errMsg);
            }
        }
    }
}

void NoteDatabase::saveNote(
    const NoteRecord &record,
    std::optional<bool> isOpenOverride) {
    std::lock_guard<std::mutex> lock(m_mutex);
    if (!m_db) {
        return;
    }

    static constexpr const char *kSql = R"sql(
        INSERT INTO notes (
            id, content, geometry, theme, collapsed, title, last_edited, pinned,
            decorated, decorator_size, decorator_opacity, decorator_anchor,
            decorator_flip_h, decorator_flip_v, expanded_width, expanded_height,
            is_open, keep_on_desktop
        )
        VALUES (?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, COALESCE(?, 1), ?)
        ON CONFLICT(id) DO UPDATE SET
            content = excluded.content,
            geometry = excluded.geometry,
            theme = excluded.theme,
            collapsed = excluded.collapsed,
            title = excluded.title,
            last_edited = excluded.last_edited,
            pinned = excluded.pinned,
            decorated = excluded.decorated,
            decorator_size = excluded.decorator_size,
            decorator_opacity = excluded.decorator_opacity,
            decorator_anchor = excluded.decorator_anchor,
            decorator_flip_h = excluded.decorator_flip_h,
            decorator_flip_v = excluded.decorator_flip_v,
            expanded_width = excluded.expanded_width,
            expanded_height = excluded.expanded_height,
            is_open = CASE WHEN ? IS NULL THEN notes.is_open ELSE excluded.is_open END,
            keep_on_desktop = excluded.keep_on_desktop;
    )sql";

    StmtGuard guard;
    if (::sqlite3_prepare_v2(m_db, kSql, -1, &guard.stmt, nullptr) != SQLITE_OK) {
        throw std::runtime_error(::sqlite3_errmsg(m_db));
    }

    const QString theme =
        record.theme.isEmpty() ? QString::fromLatin1(config::kDefaultTheme) : record.theme;
    const QString decStr = config::normalizeDecoratorId(record.decorated);
    const QString decAnchor =
        record.decoratorAnchor.isEmpty() ? QString::fromLatin1(config::kDefaultDecoratorAnchor)
                                         : record.decoratorAnchor;
    const int expW = std::max(0, record.expandedWidth);
    const int expH = std::max(0, record.expandedHeight);

    bindText(guard.stmt, 1, record.id);
    bindText(guard.stmt, 2, record.content);
    if (record.geometry.isNull()) {
        ::sqlite3_bind_null(guard.stmt, 3);
    } else {
        ::sqlite3_bind_blob(
            guard.stmt, 3, record.geometry.constData(), record.geometry.size(), SQLITE_TRANSIENT);
    }
    bindText(guard.stmt, 4, theme);
    ::sqlite3_bind_int(guard.stmt, 5, record.collapsed ? 1 : 0);
    bindOptionalText(guard.stmt, 6, record.title);
    bindOptionalText(guard.stmt, 7, record.lastEdited);
    ::sqlite3_bind_int(guard.stmt, 8, record.pinned ? 1 : 0);
    bindText(guard.stmt, 9, decStr);
    ::sqlite3_bind_double(guard.stmt, 10, record.decoratorSize);
    ::sqlite3_bind_double(guard.stmt, 11, record.decoratorOpacity);
    bindText(guard.stmt, 12, decAnchor);
    ::sqlite3_bind_int(guard.stmt, 13, record.decoratorFlipH ? 1 : 0);
    ::sqlite3_bind_int(guard.stmt, 14, record.decoratorFlipV ? 1 : 0);
    ::sqlite3_bind_int(guard.stmt, 15, expW);
    ::sqlite3_bind_int(guard.stmt, 16, expH);
    if (!isOpenOverride.has_value()) {
        ::sqlite3_bind_null(guard.stmt, 17);
        ::sqlite3_bind_null(guard.stmt, 19);
    } else {
        const int v = *isOpenOverride ? 1 : 0;
        ::sqlite3_bind_int(guard.stmt, 17, v);
        ::sqlite3_bind_int(guard.stmt, 19, v);
    }
    ::sqlite3_bind_int(guard.stmt, 18, record.keepOnDesktop ? 1 : 0);

    if (::sqlite3_step(guard.stmt) != SQLITE_DONE) {
        throw std::runtime_error(::sqlite3_errmsg(m_db));
    }
}

void NoteDatabase::setNoteOpenStatus(const QString &noteId, bool isOpen) {
    std::lock_guard<std::mutex> lock(m_mutex);
    if (!m_db) {
        return;
    }
    StmtGuard guard;
    if (::sqlite3_prepare_v2(
            m_db, "UPDATE notes SET is_open = ? WHERE id = ?", -1, &guard.stmt, nullptr) !=
        SQLITE_OK) {
        throw std::runtime_error(::sqlite3_errmsg(m_db));
    }
    ::sqlite3_bind_int(guard.stmt, 1, isOpen ? 1 : 0);
    bindText(guard.stmt, 2, noteId);
    if (::sqlite3_step(guard.stmt) != SQLITE_DONE) {
        throw std::runtime_error(::sqlite3_errmsg(m_db));
    }
}

NoteRecord NoteDatabase::readRow(void *stmtPtr) {
    auto *stmt = static_cast<sqlite3_stmt *>(stmtPtr);
    NoteRecord rec;
    rec.id = colText(stmt, 0);
    rec.content = colText(stmt, 1);
    if (::sqlite3_column_type(stmt, 2) == SQLITE_BLOB) {
        const auto *blob = static_cast<const char *>(::sqlite3_column_blob(stmt, 2));
        const int blobSize = ::sqlite3_column_bytes(stmt, 2);
        if (blob && blobSize >= 0) {
            rec.geometry = QByteArray(blob, blobSize);
        } else {
            rec.geometry = QByteArray("", 0);
        }
    }
    const QString t = colText(stmt, 3);
    rec.theme = t.isEmpty() ? QString::fromLatin1(config::kDefaultTheme) : t;
    rec.collapsed = ::sqlite3_column_int(stmt, 4) != 0;
    rec.title = colOptText(stmt, 5);
    rec.lastEdited = colOptText(stmt, 6);
    rec.pinned = ::sqlite3_column_int(stmt, 7) != 0;
    rec.decorated = (::sqlite3_column_type(stmt, 8) == SQLITE_NULL)
                        ? QString::fromLatin1(config::kDefaultDecorator)
                        : config::normalizeDecoratorId(colText(stmt, 8));
    rec.decoratorSize = (::sqlite3_column_type(stmt, 9) == SQLITE_NULL)
                            ? 0.35
                            : ::sqlite3_column_double(stmt, 9);
    rec.decoratorOpacity = (::sqlite3_column_type(stmt, 10) == SQLITE_NULL)
                               ? 0.85
                               : ::sqlite3_column_double(stmt, 10);
    rec.decoratorAnchor = (::sqlite3_column_type(stmt, 11) == SQLITE_NULL)
                              ? QStringLiteral("bottom_right")
                              : colText(stmt, 11);
    rec.decoratorFlipH = ::sqlite3_column_int(stmt, 12) != 0;
    rec.decoratorFlipV = ::sqlite3_column_int(stmt, 13) != 0;
    rec.expandedWidth = ::sqlite3_column_int(stmt, 14);
    rec.expandedHeight = ::sqlite3_column_int(stmt, 15);
    rec.isOpen = (::sqlite3_column_type(stmt, 16) == SQLITE_NULL)
                     ? true
                     : (::sqlite3_column_int(stmt, 16) != 0);
    rec.keepOnDesktop = ::sqlite3_column_int(stmt, 17) != 0;
    return rec;
}

QList<NoteRecord> NoteDatabase::getAllNotes(
    std::optional<int> limit,
    bool onlyOpen) {
    std::lock_guard<std::mutex> lock(m_mutex);
    QList<NoteRecord> results;
    if (!m_db) {
        return results;
    }

    QString sql = QStringLiteral(
        "SELECT id, content, geometry, theme, collapsed, title, last_edited, pinned, "
        "decorated, decorator_size, decorator_opacity, decorator_anchor, "
        "decorator_flip_h, decorator_flip_v, expanded_width, expanded_height, "
        "is_open, keep_on_desktop FROM notes");
    if (onlyOpen) {
        sql += QStringLiteral(" WHERE is_open = 1");
    }
    sql += QStringLiteral(" ORDER BY last_edited DESC");
    if (limit.has_value()) {
        sql += QStringLiteral(" LIMIT ?");
    }

    StmtGuard guard;
    const QByteArray sqlUtf8 = sql.toUtf8();
    if (::sqlite3_prepare_v2(m_db, sqlUtf8.constData(), -1, &guard.stmt, nullptr) !=
        SQLITE_OK) {
        throw std::runtime_error(::sqlite3_errmsg(m_db));
    }
    if (limit.has_value()) {
        ::sqlite3_bind_int(guard.stmt, 1, std::max(0, *limit));
    }

    while (true) {
        const int rc = ::sqlite3_step(guard.stmt);
        if (rc == SQLITE_ROW) {
            results.append(readRow(guard.stmt));
        } else if (rc == SQLITE_DONE) {
            break;
        } else {
            throw std::runtime_error(::sqlite3_errmsg(m_db));
        }
    }
    return results;
}

std::optional<NoteRecord> NoteDatabase::getNote(const QString &noteId) {
    std::lock_guard<std::mutex> lock(m_mutex);
    if (!m_db) {
        return std::nullopt;
    }
    static constexpr const char *kSql =
        "SELECT id, content, geometry, theme, collapsed, title, last_edited, pinned, "
        "decorated, decorator_size, decorator_opacity, decorator_anchor, "
        "decorator_flip_h, decorator_flip_v, expanded_width, expanded_height, "
        "is_open, keep_on_desktop FROM notes WHERE id = ?;";
    StmtGuard guard;
    if (::sqlite3_prepare_v2(m_db, kSql, -1, &guard.stmt, nullptr) != SQLITE_OK) {
        throw std::runtime_error(::sqlite3_errmsg(m_db));
    }
    bindText(guard.stmt, 1, noteId);
    const int rc = ::sqlite3_step(guard.stmt);
    if (rc == SQLITE_ROW) {
        return readRow(guard.stmt);
    }
    if (rc == SQLITE_DONE) {
        return std::nullopt;
    }
    throw std::runtime_error(::sqlite3_errmsg(m_db));
}

void NoteDatabase::deleteNote(const QString &noteId) {
    std::lock_guard<std::mutex> lock(m_mutex);
    if (!m_db) {
        return;
    }
    StmtGuard guard;
    if (::sqlite3_prepare_v2(
            m_db, "DELETE FROM notes WHERE id = ?;", -1, &guard.stmt, nullptr) !=
        SQLITE_OK) {
        throw std::runtime_error(::sqlite3_errmsg(m_db));
    }
    bindText(guard.stmt, 1, noteId);
    if (::sqlite3_step(guard.stmt) != SQLITE_DONE) {
        throw std::runtime_error(::sqlite3_errmsg(m_db));
    }
}

int NoteDatabase::countNotes() {
    std::lock_guard<std::mutex> lock(m_mutex);
    if (!m_db) {
        return 0;
    }
    StmtGuard guard;
    if (::sqlite3_prepare_v2(
            m_db, "SELECT count(*) FROM notes;", -1, &guard.stmt, nullptr) !=
        SQLITE_OK) {
        throw std::runtime_error(::sqlite3_errmsg(m_db));
    }
    const int rc = ::sqlite3_step(guard.stmt);
    if (rc == SQLITE_ROW) {
        return ::sqlite3_column_int(guard.stmt, 0);
    }
    throw std::runtime_error(::sqlite3_errmsg(m_db));
}

int NoteDatabase::countNotesUsingDecorator(const QString &decoratorId) {
    std::lock_guard<std::mutex> lock(m_mutex);
    if (!m_db || decoratorId.isEmpty()) {
        return 0;
    }
    StmtGuard guard;
    if (::sqlite3_prepare_v2(
            m_db, "SELECT count(*) FROM notes WHERE decorated = ?;", -1, &guard.stmt, nullptr) !=
        SQLITE_OK) {
        throw std::runtime_error(::sqlite3_errmsg(m_db));
    }
    bindText(guard.stmt, 1, decoratorId);
    const int rc = ::sqlite3_step(guard.stmt);
    if (rc == SQLITE_ROW) {
        return ::sqlite3_column_int(guard.stmt, 0);
    }
    throw std::runtime_error(::sqlite3_errmsg(m_db));
}

int NoteDatabase::clearDecorator(const QString &decoratorId) {
    std::lock_guard<std::mutex> lock(m_mutex);
    if (!m_db || decoratorId.isEmpty()) {
        return 0;
    }
    StmtGuard guard;
    if (::sqlite3_prepare_v2(
            m_db,
            "UPDATE notes SET decorated = 'none', decorator_flip_h = 0, "
            "decorator_flip_v = 0 WHERE decorated = ?;",
            -1,
            &guard.stmt,
            nullptr) != SQLITE_OK) {
        throw std::runtime_error(::sqlite3_errmsg(m_db));
    }
    bindText(guard.stmt, 1, decoratorId);
    if (::sqlite3_step(guard.stmt) != SQLITE_DONE) {
        throw std::runtime_error(::sqlite3_errmsg(m_db));
    }
    return ::sqlite3_changes(m_db);
}

void NoteDatabase::close() {
    std::lock_guard<std::mutex> lock(m_mutex);
    if (m_db) {
        (void)::sqlite3_wal_checkpoint_v2(
            m_db, nullptr, SQLITE_CHECKPOINT_TRUNCATE, nullptr, nullptr);
        ::sqlite3_close(m_db);
        m_db = nullptr;
    }
}

std::shared_ptr<NoteDatabase> getDb(const QString &dbPath) {
    std::lock_guard<std::mutex> lock(g_singletonMutex);
    if (!g_dbInstance || !dbPath.isEmpty()) {
        g_dbInstance = std::make_shared<NoteDatabase>(dbPath);
    }
    return g_dbInstance;
}

void setDb(std::shared_ptr<NoteDatabase> db) {
    std::lock_guard<std::mutex> lock(g_singletonMutex);
    g_dbInstance = std::move(db);
}

}  // namespace washi::storage
