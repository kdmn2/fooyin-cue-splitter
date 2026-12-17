#pragma once

#include <QString>

namespace Fooyin {
class SettingsManager;
}

namespace CueSplitter {
struct Config
{
    //! ffmpeg executable: a name looked up in PATH, or a full path
    QString ffmpegPath{QStringLiteral("ffmpeg")};
    //! Ask for the output folder of each album, starting in the album's folder; folderPattern is then unused
    bool askFolder{false};
    //! fooyin script; empty = the source file's folder, relative = below it
    QString folderPattern;
    //! fooyin script for the file name without extension; '/' makes subfolders
    QString fileNamePattern{QStringLiteral("$num(%track%,2). %title%")};
    bool overwrite{false};
    bool copyCover{true};
    //! FLAC compression level 0-8
    int flacCompression{5};
};

[[nodiscard]] Config loadConfig(const Fooyin::SettingsManager& settings);
void saveConfig(Fooyin::SettingsManager& settings, const Config& config);
} // namespace CueSplitter
