#pragma once
#include <optional>
#include "AssetCompatibility.h"
#include <juce_core/juce_core.h>
namespace sonicator {
// Version of the measured DSP feature set stored in SampleRecord: duration, rate, bits,
// channels, peak, rms, centroid, rolloff, flatness and the file hash. Bump it only when
// that output changes, and record the change in docs/ARCHITECTURE.md.
inline constexpr int basicFeaturesVersion = 1;
// RX2/SF2 are indexed as library assets, not decoded audio: the row carries file identity and the
// metadata extracted by core/smart, so it is never mistaken for a measured Phase 1 result.
inline constexpr int metadataOnlyVersion = -1;
// Discovered, searchable audio awaiting its first analysis. Never a completed stamp.
inline constexpr int pendingAnalysisVersion = -2;
struct SampleRecord
{
    int64_t id = 0;
    juce::String filePath, fileName, fileHash, format, error;
    int64_t fileSize = 0, dateModified = 0, dateAnalyzed = 0;
    // The file's own creation time on disk, not the moment Sonicator first saw it. Zero when the
    // catalog predates the column and no pass has read the file yet.
    int64_t dateCreated = 0;
    double duration = 0, sampleRate = 0;
    int bitsPerSample = 0, numChannels = 0, version = 0;
    double peakLevel = 0, rmsLevel = 0;
    double spectralCentroid = 0, spectralRolloff = 0, spectralFlatness = 0;
    bool missing = false, starred = false;
    // The row's path is a symbolic link. Set when the file is analysed or when Sonicator itself
    // replaces a duplicate with a link, so a view can exclude aliases without statting every row.
    bool isLink = false;
    AssetCompatibility compatibility = AssetCompatibility::unknown;
    // A sample inside a disc image. The path is synthetic (<image>::<internal path>); the source
    // file itself is never extracted. Ordinary files leave these empty.
    juce::String containerPath, discEntry, discParent, discPartner, discPath;
    // Transient scan result. An empty value means the tag was absent, nullopt means unread.
    std::optional<juce::String> embeddedUcs;
    bool isDiscEntry() const { return containerPath.isNotEmpty(); }
};
}
