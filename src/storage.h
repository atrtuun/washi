#pragma once

#include <QByteArray>
#include <QList>
#include <QString>

#include <memory>
#include <mutex>
#include <optional>

struct sqlite3;

namespace washi::storage {

struct NoteRecord {
    QString id;
    QString content;
    QByteArray geometry;
    QString theme = QStringLiteral("yellow");
    bool collapsed = false;
    std::optional<QString> title;
    std::optional<QString> lastEdited;
    bool pinned = false;
    QString decorated = QStringLiteral("vases");
    double decoratorSize = 0.35;
    double decoratorOpacity = 0.85;
    QString decoratorAnchor = QStringLiteral("bottom_right");
    bool decoratorFlipH = false;
    bool decoratorFlipV = false;
    int expandedWidth = 0;
    int expandedHeight = 0;
    bool isOpen = true;
    bool keepOnDesktop = false;
};

QString getDefaultDbPath();

class NoteDatabase {
public:
    explicit NoteDatabase(const QString &dbPath = {});
    ~NoteDatabase();

    NoteDatabase(const NoteDatabase &) = delete;
    NoteDatabase &operator=(const NoteDatabase &) = delete;

    const QString &dbPath() const noexcept { return m_dbPath; }

    void saveNote(
        const NoteRecord &record,
        std::optional<bool> isOpenOverride = std::nullopt);

    void setNoteOpenStatus(const QString &noteId, bool isOpen);

    QList<NoteRecord> getAllNotes(
        std::optional<int> limit = std::nullopt,
        bool onlyOpen = false);

    std::optional<NoteRecord> getNote(const QString &noteId);

    void deleteNote(const QString &noteId);
    int countNotes();
    int countNotesUsingDecorator(const QString &decoratorId);
    int clearDecorator(const QString &decoratorId);
    void close();

private:
    void initDb();
    NoteRecord readRow(void *stmtPtr);

    QString m_dbPath;
    sqlite3 *m_db = nullptr;
    std::mutex m_mutex;
};

std::shared_ptr<NoteDatabase> getDb(const QString &dbPath = {});
void setDb(std::shared_ptr<NoteDatabase> db);

}  // namespace washi::storage
