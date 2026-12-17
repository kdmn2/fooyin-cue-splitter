#include "settings.h"

#include <utils/settings/settingsmanager.h>

#include <algorithm>

using namespace Qt::StringLiterals;

namespace CueSplitter {
namespace {
//! Calls fn(key, member) for every stored option
template <typename ConfigType, typename Fn>
void forEachOption(ConfigType& c, const Fn& fn)
{
    fn(u"CueSplitter/FfmpegPath"_s, c.ffmpegPath);
    fn(u"CueSplitter/AskFolder"_s, c.askFolder);
    fn(u"CueSplitter/FolderPattern"_s, c.folderPattern);
    fn(u"CueSplitter/FileNamePattern"_s, c.fileNamePattern);
    fn(u"CueSplitter/Overwrite"_s, c.overwrite);
    fn(u"CueSplitter/CopyCover"_s, c.copyCover);
    fn(u"CueSplitter/FlacCompression"_s, c.flacCompression);
}
} // namespace

Config loadConfig(const Fooyin::SettingsManager& settings)
{
    Config config;
    forEachOption(config, [&settings](const QString& key, auto& value) {
        using Type = std::remove_reference_t<decltype(value)>;
        value      = settings.fileValue(key, QVariant::fromValue(value)).template value<Type>();
    });
    if(config.ffmpegPath.trimmed().isEmpty()) {
        config.ffmpegPath = Config{}.ffmpegPath;
    }
    if(config.fileNamePattern.trimmed().isEmpty()) {
        config.fileNamePattern = Config{}.fileNamePattern;
    }
    config.flacCompression = std::clamp(config.flacCompression, 0, 8);
    return config;
}

void saveConfig(Fooyin::SettingsManager& settings, const Config& config)
{
    forEachOption(config, [&settings](const QString& key, const auto& value) {
        settings.fileSet(key, QVariant::fromValue(value));
    });
}
} // namespace CueSplitter
