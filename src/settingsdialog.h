#pragma once

#include "settings.h"

#include <QDialog>

class QCheckBox;
class QLineEdit;
class QSpinBox;

namespace Fooyin {
class SettingsManager;
}

namespace CueSplitter {
class SettingsDialog : public QDialog
{
    Q_OBJECT

public:
    explicit SettingsDialog(Fooyin::SettingsManager* settings, QWidget* parent = nullptr);

    void accept() override;

private:
    Fooyin::SettingsManager* m_settings;
    Config m_config;

    QLineEdit* m_ffmpeg;
    QCheckBox* m_askFolder;
    QLineEdit* m_folder;
    QLineEdit* m_fileName;
    QSpinBox* m_compression;
    QCheckBox* m_overwrite;
    QCheckBox* m_cover;
};
} // namespace CueSplitter
