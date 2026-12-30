#include "AppSettings.h"
#include "ShortcutPreferences.h"
#include <stdexcept>
namespace sonicator {
namespace
{
// One process-wide test folder, set once by the test runner. A component that asks for "the"
// settings file is given a fresh child, never the live file.
juce::File& testSettingsDirectoryStorage()
{
    static juce::File directory;
    return directory;
}
}
juce::File AppSettings::defaultSettingsFile()
{
    return juce::File::getSpecialLocation(juce::File::userApplicationDataDirectory)
        .getChildFile("Sonicator/settings.json");
}
void AppSettings::setTestSettingsDirectory(const juce::File& directory)
{
    testSettingsDirectoryStorage() = directory;
}
juce::File AppSettings::testSettingsDirectory()
{
    return testSettingsDirectoryStorage();
}
juce::File AppSettings::nextUiSettingsFile()
{
    const auto directory = testSettingsDirectory();
    if (directory == juce::File()) return defaultSettingsFile();
    return directory.getNonexistentChildFile("settings", ".json");
}
namespace
{
// Missing or absurd values fall back to the defaults instead of shrinking a panel to nothing.
void applyLayoutPreferences(PanelLayoutPreferences& layout, const juce::var& value)
{
    const auto* object = value.getDynamicObject();
    if (object == nullptr) return;
    auto readInt = [object](const char* name, int fallback, int minimum, int maximum)
    {
        const auto property = object->getProperty(name);
        if (! property.isInt() && ! property.isInt64() && ! property.isDouble()) return fallback;
        const auto number = (int) property;
        return number >= minimum && number <= maximum ? number : fallback;
    };
    layout.foldersWidth = readInt("foldersWidth", 0, 0, 4000);
    layout.analysisWidth = readInt("analysisWidth", 0, 0, 4000);
    layout.previewHeight = readInt("previewHeight", layout.previewHeight, 120, 2000);
    layout.favoritesHeight = readInt("favoritesHeight", layout.favoritesHeight, 60, 2000);
}
juce::var layoutPreferencesToVar(const PanelLayoutPreferences& layout)
{
    auto* object = new juce::DynamicObject();
    object->setProperty("foldersWidth", layout.foldersWidth);
    object->setProperty("analysisWidth", layout.analysisWidth);
    object->setProperty("previewHeight", layout.previewHeight);
    object->setProperty("favoritesHeight", layout.favoritesHeight);
    return juce::var(object);
}
// The dock's own proportions and search history. Values outside a sane range fall back to the
// defaults rather than collapsing a block to nothing on the next launch.
void applyReasonicatorLayout(ReasonicatorLayout& layout, const juce::var& value)
{
    const auto* object = value.getDynamicObject();
    if (object == nullptr) return;
    auto readInt = [object](const char* name, int fallback, int minimum, int maximum)
    {
        const auto property = object->getProperty(name);
        if (! property.isInt() && ! property.isInt64() && ! property.isDouble()) return fallback;
        const auto number = (int) property;
        return number >= minimum && number <= maximum ? number : fallback;
    };
    layout.treeHeight = readInt("treeHeight", layout.treeHeight, 60, 4000);
    layout.previewHeight = readInt("previewHeight", layout.previewHeight, 90, 4000);
    layout.dockLeft = (bool) object->getProperty("dockLeft");
    layout.autoPlay = (bool) object->getProperty("autoPlay");
    layout.hideEmpty = (bool) object->getProperty("hideEmpty");
    const auto showMetadata = object->getProperty("showMetadata");
    if (showMetadata.isBool()) layout.showMetadata = (bool) showMetadata;
    const auto volume = object->getProperty("previewVolumeDb");
    if (volume.isDouble() || volume.isInt() || volume.isInt64())
    {
        const auto db = (double) volume;
        if (db >= -60.0 && db <= 0.0) layout.previewVolumeDb = db;
    }
    if (const auto* history = object->getProperty("searchHistory").getArray())
    {
        layout.searchHistory.clearQuick();
        for (const auto& entry : *history)
            if (layout.searchHistory.size() < 20)
            {
                const auto text = entry.toString();
                if (text.isNotEmpty()) layout.searchHistory.add(text);
            }
    }
}
juce::var reasonicatorLayoutToVar(const ReasonicatorLayout& layout)
{
    auto* object = new juce::DynamicObject();
    object->setProperty("treeHeight", layout.treeHeight);
    object->setProperty("previewHeight", layout.previewHeight);
    object->setProperty("dockLeft", layout.dockLeft);
    object->setProperty("autoPlay", layout.autoPlay);
    object->setProperty("hideEmpty", layout.hideEmpty);
    object->setProperty("showMetadata", layout.showMetadata);
    object->setProperty("previewVolumeDb", layout.previewVolumeDb);
    juce::Array<juce::var> history;
    for (int i = 0; i < juce::jmin(20, layout.searchHistory.size()); ++i)
        history.add(layout.searchHistory[i]);
    object->setProperty("searchHistory", history);
    return juce::var(object);
}
}
juce::String AppSettings::defaultContributionEndpoint()
{
    return "https://contribute.sampledicer.pro";
}
juce::String AppSettings::themeToString(ThemeMode theme)
{
    switch (theme)
    {
        case ThemeMode::Dark: return "dark";
        case ThemeMode::Light: return "light";
        case ThemeMode::System:
        default: return "system";
    }
}
ThemeMode AppSettings::themeFromString(const juce::String& value)
{
    if (value.equalsIgnoreCase("dark")) return ThemeMode::Dark;
    if (value.equalsIgnoreCase("light")) return ThemeMode::Light;
    return ThemeMode::System;
}
int AppSettings::clampScale(int value)
{
    return value >= 75 && value <= 200 ? value : 100;
}
SettingsStore::SettingsStore(juce::File file) : path(std::move(file)) {}
AppSettings SettingsStore::load() const
{
    AppSettings settings;
    if (! path.existsAsFile()) return settings;
    const auto parsed = juce::JSON::parse(path.loadFileAsString());
    const auto* object = parsed.getDynamicObject();
    if (object == nullptr) return settings;
    settings.theme = AppSettings::themeFromString(object->getProperty("theme").toString());
    settings.scalePercent = AppSettings::clampScale((int) object->getProperty("scale"));
    const auto language = object->getProperty("language").toString();
    if (language.isNotEmpty()) settings.language = language;
    const int pageSize = (int) object->getProperty("pageSize");
    settings.pageSize = (pageSize == 100 || pageSize == 1000 || pageSize == 10000 || pageSize == 0)
        ? pageSize : 10000;
    settings.databasePath = object->getProperty("database").toString();
    const auto hide = object->getProperty("hideEmpty");
    settings.hideEmpty = hide.isBool() ? (bool) hide : true;
    const auto cloud = object->getProperty("cloudView");
    settings.cloudView = cloud.isBool() ? (bool) cloud : false;
    settings.lastFolder = object->getProperty("lastFolder").toString();
    settings.lastSamplePath = object->getProperty("lastSamplePath").toString();
    auto readBool = [object](const char* key, bool fallback)
    {
        const auto value = object->getProperty(key);
        return value.isBool() ? (bool) value : fallback;
    };
    settings.midiPreview = readBool("midiPreview", settings.midiPreview);
    settings.showIgnored = readBool("showIgnored", settings.showIgnored);
    settings.showLoops = readBool("showLoops", settings.showLoops);
    settings.showOneShots = readBool("showOneShots", settings.showOneShots);
    settings.searchHistoryOnClick = readBool("searchHistoryOnClick", settings.searchHistoryOnClick);
    settings.ignoreSymlinks = readBool("ignoreSymlinks", settings.ignoreSymlinks);
    settings.roundTagMenu = readBool("roundTagMenu", settings.roundTagMenu);
    settings.soundDesignEnabled = readBool("soundDesignEnabled", settings.soundDesignEnabled);
    settings.reduceMotion = readBool("reduceMotion", settings.reduceMotion);
    settings.reasonPacksAdded = readBool("reasonPacksAdded", settings.reasonPacksAdded);
    settings.abletonPacksAdded = readBool("abletonPacksAdded", settings.abletonPacksAdded);
    auto readNumber = [object](const char* key, double fallback)
    {
        const auto value = object->getProperty(key);
        return (value.isDouble() || value.isInt() || value.isInt64()) ? (double) value : fallback;
    };
    settings.splitThresholdDb = juce::jlimit(-80.0, -20.0,
        readNumber("splitThreshold", settings.splitThresholdDb));
    settings.splitMinSilenceMs = (int) juce::jlimit(50.0, 2000.0,
        readNumber("splitMinSilence", (double) settings.splitMinSilenceMs));
    settings.splitMinPartMs = (int) juce::jlimit(20.0, 2000.0,
        readNumber("splitMinPart", (double) settings.splitMinPartMs));
    settings.splitSameFolder = readBool("splitSameFolder", settings.splitSameFolder);
    settings.splitMoveToTrash = readBool("splitMoveToTrash", settings.splitMoveToTrash);
    settings.splitNormalize = readBool("splitNormalize", settings.splitNormalize);
    settings.extractSameFolder = readBool("extractSameFolder", settings.extractSameFolder);
    settings.extractNormalize = readBool("extractNormalize", settings.extractNormalize);
    settings.extractTuneToSong = readBool("extractTuneToSong", settings.extractTuneToSong);
    settings.extractOutputFolder = object->getProperty("extractOutputFolder").toString();
    settings.skipSilence = readBool("skipSilence", settings.skipSilence);
    settings.snapToZeroCrossing = readBool("snapToZeroCrossing", settings.snapToZeroCrossing);
    settings.autoPreview = readBool("autoPreview", settings.autoPreview);
    settings.loopPreview = readBool("loopPreview", settings.loopPreview);
    settings.rexGate = readBool("rexGate", settings.rexGate);
    settings.spectrumView = readBool("spectrumView", settings.spectrumView);
    settings.spectrumLogScale = readBool("spectrumLogScale", settings.spectrumLogScale);
    settings.spectralCache = readBool("spectralCache", settings.spectralCache);
    settings.autoSmartAnalysis = readBool("autoSmartAnalysis", settings.autoSmartAnalysis);
    const auto mode = object->getProperty("analysisLoad");
    const auto workers = object->getProperty("customWorkers");
    if (mode.isInt() && (int)mode >= 1 && (int)mode <= (int) AppSettings::Load::Unlimited)
        settings.analysisLoad = static_cast<AppSettings::Load>((int)mode);
    // 0.11.0 could save Unlimited without ever showing the CPU warning.
    if (settings.analysisLoad == AppSettings::Load::Unlimited && !readBool("unlimitedConfirmed", false))
        settings.analysisLoad = AppSettings::Load::Balanced;
    if (workers.isInt() && (int)workers >= 1 && (int)workers <= 8)
        settings.customWorkers = (int)workers;
    const auto limit = object->getProperty("spectraLimitGB");
    if (limit.isInt() && (int)limit >= 1 && (int)limit <= 4096)
        settings.spectraLimitGB = (int)limit;
    settings.automaticCrashReports = readBool("automaticCrashReports", false);
    settings.spectraFolder = object->getProperty("spectraFolder").toString();
    settings.alwaysOverwriteOriginalFiles = readBool("alwaysOverwriteOriginalFiles",
                                                    settings.alwaysOverwriteOriginalFiles);
    settings.confirmPermanentDeletion = readBool("confirmPermanentDeletion", settings.confirmPermanentDeletion);
    settings.overwriteOriginalDisposal = files::disposalPolicyFromString(
        object->getProperty("overwriteOriginalDisposal").toString(),
        settings.overwriteOriginalDisposal);
    settings.contributeTrainingData = readBool("contributeTrainingData", settings.contributeTrainingData);
    settings.contributionConsentVersion = (int) juce::jlimit(0.0, 100.0,
        readNumber("contributionConsentVersion", (double) settings.contributionConsentVersion));
    settings.contributionInstallId = object->getProperty("contributionInstallId").toString().trim();
    settings.contributionEndpoint = object->getProperty("contributionEndpoint").toString().trim();
    if (! settings.contributionEndpoint.startsWith("https://"))
        settings.contributionEndpoint = AppSettings::defaultContributionEndpoint();
    if (const auto* history = object->getProperty("searchHistory").getArray())
        for (const auto& entry : *history)
            if (settings.searchHistory.size() < 10)
            {
                const auto text = entry.toString();
                if (text.isNotEmpty()) settings.searchHistory.add(text);
            }
    if (const auto* favorites = object->getProperty("favoriteFolders").getArray())
        for (const auto& entry : *favorites)
        {
            const auto text = entry.toString().trim();
            if (text.isNotEmpty()) settings.favoriteFolders.addIfNotAlreadyThere(text);
        }
    // A path cannot be a JSON object key (it contains slashes), so aliases are [path, name] pairs.
    if (const auto* aliases = object->getProperty("folderAliases").getArray())
        for (const auto& entry : *aliases)
        {
            const auto* pair = entry.getArray();
            if (pair == nullptr || pair->size() < 2) continue;
            const auto path = (*pair)[0].toString().trim();
            const auto name = (*pair)[1].toString().trim();
            if (path.isNotEmpty() && name.isNotEmpty()) settings.folderAliases.set(path, name);
        }
    const int favoritesHeight = (int) object->getProperty("favoritesPanelHeight");
    if (favoritesHeight >= 60 && favoritesHeight <= 2000)
        settings.favoritesPanelHeight = favoritesHeight;
    applyLayoutPreferences(settings.standaloneLayout, object->getProperty("layoutStandalone"));
    applyLayoutPreferences(settings.pluginLayout, object->getProperty("layoutPlugin"));
    applyReasonicatorLayout(settings.reasonicatorLayout, object->getProperty("reasonicator"));
    settings.pluginWindowWidth = juce::jmax(0, (int) object->getProperty("pluginWindowWidth"));
    settings.pluginWindowHeight = juce::jmax(0, (int) object->getProperty("pluginWindowHeight"));
    settings.shortcuts = shortcutPreferencesFromVar(object->getProperty("shortcuts"));
   #if JUCE_WINDOWS
    // Older Windows builds compared the OS family to a versioned value and saved
    // their active bindings under mac. Never resurrect those keys after Reset all.
    if (!object->hasProperty("windowsShortcutProfile") && settings.shortcuts.windows.readable
        && settings.shortcuts.windows.overrides.empty())
        settings.shortcuts.windows = settings.shortcuts.mac;
   #endif
    const auto lastSection = object->getProperty("settingsSection").toString().trim();
    if (lastSection.isNotEmpty() && lastSection.length() <= 32)
        settings.lastSettingsSection = lastSection;
    settings.windowX = (int) object->getProperty("windowX");
    settings.windowY = (int) object->getProperty("windowY");
    settings.windowWidth = juce::jmax(0, (int) object->getProperty("windowWidth"));
    settings.windowHeight = juce::jmax(0, (int) object->getProperty("windowHeight"));
    return settings;
}
void SettingsStore::save(const AppSettings& settings) const
{
    if (! path.getParentDirectory().createDirectory())
        throw std::runtime_error("Cannot create settings directory");
    juce::DynamicObject::Ptr object(new juce::DynamicObject());
    object->setProperty("theme", AppSettings::themeToString(settings.theme));
    object->setProperty("scale", AppSettings::clampScale(settings.scalePercent));
    object->setProperty("language", settings.language);
    object->setProperty("pageSize", settings.pageSize);
    object->setProperty("database", settings.databasePath);
    object->setProperty("hideEmpty", settings.hideEmpty);
    object->setProperty("cloudView", settings.cloudView);
    object->setProperty("showIgnored", settings.showIgnored);
    object->setProperty("showLoops", settings.showLoops);
    object->setProperty("showOneShots", settings.showOneShots);
    object->setProperty("searchHistoryOnClick", settings.searchHistoryOnClick);
    object->setProperty("ignoreSymlinks", settings.ignoreSymlinks);
    object->setProperty("roundTagMenu", settings.roundTagMenu);
    object->setProperty("soundDesignEnabled", settings.soundDesignEnabled);
    object->setProperty("reduceMotion", settings.reduceMotion);
    object->setProperty("reasonPacksAdded", settings.reasonPacksAdded);
    object->setProperty("abletonPacksAdded", settings.abletonPacksAdded);
    object->setProperty("splitThreshold", settings.splitThresholdDb);
    object->setProperty("splitMinSilence", settings.splitMinSilenceMs);
    object->setProperty("splitMinPart", settings.splitMinPartMs);
    object->setProperty("splitSameFolder", settings.splitSameFolder);
    object->setProperty("splitMoveToTrash", settings.splitMoveToTrash);
    object->setProperty("splitNormalize", settings.splitNormalize);
    object->setProperty("extractSameFolder", settings.extractSameFolder);
    object->setProperty("extractNormalize", settings.extractNormalize);
    object->setProperty("extractTuneToSong", settings.extractTuneToSong);
    object->setProperty("extractOutputFolder", settings.extractOutputFolder);
    object->setProperty("midiPreview", settings.midiPreview);
    object->setProperty("skipSilence", settings.skipSilence);
    object->setProperty("snapToZeroCrossing", settings.snapToZeroCrossing);
    object->setProperty("autoPreview", settings.autoPreview);
    object->setProperty("loopPreview", settings.loopPreview);
    object->setProperty("rexGate", settings.rexGate);
    object->setProperty("spectrumView", settings.spectrumView);
    object->setProperty("spectrumLogScale", settings.spectrumLogScale);
    object->setProperty("spectralCache", settings.spectralCache);
    object->setProperty("autoSmartAnalysis", settings.autoSmartAnalysis);
    object->setProperty("analysisLoad", (int)settings.analysisLoad);
    object->setProperty("unlimitedConfirmed", settings.analysisLoad == AppSettings::Load::Unlimited);
    object->setProperty("customWorkers", settings.customWorkers);
    object->setProperty("spectraLimitGB", settings.spectraLimitGB);
    object->setProperty("automaticCrashReports", settings.automaticCrashReports);
    object->setProperty("spectraFolder", settings.spectraFolder);
    object->setProperty("alwaysOverwriteOriginalFiles", settings.alwaysOverwriteOriginalFiles);
    object->setProperty("confirmPermanentDeletion", settings.confirmPermanentDeletion);
    object->setProperty("overwriteOriginalDisposal",
                        files::disposalPolicyToString(settings.overwriteOriginalDisposal));
    object->setProperty("contributeTrainingData", settings.contributeTrainingData);
    object->setProperty("contributionConsentVersion", settings.contributionConsentVersion);
    object->setProperty("contributionInstallId", settings.contributionInstallId);
    object->setProperty("contributionEndpoint", settings.contributionEndpoint);
    juce::Array<juce::var> history;
    for (int i = 0; i < juce::jmin(10, settings.searchHistory.size()); ++i)
        history.add(settings.searchHistory[i]);
    object->setProperty("searchHistory", history);
    juce::Array<juce::var> favorites;
    for (const auto& folder : settings.favoriteFolders)
        if (folder.trim().isNotEmpty()) favorites.add(folder);
    object->setProperty("favoriteFolders", favorites);
    juce::Array<juce::var> aliases;
    const auto aliasKeys = settings.folderAliases.getAllKeys();
    for (int i = 0; i < settings.folderAliases.size(); ++i)
    {
        const auto name = settings.folderAliases.getAllValues()[i].trim();
        if (aliasKeys[i].trim().isEmpty() || name.isEmpty()) continue;
        juce::Array<juce::var> pair;
        pair.add(aliasKeys[i]);
        pair.add(name);
        aliases.add(pair);
    }
    object->setProperty("folderAliases", aliases);
    object->setProperty("favoritesPanelHeight", settings.favoritesPanelHeight);
    object->setProperty("layoutStandalone", layoutPreferencesToVar(settings.standaloneLayout));
    object->setProperty("layoutPlugin", layoutPreferencesToVar(settings.pluginLayout));
    object->setProperty("reasonicator", reasonicatorLayoutToVar(settings.reasonicatorLayout));
    object->setProperty("pluginWindowWidth", settings.pluginWindowWidth);
    object->setProperty("pluginWindowHeight", settings.pluginWindowHeight);
    object->setProperty("shortcuts", shortcutPreferencesToVar(settings.shortcuts));
    object->setProperty("windowsShortcutProfile", true);
    object->setProperty("settingsSection", settings.lastSettingsSection);
    object->setProperty("lastFolder", settings.lastFolder);
    object->setProperty("lastSamplePath", settings.lastSamplePath);
    object->setProperty("windowX", settings.windowX);
    object->setProperty("windowY", settings.windowY);
    object->setProperty("windowWidth", settings.windowWidth);
    object->setProperty("windowHeight", settings.windowHeight);
    const auto text = juce::JSON::toString(juce::var(object.get()), false);
    juce::TemporaryFile temporary(path);
    if (! temporary.getFile().replaceWithText(text) || ! temporary.overwriteTargetFileWithTemporary())
        throw std::runtime_error("Cannot save settings");
}
void SettingsStore::update(const std::function<void(AppSettings&)>& change) const
{
    auto settings = load();
    change(settings);
    save(settings);
}
} // namespace sonicator
