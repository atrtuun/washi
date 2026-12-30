#pragma once

#include "config.h"
#include "storage.h"

#include <QDate>
#include <QFrame>
#include <QHash>
#include <QHBoxLayout>
#include <QLabel>
#include <QLineEdit>
#include <QList>
#include <QPoint>
#include <QPushButton>
#include <QScrollArea>
#include <QSizeGrip>
#include <QString>
#include <QTimer>
#include <QVBoxLayout>
#include <QWidget>

#include <functional>

namespace washi {

QString formatNoteDate(const QString &isoStr, const QDate &today = QDate::currentDate());
QString getPlainSnippet(const QString &htmlContent, int maxChars = 240);

class NoteCardWidget : public QFrame {
    Q_OBJECT
public:
    explicit NoteCardWidget(const storage::NoteRecord &record, QWidget *parent = nullptr);

    const QString &noteId() const noexcept { return m_noteId; }
    bool isOpen() const noexcept { return m_isOpen; }
    const storage::NoteRecord &record() const noexcept { return m_record; }

    void updateNoteData(const storage::NoteRecord &record, const QString &cachedPreview = {});
    void setOpen(bool isOpen);
    bool matchesQuery(const QString &query);

signals:
    void openRequested(const QString &noteId);
    void deleteRequested(const QString &noteId);

protected:
    void paintEvent(QPaintEvent *event) override;
    void enterEvent(QEnterEvent *event) override;
    void leaveEvent(QEvent *event) override;
    void mousePressEvent(QMouseEvent *event) override;
    void contextMenuEvent(QContextMenuEvent *event) override;

private:
    void setupUi();
    void applyCardContent(const QString &cachedPreview);
    static QString themeAccentColor(const QString &themeName);

    storage::NoteRecord m_record;
    QString m_noteId;
    QString m_themeName;
    QString m_accentColor;
    QString m_cachedPreview;
    QString m_cachedSearchText;
    bool m_isOpen = false;
    bool m_hovered = false;

    QLabel *m_titleLabel = nullptr;
    QLabel *m_dateLabel = nullptr;
    QLabel *m_bodyLabel = nullptr;
};

class CornerSizeGrip : public QSizeGrip {
    Q_OBJECT
public:
    explicit CornerSizeGrip(QWidget *parent = nullptr);

    void setWindowActive(bool active);
    double effectiveOpacity() const;

protected:
    void enterEvent(QEnterEvent *event) override;
    void leaveEvent(QEvent *event) override;
    void mousePressEvent(QMouseEvent *event) override;
    void paintEvent(QPaintEvent *event) override;

private:
    bool m_windowActive = true;
    bool m_hovered = false;
};

struct NoteLiveSummary {
    QString title;
    QString theme;
    QString lastEdited;
    bool isOpenVisible = false;
};

class NotesListWindow : public QWidget {
    Q_OBJECT
public:
    using LiveNoteLookup = std::function<QHash<QString, NoteLiveSummary>()>;
    using DeleteConfirmCallback = std::function<bool(const QString &noteId)>;

    static constexpr int kDefaultWidth = 360;
    static constexpr int kDefaultHeight = 620;
    static constexpr int kMinWidth = 320;
    static constexpr int kMinHeight = 600;
    static constexpr int kShadowGutter = 10;
    static constexpr int kShadowRadius = 8;
    static constexpr int kShadowBlur = 10;
    static constexpr int kShadowOffsetY = 2;
    static constexpr int kShadowAlpha = 100;
    static constexpr int kSidePadding = 16;
    static constexpr int kScrollBarWidth = 6;
    static constexpr int kScrollBarOuterGap = 4;

    explicit NotesListWindow(
        LiveNoteLookup liveNoteLookup = {},
        QWidget *parent = nullptr);

