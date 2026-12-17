#pragma once

#include "core/splitplan.h"
#include "settings.h"

#include <core/track.h>

#include <QObject>
#include <QPointer>

#include <functional>
#include <memory>
#include <optional>
#include <vector>

class QProcess;

namespace Fooyin {
class AudioLoader;
}

namespace CueSplitter {
//! One cue track to write as its own file
struct SplitTask
{
    Fooyin::Track track;
    Segment segment;
};

struct SplitPlan
{
    std::vector<SplitTask> tasks;
    //! Selected tracks that can't be split, with the reason
    QStringList skipped;
    //! The user cancelled choosing an output folder
    bool cancelled{false};
};

//! Asked once per source file with its first track; returns the output folder, or nothing to cancel
using FolderChooser = std::function<std::optional<QString>(const Fooyin::Track& track)>;

/*!
 * Turns the selected tracks into split tasks. Only tracks that come from a cue sheet over one shared audio file
 * are used; tracks are sorted by file and position and each is used once.
 */
[[nodiscard]] SplitPlan buildPlan(const Fooyin::TrackList& tracks, const Config& config,
                                  const FolderChooser& chooseFolder = {});

struct SplitResult
{
    QString output;
    //! Empty on success
    QString error;
    bool skipped{false};
};

//! Writes each task in turn (FLAC with ffmpeg, MP3 in-process), then the track's tags and pictures with fooyin
class Splitter : public QObject
{
    Q_OBJECT

public:
    Splitter(Config config, std::shared_ptr<Fooyin::AudioLoader> audioLoader, std::vector<SplitTask> tasks,
             QObject* parent = nullptr);
    ~Splitter() override;

    void start();
    void cancel();

    [[nodiscard]] int count() const;

Q_SIGNALS:
    void progressChanged(int done, const QString& current);
    void finished(const std::vector<SplitResult>& results, bool cancelled);

private:
    void next();
    void runMp3(const SplitTask& task);
    void ffmpegFinished(int exitCode, bool crashed);
    void complete(const QString& error);
    [[nodiscard]] QString finishFile(const SplitTask& task) const;

    Config m_config;
    std::shared_ptr<Fooyin::AudioLoader> m_audioLoader;
    std::vector<SplitTask> m_tasks;
    std::vector<SplitResult> m_results;
    size_t m_index{0};
    QPointer<QProcess> m_process;
    QString m_partPath;
    bool m_cancelled{false};
};
} // namespace CueSplitter
