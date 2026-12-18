#include "AutoTagService.h"
#include "core/smart/AcousticClassifierService.h"
#include "core/dsp/AnalysisAudio.h"
#include "core/dsp/FeatureExtractorV2.h"
#include "core/ucs/UcsInference.h"
#include <algorithm>
#include <map>
#include <set>
namespace sonicator {
namespace {
constexpr size_t maxScopeIds = 1'000'000;
constexpr size_t maxProposals = 50'000;
constexpr size_t maxSkippedRows = 10'000;
AutoTagOptions optionsFromRepository(SampleRepository& repo)
{
    AutoTagOptions options;
    options.allowCreateMissingTags = true;
    const auto tags = repo.tags();
    for (const auto& tag : tags)
    {
        options.tagIds[tag.name] = tag.id;
    }
    return options;
}
int64_t findTagIdInOptions(const AutoTagOptions& options, const juce::String& label)
{
    for (const auto& pair : options.tagIds)
        if (pair.first.equalsIgnoreCase(label))
            return pair.second;
    return 0;
}
std::vector<float> cachedFeaturesV2(SampleRepository& repo,
                                    const SampleRecord& record,
                                    const std::optional<SampleRepository::FeedbackRecord>& feedback)
{
    if (feedback.has_value() && feedback->featureSchema >= 2 && ! feedback->featuresV2.empty())
        return feedback->featuresV2;
    if (const auto sv = repo.sampleVector(record.id))
    {
        const bool hashOk = record.fileHash.isEmpty() || sv->fileHash == record.fileHash;
        if (sv->featureVersion == FeatureExtractorV2::version() && ! sv->values.empty() && hashOk)
            return sv->values;
    }
    return {};
}
std::vector<float> loadOrExtractFeaturesV2(SampleRepository& repo,
                                           const SampleRecord& record,
                                           const std::optional<SampleRepository::FeedbackRecord>& feedback)
{
    auto cached = cachedFeaturesV2(repo, record, feedback);
    if (! cached.empty()) return cached;

    const juce::File file(record.filePath);
    if (! file.existsAsFile()) return {};
    AnalysisAudioOptions opts;
    opts.maxSeconds = 15.0;
    const auto audio = readAnalysisAudio(file, opts);
    if (audio.buffer.getNumSamples() <= 0 || audio.sampleRate <= 0.0) return {};
    const auto vector = FeatureExtractorV2::extract(audio.buffer, audio.sampleRate);
    if (! vector.ok()) return {};
    if (record.fileHash.isNotEmpty())
    {
        try
        {
            MlFeedbackRepository::SampleVector sv;
            sv.sampleId = record.id;
            sv.fileHash = record.fileHash;
            sv.featureVersion = FeatureExtractorV2::version();
            sv.inBandShare = vector.inBandShare;
            sv.values = vector.values;
            repo.storeSampleVector(sv);
        }
        catch (...) {}
    }
    return vector.values;
}
juce::String reasonForModelPrediction(const juce::String& source, float score)
{
    const auto pct = " (" + juce::String(juce::roundToInt(juce::jlimit(0.0f, 1.0f, score) * 100.0f)) + "%)";
    if (source == "local_tag" || source == "user_adaptive")
        return "learned from your own confirmed tags" + pct;
    if (source == "global_model" || source == "global_adaptive")
        return "acoustic model" + pct;
    return "learned from acoustically similar contributed tags" + pct;
}
int64_t fileModified(const juce::File& file)
{
    return file.getLastModificationTime().toMilliseconds();
}
// Mirrors AdaptiveClassifier's plausibility gate: a tag the sound cannot support is not proposed.
bool plausibleTag(const juce::String& tag, const std::vector<float>& features)
{
    if (features.size() < 13) return true;
    const float normAttack = features[0];
    const float normDuration = features[12];
    const auto lower = tag.toLowerCase();
    if (lower == "pad" || lower == "pads" || lower == "atmos" || lower == "atmosphere"
        || lower == "drone" || lower == "ambient")
    {
        if (normDuration < 0.025f) return false;
        if (normAttack < 0.05f && normDuration < 0.05f) return false;
    }
    if (lower == "loop" || lower == "loops")
    {
        if (normDuration < 0.04f) return false;
    }
    return true;
}
}
AutoTagService::~AutoTagService()
{
    cancel();
    waitForThreadToExit(-1);
}
bool AutoTagService::begin(Job nextJob, const juce::String& message)
{
    if (isThreadRunning()) return false;
    waitForThreadToExit(-1);
    cancelled = false;
    job = nextJob;
    {
        std::lock_guard lock(stateMutex);
        state = {};
        state.running = true;
        state.stage = nextJob == Job::Prepare ? AutoTagStage::Preparing : AutoTagStage::Applying;
        state.message = message;
    }
    return true;
}
bool AutoTagService::startSelected(const std::vector<int64_t>& sampleIds)
{
    if (sampleIds.empty()) return false;
    if (! begin(Job::Prepare, "Preparing AutoTag proposals")) return false;
    folderScope = false;
    folder.clear();
    selectedIds = sampleIds;
    if (startThread()) return true;
    std::lock_guard lock(stateMutex);
    state.running = false; state.stage = AutoTagStage::Failed;
    state.message = "Cannot start AutoTag";
    return false;
}
bool AutoTagService::startFolder(const juce::String& path)
{
    if (path.isEmpty()) return false;
    if (! begin(Job::Prepare, "Preparing AutoTag proposals")) return false;
    folderScope = true;
    folder = path;
    selectedIds.clear();
    if (startThread()) return true;
    std::lock_guard lock(stateMutex);
    state.running = false; state.stage = AutoTagStage::Failed;
    state.message = "Cannot start AutoTag";
    return false;
}
bool AutoTagService::startApply(std::vector<AutoTagProposal> proposals)
{
    return startApply(std::move(proposals), {});
}
bool AutoTagService::startApply(std::vector<AutoTagProposal> proposals, std::vector<AutoTagProposal> rejected)
{
    if (proposals.empty() && rejected.empty()) return false;
    if (! begin(Job::Apply, "Applying AutoTag proposals")) return false;
    toApply = std::move(proposals);
    toReject = std::move(rejected);
    {
        std::lock_guard lock(stateMutex);
        state.total = (int) (toApply.empty() ? toReject.size() : toApply.size());
    }
    if (startThread()) return true;
    std::lock_guard lock(stateMutex);
    state.running = false; state.stage = AutoTagStage::Failed;
    state.message = "Cannot start AutoTag application";
    return false;
}
void AutoTagService::cancel()
{
    cancelled = true;
}
AutoTagProgress AutoTagService::progress() const
{
    std::lock_guard lock(stateMutex);
    return state;
}
bool AutoTagService::takeResult(AutoTagResult& out)
{
    std::lock_guard lock(resultMutex);
    if (! hasPrepared) return false;
    out = std::move(prepared);
    prepared = {};
    hasPrepared = false;
    return true;
}
AutoTagApplyResult AutoTagService::applyResult() const
{
    std::lock_guard lock(resultMutex);
    return applied;
}
void AutoTagService::run()
{
    try
    {
        if (job == Job::Prepare) prepare();
        else apply();
    }
    catch (const std::exception& e)
    {
        std::lock_guard lock(stateMutex);
        state.running = false;
        state.stage = AutoTagStage::Failed;
        state.lastError = juce::String::fromUTF8(e.what());
        state.message = "AutoTag failed: " + state.lastError;
    }
}
void AutoTagService::prepare()
{
    std::vector<int64_t> ids;
    if (folderScope)
    {
        ids = repo.idsInFolder(folder);
    }
    else
    {
        ids = repo.visibleIds(selectedIds);
        std::sort(ids.begin(), ids.end());
        ids.erase(std::unique(ids.begin(), ids.end()), ids.end());
    }
    {
        std::lock_guard lock(stateMutex);
        state.total = (int) ids.size();
        state.current.clear();
    }
    if (ids.size() > maxScopeIds)
    {
        AutoTagResult result;
        result.message = "Too many catalogued files in this scope; narrow the folder.";
        {
            std::lock_guard lock(resultMutex);
            prepared = std::move(result);
            hasPrepared = true;
        }
        std::lock_guard lock(stateMutex);
        state.running = false; state.stage = AutoTagStage::Failed;
        state.message = "Too many catalogued files in this scope; narrow the folder.";
        return;
    }
    const auto options = optionsFromRepository(repo);
    // One query for the whole scope; a file whose metadata pass has not run yet still offers a
    // category from its name and folder, so AutoTag works right after the module is switched on.
    std::map<int64_t, juce::String> categories;
    if (categoryTagging) categories = repo.ucsCategories(ids);
    AutoTagResult result;
    result.scope = folderScope ? folder : juce::String("selected files");
    for (auto id : ids)
    {
        if (cancelled)
        {
            std::lock_guard lock(stateMutex);
            state.cancelled = true;
            break;
        }
        try
        {
            const auto record = repo.findById(id);
            if (! record)
            {
                std::lock_guard lock(stateMutex);
                ++state.processed;
                continue;
            }
            {
                std::lock_guard lock(stateMutex);
                state.current = record->fileName;
            }
            AutoTagInput input;
            input.sampleId = id;
            input.filePath = record->filePath;
            input.candidates = repo.smartCandidates(id);
            input.result = repo.smartResult(id);
            input.soundDesignEnabled = categoryTagging;
            if (categoryTagging)
            {
                const auto stored = categories.find(id);
                input.ucsCategory = stored != categories.end() ? stored->second : juce::String();
                if (input.ucsCategory.isEmpty())
                    input.ucsCategory = ucs::inferCategory(record->filePath).catId;
            }
            const auto overrides = repo.smartOverrides(id);
            if (const auto found = overrides.find(SmartField::Type); found != overrides.end())
                input.typeOverride = found->second;
            const auto decision = AutoTagRules::evaluate(input, options);
            std::vector<AutoTagProposal> proposalsToProcess = decision.proposals;
            if (proposalsToProcess.empty() && decision.proposal.has_value())
                proposalsToProcess.push_back(*decision.proposal);

            const juce::File file(record->filePath);
            const auto size = file.getSize();
            const auto modified = fileModified(file);
            const bool recordHasFingerprint = record->fileSize > 0 && record->dateModified > 0;
            const bool fileChanged = ! file.existsAsFile()
                || (recordHasFingerprint && (size != record->fileSize || modified != record->dateModified));

            bool hasPrimaryTag = false;
            std::set<juce::String> proposedLabelsLower;
            if (! proposalsToProcess.empty())
            {
                if (fileChanged)
                {
                    AutoTagSkip changed;
                    changed.sampleId = id;
                    changed.filePath = record->filePath;
                    changed.fileName = record->fileName;
                    changed.code = "changed-file";
                    changed.reason = "the file changed or is missing since it was indexed";
                    if (result.skipped.size() < maxSkippedRows) result.skipped.push_back(std::move(changed));
                    ++result.skippedCount;
                    std::lock_guard lock(stateMutex);
                    ++state.skipped;
                }
                else
                {
                    for (auto& proposal : proposalsToProcess)
                    {
                        if (proposal.rule != AutoTagRule::Gear && proposal.rule != AutoTagRule::Genre)
                            hasPrimaryTag = true;
                        proposedLabelsLower.insert(proposal.canonicalType.toLowerCase());
                        proposal.fileSize = size;
                        proposal.fileModified = modified;
                        if (result.proposals.size() < maxProposals)
                            result.proposals.push_back(std::move(proposal));
                        else
                            result.truncated = true;
                    }
                }
            }

            const bool isBare808 = decision.skip.has_value()
                && decision.skip->code == "ambiguous-types"
                && decision.skip->candidates == std::vector<juce::String>{ "Bass", "Kick" };
            const bool skipHasConflict = decision.skip.has_value()
                && ((decision.skip->code == "conflicting-types")
                    || (decision.skip->code == "override-conflict")
                    || (decision.skip->code == "ambiguous-types" && ! isBare808));

            auto& adaptive = AcousticClassifierService::getSharedAdaptiveClassifier();
            const bool hasSchemaTwoModel = adaptive.hasGlobalModel()
                || adaptive.hasSharedTagModel() || adaptive.hasV2TagPrototypes();
            const bool hasSchemaOneModel = adaptive.hasTagPrototypes();

            if (! fileChanged && ! skipHasConflict && ! hasPrimaryTag
                && (! isBare808 || hasSchemaTwoModel)
                && (hasSchemaTwoModel || hasSchemaOneModel))
            {
                bool adaptiveProposed = false;
                const auto feedback = repo.feedbackFor(id);
                std::set<int64_t> assigned;
                for (const auto& assignedTag : repo.tagsForSample(id))
                    assigned.insert(assignedTag.id);
                const auto suppressed = repo.suppressedTagIds(id);
                std::set<int64_t> suppressedSet(suppressed.begin(), suppressed.end());
                std::set<juce::String> suppressedLabelsLower;
                for (const auto& label : repo.suppressedTagLabels(id))
                    suppressedLabelsLower.insert(label.toLowerCase());

                if (hasSchemaTwoModel)
                {
                    const auto features = loadOrExtractFeaturesV2(repo, *record, feedback);
                    if (! features.empty())
                    {
                        struct CandidateSuggestion
                        {
                            juce::String label;
                            float score = 0.0f;
                            juce::String source;
                            bool fromTagHead = false;
                        };
                        std::map<juce::String, CandidateSuggestion> merged;
                        const auto recordCandidate = [&](const juce::String& canonical, float score,
                                                         const juce::String& source, bool fromTagHead)
                        {
                            if (canonical.isEmpty() || score <= 0.0f) return;
                            if (! plausibleTag(canonical, features)) return;
                            const auto lower = canonical.toLowerCase();
                            if (proposedLabelsLower.count(lower) != 0) return;
                            auto& slot = merged[lower];
                            if (slot.label.isEmpty() || score > slot.score)
                            {
                                slot.label = canonical;
                                slot.score = score;
                                slot.source = source;
                                slot.fromTagHead = fromTagHead;
                            }
                        };

                        if (adaptive.hasSharedTagModel() || adaptive.hasV2TagPrototypes())
                        {
                            for (const auto& pred : adaptive.predictTagsV2(features, 3))
                            {
                                if (pred.score < adaptive.tagAcceptThreshold()) continue;
                                auto canonical = AutoTagRules::canonicalTypeForToken(pred.label);
                                if (canonical.isEmpty()) canonical = pred.label;
                                recordCandidate(canonical, pred.score, pred.source, true);
                            }
                        }

                        float topTypeScore = 0.0f;
                        if (adaptive.hasGlobalModel() || adaptive.hasV2TypePrototypes())
                        {
                            const int limit = isBare808 ? 8 : 3;
                            for (const auto& pred : adaptive.predictTypeV2(features, limit))
                            {
                                auto canonical = AutoTagRules::canonicalTypeForToken(pred.label);
                                if (canonical.isEmpty()) continue;
                                if (isBare808 && ! canonical.equalsIgnoreCase("Kick")
                                    && ! canonical.equalsIgnoreCase("Bass"))
                                    continue;
                                topTypeScore = std::max(topTypeScore, pred.score);
                                recordCandidate(canonical, pred.score, pred.source, false);
                            }
                        }

                        std::vector<CandidateSuggestion> ordered;
                        for (const auto& [key, item] : merged)
                        {
                            juce::ignoreUnused(key);
                            if (! item.fromTagHead)
                            {
                                if (isBare808)
                                {
                                    // Bare 808 file with a V2 model: always present Kick/Bass choice.
                                }
                                else if (topTypeScore < 0.50f)
                                {
                                    continue;
                                }
                                else if (item.score < 0.35f
                                         && (item.score < topTypeScore - 0.25f || item.score < 0.25f))
                                {
                                    continue;
                                }
                            }
                            ordered.push_back(item);
                        }
                        if (isBare808)
                        {
                            auto ensureOption = [&](const juce::String& name)
                            {
                                const bool present = std::any_of(ordered.begin(), ordered.end(),
                                    [&](const CandidateSuggestion& c)
                                    {
                                        return c.label.equalsIgnoreCase(name);
                                    });
                                if (! present) ordered.push_back({ name, 0.25f, "global_model", false });
                            };
                            ensureOption("Kick");
                            ensureOption("Bass");
                        }
                        auto isLocalSource = [](const juce::String& source)
                        {
                            return source == "local_tag" || source == "user_adaptive";
                        };
                        std::sort(ordered.begin(), ordered.end(),
                            [&isLocalSource](const CandidateSuggestion& a, const CandidateSuggestion& b)
                            {
                                const bool aLocal = isLocalSource(a.source);
                                const bool bLocal = isLocalSource(b.source);
                                if (aLocal != bLocal) return aLocal;
                                if (std::abs(a.score - b.score) > 1e-6f) return a.score > b.score;
                                return a.label.compareIgnoreCase(b.label) < 0;
                            });

                        int added = 0;
                        bool firstIncludedAssigned = false;
                        for (const auto& item : ordered)
                        {
                            if (added >= 3) break;
                            if (suppressedLabelsLower.count(item.label.toLowerCase()) != 0)
                                continue;
                            const int64_t targetTagId = findTagIdInOptions(options, item.label);
                            if (targetTagId <= 0 && ! options.allowCreateMissingTags) continue;
                            if (targetTagId > 0
                                && (assigned.count(targetTagId) != 0 || suppressedSet.count(targetTagId) != 0))
                                continue;

                            AutoTagProposal prop;
                            prop.sampleId = id;
                            prop.filePath = record->filePath;
                            prop.fileName = record->fileName;
                            prop.canonicalType = item.label;
                            prop.tagId = targetTagId;
                            prop.rule = AutoTagRule::SmartType;
                            prop.source = item.source;
                            prop.confidence = item.score;
                            prop.suggestedByModel = true;
                            prop.reason = reasonForModelPrediction(item.source, item.score);
                            const bool autoInclude = ! firstIncludedAssigned
                                || item.source == "local_tag" || item.source == "user_adaptive";
                            prop.included = autoInclude;
                            prop.initiallyIncluded = autoInclude;
                            if (autoInclude) firstIncludedAssigned = true;
                            prop.fileSize = size;
                            prop.fileModified = modified;
                            if (result.proposals.size() < maxProposals)
                                result.proposals.push_back(std::move(prop));
                            else
                                result.truncated = true;
                            ++added;
                        }
                        adaptiveProposed = added > 0;
                    }
                }
                else if (hasSchemaOneModel)
                {
                    std::vector<float> features;
                    if (feedback.has_value()) features = feedback->features;
                    if (features.empty())
                    {
                        AnalysisAudioOptions opts;
                        opts.maxSeconds = 30.0;
                        const auto audio = readAnalysisAudio(file, opts);
                        if (audio.buffer.getNumSamples() > 0 && audio.sampleRate > 0.0)
                            features = AdaptiveClassifier::extractFeatures(audio.buffer, audio.sampleRate);
                    }
                    if (! features.empty())
                    {
                        const auto tagPreds = adaptive.predictTags(features, 3);
                        int added = 0;
                        for (const auto& pred : tagPreds)
                        {
                            if (added >= 3) break;
                            if (pred.score < 0.85f) continue;
                            if (! plausibleTag(pred.label, features)) continue;
                            if (proposedLabelsLower.count(pred.label.toLowerCase()) != 0) continue;
                            if (suppressedLabelsLower.count(pred.label.toLowerCase()) != 0) continue;
                            const int64_t targetTagId = findTagIdInOptions(options, pred.label);
                            if (targetTagId <= 0 || assigned.count(targetTagId) != 0
                                || suppressedSet.count(targetTagId) != 0)
                                continue;
                            AutoTagProposal prop;
                            prop.sampleId = id;
                            prop.filePath = record->filePath;
                            prop.fileName = record->fileName;
                            prop.canonicalType = pred.label;
                            prop.tagId = targetTagId;
                            prop.rule = AutoTagRule::SmartType;
                            prop.source = pred.source;
                            prop.confidence = pred.score;
                            prop.suggestedByModel = true;
                            prop.reason = reasonForModelPrediction(pred.source, pred.score);
                            prop.included = true;
                            prop.initiallyIncluded = true;
                            prop.fileSize = size;
                            prop.fileModified = modified;
                            if (result.proposals.size() < maxProposals)
                                result.proposals.push_back(std::move(prop));
                            else
                                result.truncated = true;
                            ++added;
                        }
                        adaptiveProposed = added > 0;
                    }
                }

                if (! adaptiveProposed && proposalsToProcess.empty() && decision.skip.has_value())
                {
                    if (decision.skip->code == "no-evidence")
                    {
                        ++result.noEvidence;
                    }
                    else
                    {
                        if (result.skipped.size() < maxSkippedRows) result.skipped.push_back(*decision.skip);
                        ++result.skippedCount;
                        std::lock_guard lock(stateMutex);
                        ++state.skipped;
                    }
                }
            }
            else if (! fileChanged && hasPrimaryTag && adaptive.hasV2TagPrototypes())
            {
                // Supplementary personal learned tags when cached V2 features exist (zero decode).
                const auto feedback = repo.feedbackFor(id);
                const auto features = cachedFeaturesV2(repo, *record, feedback);
                if (! features.empty())
                {
                    std::set<int64_t> assigned;
                    for (const auto& assignedTag : repo.tagsForSample(id))
                        assigned.insert(assignedTag.id);
                    const auto suppressed = repo.suppressedTagIds(id);
                    std::set<int64_t> suppressedSet(suppressed.begin(), suppressed.end());
                    std::set<juce::String> suppressedLabelsLower;
                    for (const auto& label : repo.suppressedTagLabels(id))
                        suppressedLabelsLower.insert(label.toLowerCase());
                    int added = 0;
                    for (const auto& pred : adaptive.predictTagsV2(features, 3))
                    {
                        if (added >= 2) break;
                        if (pred.source != "local_tag" || pred.score < adaptive.tagAcceptThreshold())
                            continue;
                        if (! plausibleTag(pred.label, features)) continue;
                        if (proposedLabelsLower.count(pred.label.toLowerCase()) != 0) continue;
                        if (suppressedLabelsLower.count(pred.label.toLowerCase()) != 0) continue;
                        const int64_t targetTagId = findTagIdInOptions(options, pred.label);
                        if (targetTagId <= 0 || assigned.count(targetTagId) != 0
                            || suppressedSet.count(targetTagId) != 0)
                            continue;
                        AutoTagProposal prop;
                        prop.sampleId = id;
                        prop.filePath = record->filePath;
                        prop.fileName = record->fileName;
                        prop.canonicalType = pred.label;
                        prop.tagId = targetTagId;
                        prop.rule = AutoTagRule::SmartType;
                        prop.source = pred.source;
                        prop.confidence = pred.score;
                        prop.suggestedByModel = true;
                        prop.included = true;
                        prop.initiallyIncluded = true;
                        prop.reason = reasonForModelPrediction(pred.source, pred.score);
                        prop.fileSize = size;
                        prop.fileModified = modified;
                        if (result.proposals.size() < maxProposals)
                            result.proposals.push_back(std::move(prop));
                        else
                            result.truncated = true;
                        ++added;
                    }
                }
            }
            else if (! fileChanged && proposalsToProcess.empty() && decision.skip.has_value())
            {
                if (decision.skip->code == "no-evidence")
                {
                    ++result.noEvidence;
                }
                else
                {
                    if (result.skipped.size() < maxSkippedRows) result.skipped.push_back(*decision.skip);
                    ++result.skippedCount;
                    std::lock_guard lock(stateMutex);
                    ++state.skipped;
                }
            }
            ++result.checked;
        }
        catch (const std::exception& e)
        {
            std::lock_guard lock(stateMutex);
            ++state.errors;
            state.lastError = juce::String::fromUTF8(e.what());
            ++result.errors;
        }
        AutoTagProgress snapshot;
        {
            std::lock_guard lock(stateMutex);
            ++state.processed;
            state.proposals = (int) result.proposals.size();
            snapshot = state;
        }
        if (onSample) onSample(snapshot);
        if (result.truncated) break;
    }
    if (! result.proposals.empty())
    {
        std::vector<int64_t> proposalIds;
        proposalIds.reserve(result.proposals.size());
        for (const auto& proposal : result.proposals) proposalIds.push_back(proposal.sampleId);
        const auto assigned = repo.tagsForSamples(proposalIds);
        for (auto& proposal : result.proposals)
        {
            const auto found = assigned.find(proposal.sampleId);
            if (found != assigned.end())
            {
                for (const auto& tag : found->second)
                    if (tag.id == proposal.tagId || (proposal.tagId <= 0 && tag.name.equalsIgnoreCase(proposal.canonicalType)))
                    { proposal.alreadyAssigned = true; break; }
            }
            if (proposal.alreadyAssigned)
            {
                proposal.included = false;
                ++result.alreadyAssigned;
            }
        }
        result.newAssignments = (int) result.proposals.size() - result.alreadyAssigned;
    }
    result.message = result.truncated
        ? "Stopped at the proposal limit; narrow the folder."
        : "Prepared " + juce::String(result.proposals.size()) + " proposal(s) for "
            + juce::String(result.checked) + " checked file(s)";
    {
        std::lock_guard lock(resultMutex);
        prepared = std::move(result);
        hasPrepared = true;
    }
    std::lock_guard lock(stateMutex);
    state.running = false;
    state.current.clear();
    if (state.cancelled)
    {
        state.stage = AutoTagStage::Cancelled;
        state.message = "AutoTag preparation cancelled; no tags were written";
    }
    else
    {
        state.stage = AutoTagStage::Complete;
        state.message = "AutoTag preparation complete";
    }
}
void AutoTagService::apply()
{
    std::set<int64_t> liveTags;
    for (const auto& tag : repo.tags()) liveTags.insert(tag.id);

    constexpr uint32_t autoTagColours[] = {
        0xffe05a5a, 0xffe08a45, 0xffe0b84a, 0xffd7dd6a, 0xff8fd06a,
        0xff4fb8c8, 0xff4f8fd0, 0xff7a6aea, 0xffa96ae0, 0xffd06ab8
    };

    for (auto& proposal : toApply)
    {
        if (proposal.tagId <= 0 && proposal.canonicalType.isNotEmpty())
        {
            int64_t tagId = 0;
            for (const auto& t : repo.tags())
                if (t.name.equalsIgnoreCase(proposal.canonicalType)) { tagId = t.id; break; }
            if (tagId == 0)
            {
                const auto colour = autoTagColours[repo.tags().size() % std::size(autoTagColours)];
                try { tagId = repo.createTag(proposal.canonicalType, colour); }
                catch (...) {}
            }
            if (tagId > 0)
            {
                proposal.tagId = tagId;
                liveTags.insert(tagId);
            }
        }
    }

    AutoTagApplyResult result;
    std::vector<SampleRepository::TagPair> succeededPairs;
    for (size_t start = 0; start < toApply.size(); start += (size_t) batchSize)
    {
        if (cancelled)
        {
            result.cancelled = true;
            break;
        }
        const size_t end = std::min(toApply.size(), start + (size_t) batchSize);
        std::vector<SampleRepository::TagPair> pairs;
        int rejected = 0;
        for (size_t i = start; i < end; ++i)
        {
            const auto& proposal = toApply[i];
            {
                std::lock_guard lock(stateMutex);
                state.current = proposal.fileName;
            }
            bool valid = proposal.sampleId > 0 && proposal.tagId > 0
                && liveTags.count(proposal.tagId) != 0
                && repo.findById(proposal.sampleId).has_value();
            if (valid)
            {
                const juce::File file(proposal.filePath);
                valid = file.existsAsFile()
                    && file.getSize() == proposal.fileSize
                    && fileModified(file) == proposal.fileModified;
            }
            if (! valid) { ++rejected; continue; }
            pairs.push_back({ proposal.sampleId, proposal.tagId });
        }
        SampleRepository::TagAssignmentOutcome outcome;
        try
        {
            outcome = repo.assignTagPairs(pairs, [this] { return cancelled.load(); });
            if (outcome.added > 0)
            {
                // Only the pairs the person ticked in the review become evidence; the row's other
                // tags keep whatever provenance they already had.
                std::map<int64_t, std::vector<int64_t>> byTag;
                for (const auto& pair : pairs)
                {
                    byTag[pair.tagId].push_back(pair.sampleId);
                    succeededPairs.push_back(pair);
                }
                for (const auto& [tagId, sampleIds] : byTag)
                {
                    try { repo.recordTagEvidence(sampleIds, tagId, true); }
                    catch (...) {}
                }
            }
        }
        catch (const std::exception& batchError)
        {
            for (const auto& pair : pairs)
            {
                if (cancelled) break;
                try
                {
                    const auto single = repo.assignTagPairs({ pair },
                        [this] { return cancelled.load(); });
                    if (single.cancelled) { outcome.cancelled = true; break; }
                    if (single.added > 0)
                    {
                        outcome.added += single.added;
                        succeededPairs.push_back(pair);
                        try { repo.recordTagEvidence(pair.sampleId, pair.tagId, true); }
                        catch (...) {}
                    }
                }
                catch (const std::exception& fileError)
                {
                    ++result.errors;
                    std::lock_guard lock(stateMutex);
                    state.lastError = juce::String::fromUTF8(fileError.what());
                }
            }
            if (result.errors == 0 && ! outcome.cancelled)
            {
                std::lock_guard lock(stateMutex);
                if (state.lastError.isEmpty()) state.lastError = juce::String::fromUTF8(batchError.what());
            }
        }
        if (outcome.cancelled)
        {
            result.cancelled = true;
            break;
        }
        result.applied += outcome.added;
        result.rejected += rejected;
        AutoTagProgress snapshot;
        {
            std::lock_guard lock(stateMutex);
            state.processed += (int) (end - start);
            state.applied = result.applied;
            state.errors = result.rejected + result.errors;
            snapshot = state;
        }
        if (onApplyBatch) onApplyBatch(snapshot);
    }
    result.errors += result.rejected;
    for (const auto& rej : toReject)
    {
        if (cancelled) break;
        if (rej.sampleId <= 0) continue;
        if (rej.tagId > 0)
        {
            try { repo.suppressTag(rej.sampleId, rej.tagId); ++result.suppressed; }
            catch (...) {}
        }
        else if (rej.canonicalType.isNotEmpty())
        {
            try { repo.suppressTagLabel(rej.sampleId, rej.canonicalType); ++result.suppressed; }
            catch (...) {}
        }
    }
    if (toApply.empty() && result.suppressed > 0)
    {
        std::lock_guard lock(stateMutex);
        state.processed = result.suppressed;
    }
    toReject.clear();
    if (result.applied > 0)
    {
        std::vector<int64_t> appliedIds;
        for (const auto& pair : succeededPairs)
            if (pair.sampleId > 0) appliedIds.push_back(pair.sampleId);
        std::sort(appliedIds.begin(), appliedIds.end());
        appliedIds.erase(std::unique(appliedIds.begin(), appliedIds.end()), appliedIds.end());

        for (auto id : appliedIds)
        {
            if (cancelled) break;
            const auto record = repo.findById(id);
            if (! record) continue;
            const juce::File f(record->filePath);
            if (! f.existsAsFile()) continue;

            std::vector<float> features;
            std::vector<float> featuresV2;
            int featureSchema = 0;
            bool storedTypeConfirmed = false;
            const auto feedback = repo.feedbackFor(id);
            if (feedback.has_value())
            {
                features = feedback->features;
                featuresV2 = feedback->featuresV2;
                featureSchema = feedback->featureSchema;
                storedTypeConfirmed = feedback->typeConfirmed;
            }
            if (featuresV2.empty())
                featuresV2 = cachedFeaturesV2(repo, *record, std::nullopt);
            const bool needV1 = features.empty();
            const bool needV2 = featureSchema < 2 || featuresV2.empty();
            AnalysisAudio audio;
            if (needV1 || featuresV2.empty())
            {
                AnalysisAudioOptions opts;
                opts.maxSeconds = 30.0;
                audio = readAnalysisAudio(f, opts);
                if (needV1 && ! audio.ok()) continue;
            }
            if (needV1)
            {
                features = AdaptiveClassifier::extractFeatures(audio.buffer, audio.sampleRate);
                if (features.empty()) continue;
            }
            if (featuresV2.empty() && audio.ok())
            {
                const auto vector = FeatureExtractorV2::extract(audio.buffer, audio.sampleRate);
                if (vector.ok()) featuresV2 = vector.values;
            }

            const auto sampleTags = repo.tagsForSample(id);
            juce::StringArray allTagNames;
            for (const auto& t : sampleTags) allTagNames.add(t.name);
            // Only tags with evidence are learned or exported; an inherited catalog tag is not a
            // confirmation. The checked proposal(s) just became evidence.
            const auto tagNames = repo.confirmedTagNames(id);

            juce::String type;
            bool typeConfirmed = storedTypeConfirmed;
            const auto currentOverrides = repo.smartOverrides(id);
            const auto it = currentOverrides.find(SmartField::Type);
            if (it != currentOverrides.end() && ! it->second.cleared && ! it->second.notApplicable)
            {
                type = it->second.textValue;
                typeConfirmed = typeConfirmed || type.isNotEmpty();
            }
            else if (feedback.has_value() && storedTypeConfirmed && feedback->targetType.isNotEmpty())
                type = feedback->targetType;
            else if (const auto res = repo.smartResult(id))
                type = res->type;

            // The review dialog only applies proposals the person ticked, so this is an approved
            // label, not an unreviewed guess. A row the person wrote keeps its type and origin;
            // only its tag list refreshes.
            repo.recordFeedback(id, type, tagNames, features, SampleRepository::FeedbackOrigin::approved);
            if (needV2 && ! featuresV2.empty())
            {
                repo.setFeedbackV2(id, featuresV2);
                if (record->fileHash.isNotEmpty())
                {
                    try
                    {
                        MlFeedbackRepository::SampleVector sv;
                        sv.sampleId = id;
                        sv.fileHash = record->fileHash;
                        sv.featureVersion = FeatureExtractorV2::version();
                        sv.values = featuresV2;
                        repo.storeSampleVector(sv);
                    }
                    catch (...) {}
                }
            }
            const auto groupKey = record->fileHash;
            AcousticClassifierService::getSharedAdaptiveClassifier().updatePrototype(
                id, type, allTagNames, features, featuresV2, typeConfirmed, tagNames, groupKey);
        }
    }
    result.message = result.cancelled
        ? "Cancelled; " + juce::String(result.applied) + " assignment(s) kept"
        : (result.applied == 0 && result.suppressed > 0
            ? "Recorded " + juce::String(result.suppressed) + " rejected suggestion(s)"
            : "Applied " + juce::String(result.applied) + " assignment(s)");
    {
        std::lock_guard lock(resultMutex);
        applied = result;
    }
    std::lock_guard lock(stateMutex);
    state.running = false;
    state.stage = result.cancelled ? AutoTagStage::Cancelled : AutoTagStage::Complete;
    state.message = result.message;
    state.cancelled = result.cancelled;
}
} // namespace sonicator
