#include "splitplan.h"

#include <QDir>
#include <QFileInfo>
#include <QRegularExpression>

using namespace Qt::StringLiterals;

namespace CueSplitter {
OutputMode outputModeFor(const QString& sourcePath)
{
    static const QStringList lossless{u"flac"_s, u"wav"_s, u"wave"_s, u"ape"_s, u"wv"_s,
                                      u"tta"_s,  u"aif"_s, u"aiff"_s, u"aifc"_s};
    const QString suffix = QFileInfo{sourcePath}.suffix().toLower();
    if(lossless.contains(suffix)) {
        return OutputMode::Flac;
    }
    if(suffix == "mp3"_L1) {
        return OutputMode::Mp3;
    }
    return OutputMode::Unsupported;
}

QString extensionFor(OutputMode mode)
{
    switch(mode) {
        case OutputMode::Flac:
            return u"flac"_s;
        case OutputMode::Mp3:
            return u"mp3"_s;
        case OutputMode::Unsupported:
            break;
    }
    return {};
}

uint64_t sectorToSample(uint64_t sector, int sampleRate)
{
    const auto rate = static_cast<uint64_t>(sampleRate);
    return ((sector * rate) + 37) / 75;
}

QStringList ffmpegArguments(const Segment& segment)
{
    // Sample-exact: trim the decoded audio by sample number
    QString trim = u"atrim=start_sample=%1"_s.arg(sectorToSample(segment.startSector, segment.sampleRate));
    if(segment.endSector) {
        trim += u":end_sample=%1"_s.arg(sectorToSample(*segment.endSector, segment.sampleRate));
    }

    return {u"-nostdin"_s,      u"-hide_banner"_s,  u"-loglevel"_s, u"error"_s,
            u"-y"_s,            u"-i"_s,            segment.input,  u"-map"_s,
            u"0:a:0"_s,         u"-map_metadata"_s, u"-1"_s,        u"-map_chapters"_s,
            u"-1"_s,            u"-fflags"_s,       u"+bitexact"_s, u"-af"_s,
            trim + u",asetpts=PTS-STARTPTS"_s,      u"-c:a"_s,      u"flac"_s,
            u"-compression_level"_s, QString::number(segment.flacCompression),
            u"-f"_s,            u"flac"_s,          segment.output};
}

QString sanitiseFileName(const QString& name)
{
    static const QRegularExpression invalid{uR"([\\/:*?"<>|\x00-\x1f])"_s};
    QString result = name;
    result.replace(invalid, u"_"_s);
    result = result.trimmed();
    // Trailing dots and spaces are dropped by Windows file systems
    while(result.endsWith(u'.') || result.endsWith(u' ')) {
        result.chop(1);
    }
    if(result.isEmpty() || result == ".."_L1) {
        result = u"_"_s;
    }
    return result;
}

QString outputPath(const QString& sourceDir, const QString& folder, const QString& fileName, OutputMode mode)
{
    QString base = sourceDir;
    if(const QString trimmed = folder.trimmed(); !trimmed.isEmpty()) {
        base = QDir::isAbsolutePath(trimmed) ? trimmed : QDir{sourceDir}.filePath(trimmed);
    }

    QStringList parts;
    for(const QString& part : fileName.split(u'/', Qt::SkipEmptyParts)) {
        parts.append(sanitiseFileName(part));
    }
    if(parts.isEmpty()) {
        parts.append(u"_"_s);
    }

    return QDir::cleanPath(QDir{base}.filePath(parts.join(u'/'))) + u'.' + extensionFor(mode);
}
} // namespace CueSplitter
