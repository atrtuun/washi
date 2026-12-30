#pragma once

#include <QFileDialog>
#include <QLabel>
#include <QPixmap>
#include <QString>
#include <QWidget>

#include <optional>
#include <utility>

namespace washi::file_picker {

QString formatFileSize(qint64 sizeBytes);
std::pair<QPixmap, QString> loadPreviewPixmap(const QString &path, int maxPx, double dpr);

class ImagePreviewFileDialog : public QFileDialog {
    Q_OBJECT
public:
    explicit ImagePreviewFileDialog(
        QWidget *parent = nullptr,
        const QString &title = QStringLiteral("Select Decorator Image"),
        const QString &startDir = {});

private slots:
    void updatePreview(const QString &path);

private:
    QFrame *m_previewPane = nullptr;
    QLabel *m_previewCanvas = nullptr;
    QLabel *m_previewMeta = nullptr;
};

QString chooseImageFile(
    QWidget *parent = nullptr,
    const QString &title = QStringLiteral("Select Decorator Image"),
    const QString &startDir = {});

}  // namespace washi::file_picker
