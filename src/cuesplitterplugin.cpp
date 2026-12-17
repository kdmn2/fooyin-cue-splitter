#include "cuesplitterplugin.h"

#include "settingsdialog.h"
#include "splitter.h"

#include <core/engine/audioloader.h>
#include <core/plugins/coreplugincontext.h>
#include <gui/guiconstants.h>
#include <gui/plugins/guiplugincontext.h>
#include <gui/trackselectioncontroller.h>
#include <utils/actions/actionmanager.h>
#include <utils/actions/command.h>
#include <utils/settings/settingsmanager.h>
#include <utils/utils.h>

#include <QAction>
#include <QDialog>
#include <QFileDialog>
#include <QFileInfo>
#include <QMainWindow>
#include <QMenu>
#include <QMessageBox>
#include <QProgressDialog>

#include <algorithm>

using namespace Qt::StringLiterals;

namespace CueSplitter {
namespace {
class SettingsProvider : public Fooyin::PluginSettingsProvider
{
public:
    explicit SettingsProvider(std::function<QDialog*(QWidget*)> create)
        : m_create{std::move(create)}
    { }

protected:
    QDialog* createSettings(QWidget* parent) override
    {
        return m_create(parent);
    }

private:
    std::function<QDialog*(QWidget*)> m_create;
};

constexpr int MaxListed = 15;

QString listed(const QStringList& lines)
{
    QStringList shown = lines.mid(0, MaxListed);
    if(lines.size() > MaxListed) {
        shown.append(CueSplitterPlugin::tr("…and %n more", nullptr, static_cast<int>(lines.size() - MaxListed)));
    }
    return shown.join(u"\n"_s);
}
} // namespace

CueSplitterPlugin::CueSplitterPlugin()  = default;
CueSplitterPlugin::~CueSplitterPlugin() = default;

void CueSplitterPlugin::initialise(const Fooyin::CorePluginContext& context)
{
    m_settings    = context.settingsManager;
    m_audioLoader = context.audioLoader;
}

void CueSplitterPlugin::initialise(const Fooyin::GuiPluginContext& context)
{
    m_trackSelection = context.trackSelection;

    m_splitAction = new QAction(tr("Split cue sheet into files…"), this);
    m_splitAction->setStatusTip(tr("Write each selected cue sheet track to its own audio file"));
    QObject::connect(m_splitAction, &QAction::triggered, this, &CueSplitterPlugin::split);

    auto* command = context.actionManager->registerAction(m_splitAction, Fooyin::Id{"Utilities.CueSplitter.Split"});
    command->setDescription(tr("Cue Splitter: split cue sheet into files"));
    command->setCategories({tr("Utilities"), tr("Cue Splitter")});
    m_trackSelection->setSelectionActionValidator(command->action(), [this](const Fooyin::TrackSelection& sel) {
        return !m_splitter && std::ranges::any_of(sel.tracks, [](const Fooyin::Track& t) { return t.hasCue(); });
    });

    namespace Menus = Fooyin::Constants::Menus::Context;
    m_trackSelection->registerTrackContextSubmenu(this, Fooyin::TrackContextMenuArea::Track, Menus::TrackSelection,
                                                  Menus::Utilities, tr("Utilities"));
    m_trackSelection->registerTrackContextAction(
        this, Fooyin::TrackContextMenuArea::Track, Menus::Utilities, "Fooyin.Menu.Utilities.CueSplitter",
        m_splitAction->text(), [this](QMenu* menu, const Fooyin::TrackSelection& sel) {
            m_splitAction->setEnabled(m_trackSelection->selectionActionEnabled(m_splitAction, sel).value_or(true));
            menu->addAction(m_splitAction);
        });
}

std::unique_ptr<Fooyin::PluginSettingsProvider> CueSplitterPlugin::settingsProvider() const
{
    return std::make_unique<SettingsProvider>([this](QWidget* parent) { return createSettingsDialog(parent); });
}

QDialog* CueSplitterPlugin::createSettingsDialog(QWidget* parent) const
{
    return new SettingsDialog(m_settings, parent);
}

void CueSplitterPlugin::split()
{
    if(m_splitter) {
        return;
    }
    const auto* selection = m_trackSelection->selectedSelection();
    if(!selection) {
        return;
    }

    auto* window                   = Fooyin::Utils::getMainWindow();
    const Config config            = loadConfig(*m_settings);
    const Fooyin::TrackList tracks = selection->tracks;

    FolderChooser chooseFolder;
    if(config.askFolder) {
        chooseFolder = [window](const Fooyin::Track& track) -> std::optional<QString> {
            const QFileInfo source{track.filepath()};
            const QString album = track.album().isEmpty() ? source.fileName() : track.album();
            QString folder
                = QFileDialog::getExistingDirectory(window, tr("Output folder for %1").arg(album), source.absolutePath());
            if(folder.isEmpty()) {
                return {};
            }
            return folder;
        };
    }

    SplitPlan plan = buildPlan(tracks, config, chooseFolder);
    if(plan.cancelled) {
        return;
    }
    if(plan.tasks.empty()) {
        QMessageBox::information(window, tr("Cue Splitter"),
                                 tr("None of the selected tracks can be split.") + u"\n\n"_s + listed(plan.skipped));
        return;
    }

    const auto total = static_cast<int>(plan.tasks.size());
    m_splitter       = new Splitter(config, m_audioLoader, std::move(plan.tasks), this);

    QPointer<QProgressDialog> progress = new QProgressDialog(tr("Splitting…"), tr("Cancel"), 0, total, window);
    progress->setWindowTitle(tr("Cue Splitter"));
    progress->setAttribute(Qt::WA_DeleteOnClose);
    progress->setMinimumDuration(0);
    progress->setAutoClose(false);
    progress->setAutoReset(false);

    QObject::connect(progress, &QProgressDialog::canceled, m_splitter, &Splitter::cancel);
    QObject::connect(m_splitter, &Splitter::progressChanged, progress, [progress, total](int done, const QString& name) {
        progress->setValue(done);
        if(!name.isEmpty()) {
            progress->setLabelText(tr("Writing %1 (%2 of %3)").arg(name).arg(done + 1).arg(total));
        }
    });
    QObject::connect(
        m_splitter, &Splitter::finished, this,
        [this, progress, window, skippedTracks = plan.skipped](const std::vector<SplitResult>& results,
                                                               bool cancelled) {
            if(progress) {
                progress->close();
            }
            m_splitter->deleteLater();

            QStringList written;
            QStringList existing;
            QStringList failed;
            for(const SplitResult& result : results) {
                if(result.skipped) {
                    existing.append(result.output);
                }
                else if(!result.error.isEmpty()) {
                    failed.append(u"%1: %2"_s.arg(result.output, result.error));
                }
                else {
                    written.append(result.output);
                }
            }

            QString text = cancelled ? tr("Cancelled after writing %n file(s).", nullptr, written.size())
                                     : tr("Wrote %n file(s).", nullptr, written.size());
            if(!existing.empty()) {
                text += u"\n\n"_s + tr("Skipped, the file already exists:") + u"\n"_s + listed(existing);
            }
            if(!skippedTracks.empty()) {
                text += u"\n\n"_s + tr("Not split:") + u"\n"_s + listed(skippedTracks);
            }
            if(!failed.empty()) {
                text += u"\n\n"_s + tr("Failed:") + u"\n"_s + listed(failed);
                QMessageBox::warning(window, tr("Cue Splitter"), text);
            }
            else {
                QMessageBox::information(window, tr("Cue Splitter"), text);
            }
        });

    m_splitter->start();
}
} // namespace CueSplitter
