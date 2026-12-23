#pragma once
#include <juce_core/juce_core.h>

namespace sonicator::files
{
// What happens to a file that an operation has replaced or removed.
// Trash is recoverable through the operating system; DeletePermanently is not.
enum class DisposalPolicy { Trash, DeletePermanently };

juce::String disposalPolicyToString(DisposalPolicy);
DisposalPolicy disposalPolicyFromString(const juce::String&, DisposalPolicy fallback);
// "Move to Trash" / "Delete permanently" for a combo box or a confirmation line.
juce::String disposalPolicyLabel(DisposalPolicy);

struct DisposalOutcome
{
    bool ok = false;
    juce::String error;
    // Set when the file was neither trashed nor deleted; the path is still on disk.
    juce::File retained;
};

// Removes one regular file: to the platform Trash / Recycle Bin, or permanently.
// Directories and symbolic links are refused, so a link never decides what its target loses.
// A failed Trash move never falls back to permanent deletion.
// Empty means the object could not be verified. Rename changes ctime.
juce::String deletionStamp(const juce::File&, bool includeChangeTime = true);
bool renameWithoutReplacing(const juce::File& from, const juce::File& to);
bool intersectsProtectedPath(const juce::File&, const juce::File&, bool tree);
bool hasLinkedParent(const juce::File& file);
inline constexpr auto pendingDeletePrefix = ".sonicator-undo-";
juce::File makeStagedDeletionPath(const juce::File& original);
bool isStagedDeletionPath(const juce::File& staged, const juce::File& original);
DisposalOutcome stageFileDeletion(const juce::File& original, const juce::File& staged);
DisposalOutcome recycleStagedDeletion(const juce::File& staged);
DisposalOutcome restoreStagedDeletion(const juce::File& staged, const juce::File& original);

DisposalOutcome disposeFile(const juce::File& file, DisposalPolicy policy);
// Disposes a whole directory. Refuses links, mounted volumes and pending Sonicator undo data.
DisposalOutcome disposeFolder(const juce::File& folder, DisposalPolicy policy, juce::uint64 expectedId,
                              std::function<void()> afterInspection = {});
} // namespace sonicator::files
