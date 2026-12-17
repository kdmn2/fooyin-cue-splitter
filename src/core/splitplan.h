#pragma once

#include <QString>
#include <QStringList>

#include <cstdint>
#include <optional>

namespace CueSplitter {
//! How a source file is cut
enum class OutputMode : uint8_t
{
    Unsupported = 0,
    //! Lossless source, decoded and re-encoded to FLAC: sample-exact and bit-exact
    Flac,
    //! MP3 source, frames copied without re-encoding: cuts snap to MP3 frames
    Mp3Copy,
};

[[nodiscard]] OutputMode outputModeFor(const QString& sourcePath);
[[nodiscard]] QString extensionFor(OutputMode mode);

//! CD sectors (1/75 s, the unit of cue INDEX times) to sample frames, rounded to the nearest sample
[[nodiscard]] uint64_t sectorToSample(uint64_t sector, int sampleRate);
//! CD sectors to seconds as an exact decimal string for ffmpeg, e.g. 76 -> "1.013333"
[[nodiscard]] QString sectorToSeconds(uint64_t sector);

//! One output file
struct Segment
{
    QString input;
    QString output;
    OutputMode mode{OutputMode::Unsupported};
    uint64_t startSector{0};
    //! Empty for the last track in a file: cut to the end
    std::optional<uint64_t> endSector;
    int sampleRate{44100};
    int flacCompression{5};
    bool copyCover{true};
};

//! ffmpeg arguments that write @p segment's output, without tags (they are written afterwards by fooyin)
[[nodiscard]] QStringList ffmpegArguments(const Segment& segment);

//! Replaces characters that are invalid in file names on common file systems
[[nodiscard]] QString sanitiseFileName(const QString& name);
/*!
 * Builds the output path.
 * @p folder is evaluated already; empty means the source folder, relative paths are relative to it.
 * @p fileName may contain '/' to create subfolders; each part is sanitised.
 */
[[nodiscard]] QString outputPath(const QString& sourceDir, const QString& folder, const QString& fileName,
                                 OutputMode mode);
} // namespace CueSplitter
