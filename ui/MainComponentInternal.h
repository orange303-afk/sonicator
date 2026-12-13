#pragma once
#include "MainComponent.h"
#include "core/database/CatalogPaths.h"
#include "core/database/CollectionFilter.h"
#include "ui/shell/Motion.h"
#include "core/audio/SonicatorFormats.h"
#include "core/match/SourceMetadata.h"
#include "core/match/MatchedDrag.h"
#include "core/export/ExternalFileDrag.h"
#include "core/export/AudioExporter.h"
#include "core/files/FileDisposal.h"
#include "core/files/DuplicateCleanup.h"
#include "ui/library/DuplicateCleanupDialog.h"
#include <unordered_set>
#include "core/dsp/FeatureExtractorV2.h"
#include "core/ml/FeatureV2Backfill.h"
#include "core/ableton/AbletonPacks.h"
#include "core/reason/ReasonPatch.h"
#include "ui/tagging/AutoTagDialog.h"
#include "ui/split/SplitDialog.h"
#include "ui/batch/BatchProcessingDialog.h"
#include "core/batch/BatchPresetStore.h"
#include "core/batch/BatchPublisher.h"
#include "ui/extract/ExtractDialog.h"
#include "core/extract/EmbeddedSamples.h"
#include "core/extract/ExtractFollowUp.h"
#include "core/scanner/FileScanner.h"
#include "core/spectral/SpectrogramCache.h"
#include "BinaryData.h"
#include "core/database/PathRelocation.h"
#include "ui/settings/RelocateFoldersPanel.h"
#include "ui/settings/SettingsPanel.h"
#include "ui/shell/ThemedDialogs.h"
#include "ui/updates/UpdateDialog.h"
#include "ui/platform/FileClipboard.h"
#include "core/dsp/AnalysisAudio.h"
#include "core/smart/AcousticClassifierService.h"
#include "core/smart/NameHeuristics.h"
#include "core/smart/GenreContextExtractor.h"
#include "core/Version.h"
#include "core/updates/UpdateCheck.h"
#include "core/modules/ModuleRegistry.h"
#include "core/ucs/UcsCatalog.h"
#include "core/ucs/UcsModel.h"
#include "core/ml/AdaptiveClassifier.h"
#include <algorithm>
#include <cmath>
#include <iterator>
#include <map>
#include <set>
#include "core/indexing/CatalogFileSync.h"
#include "core/edit/AudioEditWriter.h"
#include "ui/library/RoundTagMenu.h"
#include "ui/library/SearchSyntaxCard.h"
#include "ui/library/TagsMenuPill.h"
#include <thread>

