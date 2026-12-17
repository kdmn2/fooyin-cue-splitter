#pragma once

#include <core/plugins/coreplugin.h>
#include <core/plugins/plugin.h>
#include <core/track.h>
#include <gui/plugins/guiplugin.h>
#include <gui/plugins/pluginconfigguiplugin.h>

#include <QObject>
#include <QPointer>

#include <memory>

class QAction;
class QDialog;
class QWidget;

namespace Fooyin {
class AudioLoader;
class SettingsManager;
class TrackSelectionController;
} // namespace Fooyin

namespace CueSplitter {
class Splitter;

class CueSplitterPlugin : public QObject,
                          public Fooyin::Plugin,
                          public Fooyin::CorePlugin,
                          public Fooyin::GuiPlugin,
                          public Fooyin::PluginConfigGuiPlugin
{
    Q_OBJECT
    Q_PLUGIN_METADATA(IID FOOYIN_PLUGIN_IID FILE "cuesplitter.json")
    Q_INTERFACES(Fooyin::Plugin Fooyin::CorePlugin Fooyin::GuiPlugin Fooyin::PluginConfigGuiPlugin)

public:
    CueSplitterPlugin();
    ~CueSplitterPlugin() override;

    void initialise(const Fooyin::CorePluginContext& context) override;
    void initialise(const Fooyin::GuiPluginContext& context) override;
    [[nodiscard]] std::unique_ptr<Fooyin::PluginSettingsProvider> settingsProvider() const override;

private:
    [[nodiscard]] QDialog* createSettingsDialog(QWidget* parent) const;
    void split();

    Fooyin::SettingsManager* m_settings{nullptr};
    std::shared_ptr<Fooyin::AudioLoader> m_audioLoader;
    Fooyin::TrackSelectionController* m_trackSelection{nullptr};
    QAction* m_splitAction{nullptr};
    QPointer<Splitter> m_splitter;
};
} // namespace CueSplitter
