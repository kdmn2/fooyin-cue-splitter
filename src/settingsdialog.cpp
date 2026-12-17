#include "settingsdialog.h"

#include <QCheckBox>
#include <QDialogButtonBox>
#include <QFileDialog>
#include <QFileInfo>
#include <QFormLayout>
#include <QHBoxLayout>
#include <QLabel>
#include <QLineEdit>
#include <QPushButton>
#include <QSpinBox>
#include <QStandardPaths>
#include <QVBoxLayout>

using namespace Qt::StringLiterals;

namespace CueSplitter {
SettingsDialog::SettingsDialog(Fooyin::SettingsManager* settings, QWidget* parent)
    : QDialog{parent}
    , m_settings{settings}
    , m_config{loadConfig(*settings)}
    , m_ffmpeg{new QLineEdit(m_config.ffmpegPath, this)}
    , m_folder{new QLineEdit(m_config.folderPattern, this)}
    , m_fileName{new QLineEdit(m_config.fileNamePattern, this)}
    , m_compression{new QSpinBox(this)}
    , m_overwrite{new QCheckBox(tr("Overwrite existing files"), this)}
    , m_cover{new QCheckBox(tr("Copy embedded cover art"), this)}
{
    setWindowTitle(tr("Cue Splitter Settings"));

    auto* browse = new QPushButton(tr("Browse…"), this);
    QObject::connect(browse, &QPushButton::clicked, this, [this] {
        const QString path = QFileDialog::getOpenFileName(this, tr("ffmpeg executable"));
        if(!path.isEmpty()) {
            m_ffmpeg->setText(path);
        }
    });
    auto* status = new QLabel(this);
    const auto check = [this, status] {
        const QString program = m_ffmpeg->text().trimmed();
        const QString found   = QStandardPaths::findExecutable(program);
        status->setText(!found.isEmpty() || QFileInfo{program}.isExecutable()
                            ? tr("Found: %1").arg(found.isEmpty() ? program : found)
                            : tr("<b>Not found.</b> Install ffmpeg or give its full path."));
    };
    QObject::connect(m_ffmpeg, &QLineEdit::textChanged, this, check);
    check();

    auto* ffmpegRow = new QHBoxLayout();
    ffmpegRow->addWidget(m_ffmpeg);
    ffmpegRow->addWidget(browse);

    m_folder->setPlaceholderText(tr("Same folder as the album file"));
    m_compression->setRange(0, 8);
    m_compression->setValue(m_config.flacCompression);
    m_overwrite->setChecked(m_config.overwrite);
    m_cover->setChecked(m_config.copyCover);

    auto* help = new QLabel(
        tr("Folder and file name use fooyin's title formatting, e.g. <code>%album%</code> or "
           "<code>$num(%track%,2). %artist% - %title%</code>. A relative folder is created below the album "
           "file's folder; a '/' in the file name creates subfolders.<br><br>"
           "Lossless sources (FLAC, WAV, APE, WavPack, TTA, AIFF) are written as FLAC, sample-exact and "
           "losslessly. MP3 frames are copied without re-encoding, so each cut falls on an MP3 frame boundary "
           "(within about 26 ms)."),
        this);
    help->setWordWrap(true);
    help->setTextFormat(Qt::RichText);

    auto* form = new QFormLayout();
    form->addRow(tr("ffmpeg:"), ffmpegRow);
    form->addRow(QString{}, status);
    form->addRow(tr("Output folder:"), m_folder);
    form->addRow(tr("File name:"), m_fileName);
    form->addRow(tr("FLAC compression level:"), m_compression);
    form->addRow(m_overwrite);
    form->addRow(m_cover);

    auto* buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel, this);
    QObject::connect(buttons, &QDialogButtonBox::accepted, this, &SettingsDialog::accept);
    QObject::connect(buttons, &QDialogButtonBox::rejected, this, &QDialog::reject);

    auto* layout = new QVBoxLayout(this);
    layout->addLayout(form);
    layout->addWidget(help);
    layout->addStretch();
    layout->addWidget(buttons);
    resize(620, 380);
}

void SettingsDialog::accept()
{
    m_config.ffmpegPath      = m_ffmpeg->text().trimmed();
    m_config.folderPattern   = m_folder->text().trimmed();
    m_config.fileNamePattern = m_fileName->text().trimmed();
    m_config.flacCompression = m_compression->value();
    m_config.overwrite       = m_overwrite->isChecked();
    m_config.copyCover       = m_cover->isChecked();
    saveConfig(*m_settings, m_config);
    QDialog::accept();
}
} // namespace CueSplitter
