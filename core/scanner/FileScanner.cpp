#include "FileScanner.h"
#include "core/files/FileDisposal.h"
#include "core/audio/FormatRegistry.h"
#include "core/ableton/AbletonPacks.h"
#include "core/reason/ReasonPatch.h"
#include "core/kurzweil/KrzFile.h"
#include <stdexcept>
namespace sonicator {
bool FileScanner::isMetadataOnlyFormat(const juce::File& f)
{
    // Tracker modules are indexed by identity and header metadata; their PCM is decoded only
    // when the module is opened, never during a library scan.
    return FormatRegistry::instance().isMetadataOnly(f);
}
bool FileScanner::isSupportedFormat(const juce::File& f)
{
    // Batch Processing writes a hidden same-folder temporary while encoding; a crash can leave it
    // behind and a rescan must never index partial audio as a sample.
    if (f.getFileName().containsIgnoreCase(".batchtmp")) return false;
    // A Kurzweil set is one row: its later parts are data only and are joined on load.
    if (krz::continuationPartNumber(f) >= 2) return false;
    const auto& registry = FormatRegistry::instance();
    if (registry.isMetadataOnly(f)) return true;
    if (! registry.isIndexedAudioExtension(f)) return false;
    // Ableton factory AIFC samples use the closed "able" codec and only Live can decode them.
    if (isAbletonProtectedSample(f)) return false;
    if (f.getFileName().startsWith("._"))
        if (auto input = f.createInputStream())
            if (input->readIntBigEndian() == 0x00051607) return false; // AppleDouble, not audio.
    return true;
}
std::vector<AudioFileInfo> FileScanner::scanDirectory(const juce::File& dir, CancelCheck cancel,
                                                      const std::function<bool(const juce::File&)>& shouldSkip,
                                                      const DiscoveryProgress& onProgress)
{
    if (! dir.isDirectory()) throw std::runtime_error("Library folder is unavailable");
    std::vector<AudioFileInfo> out;
    if (dir.getFileName().startsWith(files::pendingDeletePrefix) || isReasonPackPreview(dir)) return out;
    std::vector<juce::File> pending { dir };
    size_t visited = 0;
    juce::File current = dir;
    double lastUpdate = 0;
    auto publish = [&](bool force)
    {
        if (!onProgress) return;
        const auto now = juce::Time::getMillisecondCounterHiRes();
        if (force || now - lastUpdate >= 120.0)
        {
            lastUpdate = now;
            onProgress(current, visited, out.size());
        }
    };
    while (! pending.empty())
    {
        if (cancel && cancel()) return out;
        current = pending.back();
        pending.pop_back();
        ++visited;
        publish(visited == 1);
        for (const auto& entry : juce::RangedDirectoryIterator(current, false, "*", juce::File::findFilesAndDirectories,
                                                             juce::File::FollowSymlinks::no))
        {
            if (cancel && cancel()) return out;
            auto f = entry.getFile();
            if (shouldSkip && shouldSkip(f)) continue;
            if (entry.isDirectory()) { if (! f.isSymbolicLink() && !f.getFileName().startsWith(files::pendingDeletePrefix)
                                       && !isReasonPackPreview(f)) pending.push_back(f); }
            else if (isSupportedFormat(f))
            {
               #if JUCE_MAC
                // The macOS iterator drops fractional seconds. Match the timestamp used by the index.
                const auto modified = f.getLastModificationTime();
               #else
                const auto modified = entry.getModificationTime();
               #endif
                out.push_back({f, entry.getFileSize(), modified.toMilliseconds()});
                if (onProgress && (out.size() % 32 == 1)) publish(false);
            }
        }
    }
    publish(true);
    return out;
}
juce::String FileScanner::computeFileHash(const juce::File& f, CancelCheck cancel)
{
    auto stream = f.createInputStream();
    if (! stream) throw std::runtime_error("Cannot open file for hashing");
    class CheckedStream final : public juce::InputStream
    {
    public:
        CheckedStream(juce::InputStream& s, CancelCheck c) : input(s), check(std::move(c)) {}
        juce::int64 getTotalLength() override { return input.getTotalLength(); }
        juce::int64 getPosition() override { return input.getPosition(); }
        bool setPosition(juce::int64 p) override { return input.setPosition(p); }
        bool isExhausted() override { return interrupted || input.isExhausted(); }
        int read(void* dest, int bytes) override
        {
            if (check && check()) { interrupted = true; return 0; }
            return input.read(dest, juce::jmin(bytes, 65536));
        }
        bool interrupted = false;
    private:
        juce::InputStream& input;
        CancelCheck check;
    } checked(*stream, std::move(cancel));
    auto hash = juce::SHA256(checked).toHexString();
    if (checked.interrupted) throw std::runtime_error("Cancelled");
    if (stream->getStatus().failed()) throw std::runtime_error("File read failed during hashing");
    return hash;
}
}
