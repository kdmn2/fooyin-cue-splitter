#pragma once

#include "core/splitplan.h"
#include "settings.h"

#include <core/track.h>

#include <QObject>
#include <QPointer>

#include <memory>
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
};

/*!
 * Turns the selected tracks into split tasks. Only tracks that come from a cue sheet over one shared audio file
 * are used; tracks are sorted by file and position and each is used once.
 */
[[nodiscard]] SplitPlan buildPlan(const Fooyin::TrackList& tracks, const Config& config);

struct SplitResult
{
    QString output;
    //! Empty on success
    QString error;
    bool skipped{false};
};

//! Runs ffmpeg for each task in turn, then writes the track's tags with fooyin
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
    void taskFinished(int exitCode, bool crashed);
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