namespace sonicator::ui_detail {

inline void presentUpdateDialog(juce::Component::SafePointer<MainComponent> safe,
                                updates::Release release,
                                int attemptsLeft)
{
    if (safe == nullptr) return;
    if (juce::Component::getCurrentlyModalComponent() != nullptr)
    {
        if (attemptsLeft <= 0) return;
        juce::Timer::callAfterDelay(3000, [safe, release, attemptsLeft]() mutable
        {
            presentUpdateDialog(safe, release, attemptsLeft - 1);
        });
        return;
    }
    ui::updates::showUpdateDialog(*safe, release);
}

inline void loadShippedGlobalPrototypes()
{
    auto& classifier = AcousticClassifierService::getSharedAdaptiveClassifier();
    const auto json = juce::String::fromUTF8(BinaryData::global_prototypes_json,
                                             BinaryData::global_prototypes_jsonSize);
    if (! classifier.loadGlobalPrototypes(json))
        juce::Logger::writeToLog("Global prototypes were not loaded; using local feedback only");
    const auto model = juce::String::fromUTF8(BinaryData::global_model_json,
                                              BinaryData::global_model_jsonSize);
    if (! classifier.loadGlobalModel(model))
        juce::Logger::writeToLog("Global model was not loaded; schema-2 queries use local prototypes only");
    const auto learning = juce::String::fromUTF8(BinaryData::learning_model_json,
                                                  BinaryData::learning_model_jsonSize);
    if (! classifier.loadLearningModel(learning))
        juce::Logger::writeToLog("Learning model was not loaded; local overrides and shared tags stay off");
    const auto ucsModel = juce::String::fromUTF8(BinaryData::ucs_model_json,
                                                 BinaryData::ucs_model_jsonSize);
    juce::String ucsError;
    if (! ucs::AudioModel::get().load(ucsModel, &ucsError))
        juce::Logger::writeToLog("UCS model was not loaded: " + ucsError);
}

inline bool isDiscImageFormat(const juce::String& format)
{
    return format == "ISO" || format == "AKAI" || format == "CUE"
        || format == "MDX" || format == "BIN" || format == "IMG";
}

struct PaletteColour { const char* name; uint32_t colour; };

inline constexpr PaletteColour tagPalette[] = {
    { "Red", 0xffe05a5a }, { "Orange", 0xffe08a45 }, { "Yellow", 0xffe0b84a },
    { "Lime", 0xff9ad06a }, { "Green", 0xff6ad0a0 }, { "Teal", 0xff4fb8c8 },
    { "Blue", 0xff4f8fd0 }, { "Violet", 0xff7a6aea }, { "Purple", 0xffa96ae0 },
    { "Pink", 0xffd06ab8 }, { "Rose", 0xffd06a7a }, { "Grey", 0xff8a8f9c }
};

inline constexpr int genreMenuFirstId = 1000000;

inline int purgeUnsupportedRows(SampleRepository& repo)
{
    int removed = repo.removeSamplesWithFormats({ "CMB", "RFL" });
    juce::StringArray protectedRows;
    for (const auto& path : repo.errorPathsWithFormats({ "AIF", "AIFF", "AIFC" }))
        if (isAbletonProtectedSample(juce::File(path))) protectedRows.add(path);
    if (! protectedRows.isEmpty())
    {
        removed += protectedRows.size();
        repo.removeByPaths(protectedRows);
    }
    return removed;
}

inline juce::String canonicalFolderPath(const juce::String& path)
{
    return path.isEmpty() ? juce::String() : juce::File(path).getFullPathName();
}

inline juce::Image tagDotImage(uint32_t colour)
{
    juce::Image image(juce::Image::ARGB, 14, 14, true);
    juce::Graphics g(image);
    g.setColour(juce::Colour(colour)); g.fillEllipse(2.0f, 2.0f, 10.0f, 10.0f);
    return image;
}

inline juce::Image starMenuImage()
{
    juce::Image image(juce::Image::ARGB, 14, 14, true);
    juce::Graphics g(image);
    juce::Path path;
    const auto centre = juce::Point<float>(7.0f, 7.0f);
    for (int i = 0; i < 10; ++i)
    {
        const float angle = -juce::MathConstants<float>::halfPi + i * juce::MathConstants<float>::pi / 5.0f;
        const float radius = (i % 2 == 0) ? 6.0f : 2.7f;
        const juce::Point<float> point(centre.x + std::cos(angle) * radius, centre.y + std::sin(angle) * radius);
        if (i == 0) path.startNewSubPath(point); else path.lineTo(point);
    }
    path.closeSubPath();
    g.setColour(theme::text); g.fillPath(path);
    return image;
}

class EmbeddedDialogOverlay final : public juce::Component
{
public:
    explicit EmbeddedDialogOverlay(std::unique_ptr<juce::Component> contentToOwn)
        : content(std::move(contentToOwn))
    {
        addAndMakeVisible(*content);
        setWantsKeyboardFocus(true);
    }
    std::function<void()> onDismiss;
    void paint(juce::Graphics& g) override
    {
        g.fillAll(juce::Colours::black.withAlpha(0.6f));
    }
    bool keyPressed(const juce::KeyPress& key) override
    {
        if (key == juce::KeyPress::escapeKey && onDismiss != nullptr) { onDismiss(); return true; }
        return false;
    }
    void resized() override
    {
        if (content == nullptr || getWidth() <= 0 || getHeight() <= 0) return;
        const auto available = getLocalBounds().reduced(24);
        const auto width = (float) content->getWidth();
        const auto height = (float) content->getHeight();
        if (width <= 0 || height <= 0) return;
        const auto scale = juce::jmin(1.0f, juce::jmin((float) available.getWidth() / width,
                                                       (float) available.getHeight() / height));
        content->setTransform(juce::AffineTransform::scale(scale));
        const auto target = available.withSizeKeepingCentre(juce::roundToInt(width * scale),
                                                            juce::roundToInt(height * scale));
        content->setBounds(target.getX(), target.getY(), juce::roundToInt(width), juce::roundToInt(height));
    }
private:
    std::unique_ptr<juce::Component> content;
};

class SettingsDialogWindow final : public juce::DialogWindow
{
public:
    SettingsDialogWindow() : juce::DialogWindow("Settings", theme::panel, true) {}
    void closeButtonPressed() override { exitModalState(0); }
    void inputAttemptWhenModal() override { exitModalState(0); }
};

class RelocateDialogWindow final : public juce::DialogWindow
{
public:
    RelocateDialogWindow() : juce::DialogWindow("Relocate folders", theme::panel, true) {}
    void closeButtonPressed() override { exitModalState(0); }
    void inputAttemptWhenModal() override { exitModalState(0); }
};

class SplitDialogWindow final : public juce::DialogWindow
{
public:
    SplitDialogWindow() : juce::DialogWindow("Split by silence", theme::panel, true) {}
    void closeButtonPressed() override { if (onClose) onClose(); }
    void inputAttemptWhenModal() override {}
    std::function<void()> onClose;
};

class DuplicateDialogWindow final : public juce::DialogWindow
{
public:
    DuplicateDialogWindow() : juce::DialogWindow("Duplicate files", theme::panel, true) {}
    void closeButtonPressed() override { if (onClose) onClose(); }
    void inputAttemptWhenModal() override {}
    std::function<void()> onClose;
};

class ExtractDialogWindow final : public juce::DialogWindow
{
public:
    ExtractDialogWindow() : juce::DialogWindow("Extract samples", theme::panel, true) {}
    void closeButtonPressed() override { if (onClose) onClose(); }
    void inputAttemptWhenModal() override {}
    std::function<void()> onClose;
};

class BatchDialogWindow final : public juce::DialogWindow
{
public:
    BatchDialogWindow() : juce::DialogWindow("Batch Processing", theme::panel, true) {}
    void closeButtonPressed() override { if (onClose) onClose(); }
    void inputAttemptWhenModal() override {}
    std::function<void()> onClose;
};

} // namespace sonicator::ui_detail
