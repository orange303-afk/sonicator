#pragma once
#include "core/jobs/AnalysisWorkers.h"
#include "ShortcutPreferences.h"
#include "core/files/FileDisposal.h"
#include <juce_core/juce_core.h>
#include <functional>
namespace sonicator {
enum class ThemeMode { System, Dark, Light };
// Panel sizes the user dragged. Zero width means "the adaptive default for this window size";
// an effective size is never written back here, so shrinking a window keeps the preference.
struct PanelLayoutPreferences
{
    int foldersWidth = 0;
    int analysisWidth = 0;
    int previewHeight = 156;
    int favoritesHeight = 200;
    bool operator==(const PanelLayoutPreferences& other) const
    {
        return foldersWidth == other.foldersWidth && analysisWidth == other.analysisWidth
            && previewHeight == other.previewHeight && favoritesHeight == other.favoritesHeight;
    }
    bool operator!=(const PanelLayoutPreferences& other) const { return ! (*this == other); }
};
// ReaSonicator keeps its own panel sizes and search history: the dock inside REAPER is neither the
// standalone window nor the plug-in editor, so neither of their layout preferences may clobber it.
struct ReasonicatorLayout
{
    int treeHeight = 180;    // folder tree block, in logical pixels
    int previewHeight = 180; // waveform and transport block
    juce::StringArray searchHistory; // most recent first, at most 20 entries
    bool dockLeft = false;           // the window has already been placed in the left docker once
    bool autoPlay = false;
    bool hideEmpty = false;
    bool showMetadata = true;
    double previewVolumeDb = 0.0;
    bool operator==(const ReasonicatorLayout& other) const
    {
        return treeHeight == other.treeHeight && previewHeight == other.previewHeight
            && searchHistory == other.searchHistory && dockLeft == other.dockLeft
            && autoPlay == other.autoPlay && hideEmpty == other.hideEmpty
            && previewVolumeDb == other.previewVolumeDb && showMetadata == other.showMetadata;
    }
    bool operator!=(const ReasonicatorLayout& other) const { return ! (*this == other); }
};
struct AppSettings
{
    ThemeMode theme = ThemeMode::System;
    int scalePercent = 100;
    // Appearance changes happen in place: no transitions, no hover growth and no backdrop blur.
    bool reduceMotion = false;
    juce::String language = "English";
    int pageSize = 10000; // 0 means every match on one virtual page
    juce::String databasePath; // empty means the default catalog location
    juce::StringArray searchHistory; // most recent first, at most 10 entries
    juce::StringArray favoriteFolders; // global across catalogs, in display order
    // Display names for registered root folders. Only the tree label changes; the folder on disk
    // and every indexed path keep their real name.
    juce::StringPairArray folderAliases;
    int favoritesPanelHeight = 200;    // user-dragged divider position
    PanelLayoutPreferences standaloneLayout;
    PanelLayoutPreferences pluginLayout;
    ReasonicatorLayout reasonicatorLayout;
    // Last user-sized plugin editor, in logical pixels; independent of standalone bounds.
    // Zero means no remembered size yet. Project state takes precedence for restored instances.
    int pluginWindowWidth = 0, pluginWindowHeight = 0;
    ShortcutPreferences shortcuts;
    juce::String lastSettingsSection = "general";
    juce::String lastFolder;           // restored on the next launch when still in the catalog
    juce::String lastSamplePath;       // restored selection without starting preview playback
    bool hideEmpty = true;
    // Library structure filters. Persisted like Hide empty: the view keeps the user's choice across
    // restarts, and Clear filters restores both.
    bool showLoops = true;
    bool showOneShots = true;
    // A plain click in the search field places the caret and types; the history opens from its own
    // button. True restores the earlier behaviour for anyone who preferred it.
    bool searchHistoryOnClick = false;
    bool ignoreSymlinks = false;  // the library hides rows whose path is a symbolic link
    bool cloudView = false;       // the library opens as the tag map instead of the list
    bool roundTagMenu = false;    // the Tags pill and Ctrl/Cmd+T open the radial tag menu
    // The Sound Design module (UCS categories). Off by default: most libraries never need it, and
    // a hidden column costs nothing. Assigned categories stay in the catalog while it is off.
    bool soundDesignEnabled = false;
    bool showIgnored = false;          // reveal catalog rows hidden by ignored_paths
    bool reasonPacksAdded = false;     // global one-time registration, not reset on root removal
    bool abletonPacksAdded = false;    // same rule for the installed Ableton factory packs
    double splitThresholdDb = -60.0;
    int splitMinSilenceMs = 250;
    int splitMinPartMs = 100;
    bool splitSameFolder = true;
    bool splitMoveToTrash = false;
    bool splitNormalize = false;
    // Extract samples: one output folder shared by the batch, or each source's own folder.
    bool extractSameFolder = true;
    bool extractNormalize = false;
    bool extractTuneToSong = true;
    juce::String extractOutputFolder;
    // Preview panel toggles. Persisted so a restart keeps the same audition behaviour.
    bool midiPreview = false;
    bool skipSilence = false;
    // Dragged selection edges land on the nearest zero crossing of the source. On out of the box:
    // a cut at a step is a click, and nobody asks for one.
    bool snapToZeroCrossing = true;
    bool autoPreview = true;
    bool loopPreview = false;
    bool rexGate = true;
    // The preview card draws a waveform or a spectrogram of the same visible range.
    bool spectrumView = false;
    bool spectrumLogScale = true;
    // Whole-file spectrogram overviews are cached under Sonicator/spectra; the card opens on the
    // cached frame immediately. Off means every view is analysed on demand.
    bool spectralCache = true;
    // Where new spectrum files are written. Empty means the default location. Bulk cache data can
    // be gigabytes, so it belongs wherever the user keeps large files, not necessarily the system
    // disk; existing entries are not moved when the choice changes, they are simply missed once.
    juce::String spectraFolder;
    int spectraLimitGB = 10;
    enum class Load { Eco = 1, Balanced, Performance, Custom, Unlimited };
    Load analysisLoad = Load::Balanced;
    int customWorkers = 3;
    bool autoSmartAnalysis = true;
    int analysisWorkers() const
    {
        switch (analysisLoad)
        {
            case Load::Unlimited: return availableAnalysisWorkers();
            case Load::Eco: return 1;
            case Load::Performance: return 4;
            case Load::Custom: return juce::jlimit(1, 8, customWorkers);
            default: return 2;
        }
    }
    bool automaticCrashReports = false;
    // Skips the Save / Normalize confirmation dialogs and replaces the original file directly.
    // Formats without a writer still get a copy.
    bool alwaysOverwriteOriginalFiles = false;
    bool confirmPermanentDeletion = true;
    // What happens to the file an overwrite replaces. Never applies to Delete from disk or to
    // duplicate cleanup, which always ask separately.
    files::DisposalPolicy overwriteOriginalDisposal = files::DisposalPolicy::Trash;
    bool contributeTrainingData = false;
    // Consent to the contribution text above. Sending needs both the toggle and this version:
    // an earlier build promised it sent nothing, so a stored `true` alone is not consent.
    int contributionConsentVersion = 0;
    juce::String contributionInstallId;     // random UUID, created when contribution is enabled
    juce::String contributionEndpoint;      // empty means the built-in intake address
    int windowX = 0, windowY = 0, windowWidth = 0, windowHeight = 0;
    bool hasWindowBounds() const { return windowWidth > 0 && windowHeight > 0; }
    // Bump when the consent text or the payload changes in a way the user should see again.
    // Version 3: an AutoTag proposal the person accepts counts as a confirmation, and tag history
    // starts at schema 15; older tag assignments are not uploaded.
    // Version 4: a confirmed row may carry the richer 84-value feature vector (schema 2).
    static constexpr int currentContributionConsentVersion = 4;
    static juce::String defaultContributionEndpoint();
    static juce::File defaultSettingsFile();
    // Tests point this at a temporary folder so a UI component that builds its own settings
    // store can never read or overwrite the owner's live preferences. Empty in the application.
    static void setTestSettingsDirectory(const juce::File&);
    static juce::File testSettingsDirectory();
    // The live settings file normally; a fresh file inside the test directory while it is set.
    static juce::File nextUiSettingsFile();
    static juce::String themeToString(ThemeMode);
    static ThemeMode themeFromString(const juce::String&);
    static int clampScale(int);
};
class SettingsStore
{
public:
    explicit SettingsStore(juce::File file = AppSettings::defaultSettingsFile());
    AppSettings load() const;
    void save(const AppSettings&) const;
    // Loads the current file, applies only this change and saves. Prevents independent writers
    // (window geometry vs. theme/scale/catalog) from overwriting each other's fields.
    void update(const std::function<void(AppSettings&)>&) const;
    const juce::File& file() const { return path; }
private:
    juce::File path;
};
} // namespace sonicator
