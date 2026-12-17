#include "splitter.h"

#include "core/mp3cutter.h"

#include <core/constants.h>
#include <core/engine/audioloader.h>
#include <core/scripting/scriptparser.h>

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QFutureWatcher>
#include <QMimeDatabase>
#include <QProcess>
#include <QtConcurrent/QtConcurrentRun>

#include <algorithm>
#include <map>
#include <set>

using namespace Qt::StringLiterals;

namespace CueSplitter {
namespace {
// fooyin's cue parser marks tracks from a cue sheet that just lists one already split file per track
constexpr auto CueSourceKindProperty = "_CUE_SOURCE_KIND";
constexpr auto IndividualFileKind    = "0";

std::optional<uint64_t> sectorProperty(const Fooyin::Track& track, const char* name)
{
    const auto properties = track.extraProperties();
    if(const auto* value = properties.find(QString::fromLatin1(name))) {
        bool ok{false};
        const uint64_t sector = value->toULongLong(&ok);
        if(ok) {
            return sector;
        }
    }
    return {};
}

uint64_t startSector(const Fooyin::Track& track)
{
    if(const auto sector = sectorProperty(track, Fooyin::Constants::CueIndex01Sector)) {
        return *sector;
    }
    // offset() is the sector in whole milliseconds, rounded down: round back to the nearest sector
    return ((track.offset() * 75) + 500) / 1000;
}

std::optional<uint64_t> endSector(const Fooyin::Track& track)
{
    return sectorProperty(track, Fooyin::Constants::CueEndSector);
}

QString describe(const Fooyin::Track& track)
{
    const QString title = track.title().isEmpty() ? QFileInfo{track.filepath()}.fileName() : track.title();
    return u"%1 (%2)"_s.arg(title, QFileInfo{track.filepath()}.fileName());
}

QString uniquePath(const QString& path, std::set<QString>& used)
{
    QString candidate = path;
    const QFileInfo info{path};
    for(int n{2}; used.contains(candidate); ++n) {
        candidate = info.dir().filePath(u"%1 (%2).%3"_s.arg(info.completeBaseName()).arg(n).arg(info.suffix()));
    }
    used.insert(candidate);
    return candidate;
}
} // namespace

SplitPlan buildPlan(const Fooyin::TrackList& tracks, const Config& config, const FolderChooser& chooseFolder)
{
    SplitPlan plan;

    Fooyin::TrackList selected;
    std::set<QString> seen;
    for(const Fooyin::Track& track : tracks) {
        if(!track.hasCue()) {
            plan.skipped.append(Splitter::tr("%1: not a cue sheet track").arg(describe(track)));
            continue;
        }
        if(track.isInArchive() || track.isRemote()) {
            plan.skipped.append(Splitter::tr("%1: not a local file").arg(describe(track)));
            continue;
        }
        const auto properties = track.extraProperties();
        if(const auto* kind = properties.find(QString::fromLatin1(CueSourceKindProperty));
           kind && *kind == QLatin1String{IndividualFileKind}) {
            plan.skipped.append(Splitter::tr("%1: already a file of its own").arg(describe(track)));
            continue;
        }
        if(outputModeFor(track.filepath()) == OutputMode::Unsupported) {
            plan.skipped.append(
                Splitter::tr("%1: only lossless sources (FLAC, WAV, APE, WavPack, TTA, AIFF) and MP3 are supported")
                    .arg(describe(track)));
            continue;
        }
        if(seen.insert(track.uniqueFilepath()).second) {
            selected.push_back(track);
        }
    }

    std::ranges::stable_sort(selected, [](const Fooyin::Track& a, const Fooyin::Track& b) {
        if(a.filepath() != b.filepath()) {
            return a.filepath() < b.filepath();
        }
        return startSector(a) < startSector(b);
    });

    Fooyin::ScriptParser parser;
    std::set<QString> used;
    std::map<QString, QString> chosenFolders;
    for(const Fooyin::Track& track : selected) {
        const OutputMode mode = outputModeFor(track.filepath());
        const QString dir     = QFileInfo{track.filepath()}.absolutePath();

        QString folder;
        if(chooseFolder) {
            auto chosen = chosenFolders.find(track.filepath());
            if(chosen == chosenFolders.end()) {
                const auto answer = chooseFolder(track);
                if(!answer) {
                    plan.tasks.clear();
                    plan.cancelled = true;
                    return plan;
                }
                chosen = chosenFolders.emplace(track.filepath(), *answer).first;
            }
            folder = chosen->second;
        }
        else if(!config.folderPattern.isEmpty()) {
            folder = parser.evaluate(config.folderPattern, track);
        }

        const QString name   = parser.evaluate(config.fileNamePattern, track);
        const QString output = outputPath(dir, folder, name, mode);

        if(QFileInfo{output}.absoluteFilePath() == QFileInfo{track.filepath()}.absoluteFilePath()) {
            plan.skipped.append(Splitter::tr("%1: the output would replace the source file").arg(describe(track)));
            continue;
        }

        plan.tasks.push_back({
            .track   = track,
            .segment = {
                .input           = track.filepath(),
                .output          = uniquePath(output, used),
                .mode            = mode,
                .startSector     = startSector(track),
                .endSector       = endSector(track),
                .sampleRate      = track.sampleRate() > 0 ? track.sampleRate() : 44100,
                .flacCompression = config.flacCompression,
            },
        });
    }

    return plan;
}

Splitter::Splitter(Config config, std::shared_ptr<Fooyin::AudioLoader> audioLoader, std::vector<SplitTask> tasks,
                   QObject* parent)
    : QObject{parent}
    , m_config{std::move(config)}
    , m_audioLoader{std::move(audioLoader)}
    , m_tasks{std::move(tasks)}
{ }

Splitter::~Splitter()
{
    if(m_process) {
        m_process->disconnect(this);
        m_process->kill();
        m_process->waitForFinished(3000);
        QFile::remove(m_partPath);
    }
}

int Splitter::count() const
{
    return static_cast<int>(m_tasks.size());
}

void Splitter::start()
{
    next();
}

void Splitter::cancel()
{
    m_cancelled = true;
    if(m_process) {
        m_process->kill();
    }
}

void Splitter::next()
{
    while(m_index < m_tasks.size() && !m_cancelled) {
        const SplitTask& task = m_tasks[m_index];
        Q_EMIT progressChanged(static_cast<int>(m_index), QFileInfo{task.segment.output}.fileName());

        if(!m_config.overwrite && QFileInfo::exists(task.segment.output)) {
            m_results.push_back({.output = task.segment.output, .error = {}, .skipped = true});
            ++m_index;
            continue;
        }
        if(!QFileInfo{task.segment.output}.absoluteDir().mkpath(u"."_s)) {
            m_results.push_back({.output = task.segment.output, .error = tr("Could not create the output folder")});
            ++m_index;
            continue;
        }

        // Write to a temporary name so a failed or cancelled run never leaves a half-written track behind
        m_partPath = task.segment.output + u".part"_s;

        if(task.segment.mode == OutputMode::Mp3) {
            runMp3(task);
            return;
        }

        Segment segment = task.segment;
        segment.output  = m_partPath;

        m_process = new QProcess(this);
        m_process->setProcessChannelMode(QProcess::SeparateChannels);
        QObject::connect(m_process, &QProcess::finished, this, [this](int exitCode, QProcess::ExitStatus status) {
            ffmpegFinished(exitCode, status == QProcess::CrashExit);
        });
        QObject::connect(m_process, &QProcess::errorOccurred, this, [this](QProcess::ProcessError error) {
            if(error == QProcess::FailedToStart) {
                ffmpegFinished(-1, true);
            }
        });
        m_process->start(m_config.ffmpegPath, ffmpegArguments(segment));
        return;
    }

    Q_EMIT progressChanged(static_cast<int>(m_index), {});
    Q_EMIT finished(m_results, m_cancelled);
}

void Splitter::runMp3(const SplitTask& task)
{
    const Segment& segment = task.segment;
    const uint64_t start   = sectorToSample(segment.startSector, segment.sampleRate);
    const std::optional<uint64_t> end
        = segment.endSector ? std::optional{sectorToSample(*segment.endSector, segment.sampleRate)} : std::nullopt;

    // Reading a large album file takes a moment, so keep it off the GUI thread
    auto* watcher = new QFutureWatcher<QString>(this);
    QObject::connect(watcher, &QFutureWatcher<QString>::finished, this, [this, watcher] {
        watcher->deleteLater();
        complete(watcher->result());
    });
    watcher->setFuture(QtConcurrent::run(
        [input = segment.input, part = m_partPath, start, end] { return cutMp3File(input, part, start, end); }));
}

void Splitter::ffmpegFinished(int exitCode, bool crashed)
{
    if(!m_process) {
        return;
    }
    QProcess* process = m_process;
    m_process.clear();
    process->deleteLater();

    if(m_cancelled || (!crashed && exitCode == 0)) {
        complete({});
        return;
    }

    QString error = QString::fromLocal8Bit(process->readAllStandardError()).trimmed();
    if(process->error() == QProcess::FailedToStart) {
        error = tr("Could not run ffmpeg (%1). Install ffmpeg or set its path in the Cue Splitter settings.")
                    .arg(m_config.ffmpegPath);
    }
    complete(error.isEmpty() ? tr("ffmpeg failed (exit code %1)").arg(exitCode) : error);
}

void Splitter::complete(const QString& error)
{
    const SplitTask& task = m_tasks[m_index];
    SplitResult result{.output = task.segment.output, .error = error, .skipped = false};

    if(m_cancelled) {
        QFile::remove(m_partPath);
        Q_EMIT finished(m_results, true);
        return;
    }

    if(!result.error.isEmpty()) {
        QFile::remove(m_partPath);
    }
    else {
        QFile::remove(task.segment.output);
        if(!QFile::rename(m_partPath, task.segment.output)) {
            result.error = tr("Could not rename %1").arg(m_partPath);
            QFile::remove(m_partPath);
        }
        else {
            result.error = finishFile(task);
        }
    }

    m_results.push_back(result);
    ++m_index;
    next();
}

QString Splitter::finishFile(const SplitTask& task) const
{
    // Same as fooyin's converter: the cue track's metadata, minus the cue-specific tags
    Fooyin::Track output{task.track};
    for(const auto& [tag, values] : task.track.extraTags()) {
        if(tag.compare(u"CUESHEET"_s, Qt::CaseInsensitive) == 0
           || tag.startsWith(u"CUE_TRACK"_s, Qt::CaseInsensitive)) {
            output.removeExtraTag(tag);
        }
    }
    // A track with a cue path is written back to the cue sheet, so make it an ordinary file track
    output.setCuePath({});
    output.setOffset(0);
    output.setFilePath(task.segment.output);

    if(!m_audioLoader->writeTrackMetadata(output, Fooyin::AudioReader::Metadata)) {
        return tr("The file was written, but its tags could not be");
    }

    if(m_config.copyCover) {
        Fooyin::TrackCovers covers;
        static const QMimeDatabase mimeDb;
        for(const auto type : {Fooyin::Track::Cover::Front, Fooyin::Track::Cover::Back, Fooyin::Track::Cover::Artist,
                               Fooyin::Track::Cover::Other}) {
            QByteArray data = m_audioLoader->readTrackCover(task.track, type);
            if(!data.isEmpty()) {
                covers.emplace(type, Fooyin::CoverImage{.mimeType = mimeDb.mimeTypeForData(data).name(),
                                                        .data     = std::move(data)});
            }
        }
        if(!covers.empty()
           && !m_audioLoader->writeTrackCover(Fooyin::Track{task.segment.output}, covers, Fooyin::AudioReader::None)) {
            return tr("The file was written, but its cover art could not be");
        }
    }
    return {};
}
} // namespace CueSplitter
