#include "AnalysisHandoff.h"
#include "core/audio/SonicatorFormats.h"
#include <juce_audio_formats/juce_audio_formats.h>
#include <algorithm>
#include <cmath>
#if JUCE_WINDOWS
 #ifndef NOMINMAX
  #define NOMINMAX
 #endif
 #include <windows.h>
#else
 #include <sys/stat.h>
#endif
namespace sonicator {
namespace {
int64_t prefixFrames(double rate, int channels, const AnalysisAudioOptions& options)
{
    return std::min<int64_t>((int64_t)std::llround(options.maxSeconds * rate),
                             options.maxDecodedBytes / (4 * (int64_t)channels));
}
}

juce::String AnalysisHandoff::sourceIdentity(const juce::File& file)
{
   #if JUCE_WINDOWS
    const auto handle = CreateFileW(file.getFullPathName().toWideCharPointer(), FILE_READ_ATTRIBUTES,
        FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr, OPEN_EXISTING, 0, nullptr);
    if (handle == INVALID_HANDLE_VALUE) return {};
    BY_HANDLE_FILE_INFORMATION info{};
    FILE_BASIC_INFO basic{};
    const bool ok = GetFileInformationByHandle(handle, &info)
        && GetFileInformationByHandleEx(handle, FileBasicInfo, &basic, sizeof(basic));
    CloseHandle(handle);
    if (!ok || basic.ChangeTime.QuadPart == 0 || !(info.nFileIndexHigh || info.nFileIndexLow)) return {};
    return juce::String((juce::int64)info.dwVolumeSerialNumber) + ":" + juce::String((juce::int64)info.nFileIndexHigh)
        + ":" + juce::String((juce::int64)info.nFileIndexLow) + ":" + juce::String(basic.ChangeTime.QuadPart)
        + ":" + juce::String(basic.LastWriteTime.QuadPart);
   #else
    struct stat info{};
    if (::stat(file.getFullPathName().toRawUTF8(), &info) != 0 || !info.st_ino) return {};
    #if JUCE_MAC
    const auto changed = info.st_ctimespec;
    #else
    const auto changed = info.st_ctim;
    #endif
    return juce::String((juce::int64)info.st_dev) + ":" + juce::String((juce::int64)info.st_ino)
        + ":" + juce::String((juce::int64)changed.tv_sec) + ":" + juce::String((juce::int64)changed.tv_nsec);
   #endif
}

AnalysisHandoff::Prefix AnalysisHandoff::reserve(const SampleRecord& row, int64_t frames)
{
    const auto count = std::min(frames, prefixFrames(row.sampleRate, row.numChannels, {}));
    const auto bytes = count * row.numChannels * 4;
    {
        std::lock_guard lock(mutex);
        if (count <= 0 || bytes > remaining) { ++misses; return {}; }
        remaining -= bytes;
        misses = 0;
    }
    Prefix result;
    result.audio.sampleRate = row.sampleRate;
    result.audio.truncated = frames > count;
    try { result.audio.buffer.setSize(row.numChannels, (int)count); }
    catch (const std::bad_alloc&)
    {
        std::lock_guard lock(mutex);
        remaining += bytes;
        probes = 0;
        return {};
    }
    return result;
}

void AnalysisHandoff::discard(Prefix& prefix)
{
    const auto bytes = 4LL * prefix.audio.buffer.getNumChannels() * prefix.audio.buffer.getNumSamples();
    if (bytes <= 0) return;
    prefix = {};
    std::lock_guard lock(mutex);
    remaining += bytes;
}

void AnalysisHandoff::commit(const SampleRecord& row, Prefix&& prefix)
{
    if (row.fileHash.isEmpty() || prefix.identity.isEmpty()) return;
    prefix.hash = row.fileHash;
    prefix.bytes = row.fileSize;
    prefix.modified = row.dateModified;
    std::lock_guard lock(mutex);
    try { prefixes.emplace(row.filePath, std::move(prefix)); }
    catch (const std::bad_alloc&) { probes = 0; }
}

AnalysisAudio AnalysisHandoff::take(const SampleRecord& row, const AnalysisAudioOptions& options)
{
    Prefix prefix;
    {
        std::lock_guard lock(mutex);
        auto node = prefixes.extract(row.filePath);
        if (node.empty()) return {};
        prefix = std::move(node.mapped());
    }
    auto& audio = prefix.audio;
    if (row.fileHash != prefix.hash || row.fileSize != prefix.bytes || row.dateModified != prefix.modified
        || row.sampleRate != audio.sampleRate || row.numChannels != audio.buffer.getNumChannels()
        || sourceIdentity(juce::File(row.filePath)) != prefix.identity) return {};
    const auto count = prefixFrames(audio.sampleRate, row.numChannels, options);
    if (count <= 0 || (audio.truncated && count > audio.buffer.getNumSamples())) return {};
    if (count < audio.buffer.getNumSamples())
    {
        audio.buffer.setSize(row.numChannels, (int)count, true);
        audio.truncated = true;
    }
    ++consumed;
    return std::move(audio);
}

AnalysisAudio readAnalysisAudio(const juce::File& file, const AnalysisAudioOptions& options,
                                const CancelCheck& cancel)
{
    AnalysisAudio out;
    if (cancel && cancel()) { out.error = "Cancelled"; return out; }
    juce::AudioFormatManager formats;
    registerSonicatorFormats(formats);
    std::unique_ptr<juce::AudioFormatReader> reader(formats.createReaderFor(file));
    if (reader == nullptr || reader->sampleRate <= 0 || reader->lengthInSamples <= 0
        || reader->numChannels == 0 || reader->numChannels > 64)
    {
        out.error = "unsupported, empty or corrupt audio file";
        return out;
    }
    const int64_t length = std::min<int64_t>(reader->lengthInSamples,
        prefixFrames(reader->sampleRate, (int)reader->numChannels, options));
    if (length <= 0) { out.error = "empty audio file"; return out; }
    out.buffer.setSize((int) reader->numChannels, (int) length);
    // Bound the interval between pause/cancel checkpoints even for long files.
    constexpr int block = 16384;
    for (int64_t start = 0; start < length; start += block)
    {
        const auto count = (int)std::min<int64_t>(block, length - start);
        if (!reader->read(&out.buffer, (int)start, count, start, true, true))
        {
            out.buffer.setSize(0, 0);
            out.error = "audio decode failed";
            return out;
        }
        if (cancel && cancel())
        {
            out.buffer.setSize(0, 0);
            out.error = "Cancelled";
            return out;
        }
    }
    out.sampleRate = reader->sampleRate;
    out.truncated = reader->lengthInSamples > length;
    return out;
}
} // namespace sonicator