    void setLiveNoteLookup(LiveNoteLookup lookup) { m_liveNoteLookup = std::move(lookup); }
    void setDeleteConfirmCallback(DeleteConfirmCallback cb) {
        m_deleteConfirmCallback = std::move(cb);
    }

    void refreshNotes(const QString &closedNoteId = {});
    void refreshNote(const QString &noteId);
    void updateNoteOpenState(const QString &noteId, bool isOpen);
    void present();
    void setSearchText(const QString &text);
    void filterNow();
    bool confirmDeleteNote(const QString &noteId);

    const QList<NoteCardWidget *> &cards() const noexcept { return m_cards; }
    int visibleCardCount() const;
    int totalLoadedCount() const noexcept { return static_cast<int>(m_notesData.size()); }
    QFrame *container() const noexcept { return m_container; }
    QScrollArea *scrollArea() const noexcept { return m_scrollArea; }
    QLineEdit *searchInput() const noexcept { return m_searchInput; }
    QPushButton *loadMoreButton() const noexcept { return m_loadMoreBtn; }
    QLabel *emptyLabel() const noexcept { return m_emptyLabel; }
    QPushButton *addButton() const noexcept { return m_addBtn; }
    QPushButton *settingsButton() const noexcept { return m_settingsBtn; }
    QPushButton *closeButton() const noexcept { return m_closeBtn; }

signals:
    void noteOpenRequested(const QString &noteId);
    void noteDeleteRequested(const QString &noteId);
    void newNoteRequested();
    void settingsRequested();

protected:
    bool eventFilter(QObject *obj, QEvent *event) override;
    void showEvent(QShowEvent *event) override;
    void changeEvent(QEvent *event) override;
    void paintEvent(QPaintEvent *event) override;
    void resizeEvent(QResizeEvent *event) override;
    void closeEvent(QCloseEvent *event) override;
    void mousePressEvent(QMouseEvent *event) override;
    void mouseMoveEvent(QMouseEvent *event) override;
    void mouseReleaseEvent(QMouseEvent *event) override;

private slots:
    void onSearchChanged(const QString &text);
    void filterCards();
    void showMoreCards();
    void handleEsc();
    void focusSearch();
    void onCardDeleteTriggered(const QString &noteId);
    void syncCardsRightMargin();

private:
    struct NoteItem {
        storage::NoteRecord record;
        QString preview;
        QString searchText;
        bool hasPreview = false;
        bool hasSearchText = false;
    };

    void setupUi();
    void setupShortcuts();
    void restoreGeometryFromSettings();
    void adjustWindowGeometry(bool preservePosition = true);
    void syncCards(const QList<NoteItem *> &items);

    LiveNoteLookup m_liveNoteLookup;
    DeleteConfirmCallback m_deleteConfirmCallback;

    QList<NoteItem> m_notesData;
    QList<NoteCardWidget *> m_cards;
    QHash<QString, NoteCardWidget *> m_cardById;
    int m_renderLimit = config::kNotesListCardPageSize;

    bool m_isDragging = false;
    QPoint m_dragStartPos;

    QVBoxLayout *m_outerLayout = nullptr;
    QFrame *m_container = nullptr;
    QVBoxLayout *m_containerLayout = nullptr;
    QHBoxLayout *m_topBarLayout = nullptr;
    QPushButton *m_addBtn = nullptr;
    QPushButton *m_settingsBtn = nullptr;
    QPushButton *m_closeBtn = nullptr;
    QLabel *m_headerLabel = nullptr;
    QLineEdit *m_searchInput = nullptr;
    QScrollArea *m_scrollArea = nullptr;
    QWidget *m_cardsContainer = nullptr;
    QVBoxLayout *m_cardsLayout = nullptr;
    QPushButton *m_loadMoreBtn = nullptr;
    QLabel *m_emptyLabel = nullptr;
    CornerSizeGrip *m_sizeGrip = nullptr;
    QTimer *m_searchDebounce = nullptr;
};

}  // namespace washi
