#include "SpectrogramCache.h"
#include <algorithm>
#include <array>
#include <cstring>
#include <map>
#include <mutex>

namespace sonicator
{
namespace
{
constexpr int cacheVersion = 1;
constexpr const char* magic = "SPS1";

juce::File cacheBase(const juce::File& source, const juce::File& folder)
{
    const auto hash = juce::String::toHexString(
        (juce::int64) spectrumCacheKey(source).hashCode64()).toLowerCase();
    return folder.getChildFile(hash.substring(0, 2)).getChildFile(hash + "-v" + juce::String(cacheVersion));
}

bool ensureDirectory(const juce::File& dir)
{
    for (int attempt = 0; attempt < 4; ++attempt)
    {
        if (dir.createDirectory().wasOk() || dir.isDirectory())
            return true;
    }
    return dir.isDirectory();
}

std::mutex folderMutex, maintenanceMutex;
std::atomic<juce::int64> budget { 10ll * 1024 * 1024 * 1024 };
struct Entry
{
    juce::File gridFile, imageFile;
    juce::int64 bytes = 0;
    juce::int64 modified = 0;
};
} // namespace

namespace
{
juce::File& testCacheFolder()
{
    static juce::File folder;
    return folder;
}
// The user's chosen location, resolved on every call so a component that keeps a reference to the
// default folder follows a change without being rebuilt. A spectra cache is bulk data: it belongs
// wherever the user keeps large files, not necessarily on the system disk.
juce::File& configuredCacheFolder()
{
    static juce::File folder;
    return folder;
}
} // namespace

void setSpectrumCacheFolderForTest(const juce::File& folder)
{
    const std::lock_guard lock(folderMutex);
    testCacheFolder() = folder;
}

void configureSpectrumCacheFolder(const juce::String& path)
{
    const std::lock_guard lock(folderMutex);

    configuredCacheFolder() = path.isNotEmpty() && juce::File::isAbsolutePath(path)
                                  ? juce::File(path) : juce::File();
}

juce::File defaultSpectrumCacheFolder()
{
    const std::lock_guard lock(folderMutex);
    if (testCacheFolder() != juce::File()) return testCacheFolder();
    if (configuredCacheFolder() != juce::File()) return configuredCacheFolder();
    return juce::File::getSpecialLocation(juce::File::userApplicationDataDirectory)
        .getChildFile("Sonicator/spectra");
}

juce::String spectrumCacheKey(const juce::File& source)
{
    return source.getFullPathName() + "|" + juce::String(source.getSize()) + "|"
        + juce::String((juce::int64) source.getLastModificationTime().toMilliseconds()) + "|v"
        + juce::String(cacheVersion);
}

juce::File spectrumCacheFile(const juce::File& source, const juce::String& extension,
                             const juce::File& folder)
{
    return cacheBase(source, folder).withFileExtension(extension);
}

bool spectrumCacheIsFresh(const juce::File& source, const juce::File& folder)
{
    return spectrumCacheFile(source, ".sps", folder).existsAsFile()
        && spectrumCacheFile(source, ".png", folder).existsAsFile();
}

juce::Colour spectrumPngColour(float level)
{
    const auto t = juce::jlimit(0.0f, 1.0f, level);
    const juce::Colour low { 0xff0c0c10 }, mid { 0xffa83d16 }, high { 0xffffe3b8 };
    return t < 0.6f ? low.interpolatedWith(mid, t / 0.6f)
                    : mid.interpolatedWith(high, (t - 0.6f) / 0.4f);
}

juce::Image renderSpectrumPng(const SpectrogramGrid& grid)
{
    if (! grid.valid()) return {};
    // The heat ramp is opaque. Avoid encoding a redundant alpha channel.
    juce::Image image(juce::Image::RGB, grid.columns, grid.rows, false, juce::SoftwareImageType{});
    if (!image.isValid()) return {};
    juce::Image::BitmapData data(image, juce::Image::BitmapData::writeOnly);
    const auto span = (float) (0.0 - grid.floorDb);
    for (int row = 0; row < grid.rows; ++row)
    {
        auto* line = reinterpret_cast<juce::PixelRGB*>(data.getLinePointer(grid.rows - 1 - row));
        for (int column = 0; column < grid.columns; ++column)
        {
            const auto level = span > 0.0f
                ? (grid.at(row, column) - (float) grid.floorDb) / span : 0.0f;
            line[column].set(spectrumPngColour(level).getPixelARGB());
        }
    }
    return image;
}

static bool encodeSpectrumGrid(const juce::String& key, const SpectrogramGrid& grid,
                               juce::MemoryOutputStream& out)
{
    out.write(magic, 4);
    out.writeInt(cacheVersion);
    out.writeString(key);
    out.writeInt(grid.rows);
    out.writeInt(grid.columns);
    out.writeInt(2048);
    out.writeDouble(grid.startSeconds);
    out.writeDouble(grid.endSeconds);
    out.writeDouble(grid.minFrequency);
    out.writeDouble(grid.maxFrequency);
    out.writeDouble(grid.floorDb);
    out.writeBool(grid.logFrequency);
    out.writeBool(grid.overview);
    // One byte per cell over floor..0 dB; a 0.35 dB step is finer than a screen can show.
    const auto span = (float) (0.0 - grid.floorDb);
    std::vector<uint8_t> quantized(grid.db.size());
    for (size_t i = 0; i < grid.db.size(); ++i)
    {
        const auto level = span > 0.0f ? (grid.db[i] - (float) grid.floorDb) / span : 0.0f;
        quantized[i] = (uint8_t) juce::jlimit(0, 255, (int) std::lround(level * 255.0f));
    }
    // Keep the v1 key and quantisation. SPSZ only changes the cell payload.
    juce::MemoryOutputStream compressed;
    {
        juce::GZIPCompressorOutputStream zip(compressed, 3);
        if (!zip.write(quantized.data(), quantized.size())) return false;
    }
    if (compressed.getDataSize() > 0 && compressed.getDataSize() < quantized.size())
    {
        const auto end = out.getPosition();
        out.setPosition(0);
        out.write("SPSZ", 4);
        out.setPosition(end);
        out.write(compressed.getData(), compressed.getDataSize());
    }
    else out.write(quantized.data(), quantized.size());

    return true;
}

static bool publishCacheFile(const juce::File& target, const juce::MemoryOutputStream& data)
{
    juce::TemporaryFile part(target);
    {
        auto stream = part.getFile().createOutputStream();
        if (!stream || !stream->write(data.getData(), data.getDataSize())) return false;
        stream->flush();
        if (stream->getStatus().failed()) return false;
    }
    return part.overwriteTargetFileWithTemporary();
}

std::optional<SpectralOverview> readSpectrumCache(const juce::File& source, const juce::File& folder)
{
    const auto sps = spectrumCacheFile(source, ".sps", folder);
    if (! sps.existsAsFile() || sps.getSize() < 32) return std::nullopt;
    juce::MemoryBlock block;
    if (! sps.loadFileAsData(block) || block.getSize() < 32) return std::nullopt;
    juce::MemoryInputStream in(block.getData(), block.getSize(), false);
    char header[4] {};
    in.read(header, 4);
    const bool compressed = std::memcmp(header, "SPSZ", 4) == 0;
    if (!compressed && std::memcmp(header, magic, 4) != 0) return std::nullopt;
    if (in.readInt() != cacheVersion) return std::nullopt;
    if (in.readString() != spectrumCacheKey(source)) return std::nullopt;

    SpectralOverview overview;
    auto& grid = overview.grid;
    grid.rows = in.readInt();
    grid.columns = in.readInt();
    const int fftSize = in.readInt();
    grid.startSeconds = in.readDouble();
    grid.endSeconds = in.readDouble();
    grid.minFrequency = in.readDouble();
    grid.maxFrequency = in.readDouble();
    grid.floorDb = in.readDouble();
    grid.logFrequency = in.readBool();
    grid.overview = in.readBool();
    if (fftSize <= 0 || grid.rows <= 0 || grid.columns <= 0 || grid.rows > 1024 || grid.columns > 8192)
        return std::nullopt;
    const size_t cells = (size_t) grid.rows * (size_t) grid.columns;
    std::vector<uint8_t> values(cells);
    if (compressed)
    {
        juce::GZIPDecompressorInputStream zip(in);
        if (zip.read(values.data(), (int)cells) != (int)cells) return std::nullopt;
    }
    else if (in.read(values.data(), (int)cells) != (int)cells) return std::nullopt;
    grid.db.resize(cells);
    const auto span = (float) (0.0 - grid.floorDb);
    for (size_t i = 0; i < cells; ++i)
    {
        const auto quantized = (float) values[i] / 255.0f;
        grid.db[i] = (float) grid.floorDb + quantized * span;
    }
    if (! grid.valid()) return std::nullopt;

    const auto png = spectrumCacheFile(source, ".png", folder);
    if (png.existsAsFile())
        overview.image = juce::ImageFileFormat::loadFrom(png);
    if (! overview.image.isValid()) overview.image = renderSpectrumPng(grid);
    // A freshness probe by a bulk scan is not an audition.
    if (!sps.getParentDirectory().isSymbolicLink() && !sps.isSymbolicLink()) sps.setLastModificationTime(juce::Time::getCurrentTime());
    return overview;
}

namespace
{
bool owned(const juce::File& file)
{
    juce::FileInputStream in(file);
    char tag[4] {};
    if (in.read(tag, 4) != 4 || (std::memcmp(tag, magic, 4) && std::memcmp(tag, "SPSZ", 4))
        || in.readInt() != cacheVersion) return false;
    juce::SubregionStream header(&in, 8, 32768, false);
    const auto key = header.readString();
    if (juce::String::toHexString((juce::int64) key.hashCode64()) + "-v1.sps" != file.getFileName()) return false;
    const auto png = file.withFileExtension(".png");
    if (!png.existsAsFile()) return true;
    juce::FileInputStream image(png);
    return juce::PNGImageFormat().canUnderstand(image);
}

struct CacheIndex
{
    juce::File folder;
    juce::int64 total = 0;
    std::map<std::pair<juce::int64, juce::String>, Entry> oldest;

    void add(const juce::File& file)
    {
        Entry entry { file, file.withFileExtension(".png") };
        entry.modified = file.getLastModificationTime().toMilliseconds();
        entry.bytes = file.getSize() + entry.imageFile.getSize();
        if (oldest.emplace(std::make_pair(entry.modified, file.getFullPathName()), entry).second)
            total += entry.bytes;
    }

    double lastScan = 0;
    void scan(const juce::File& root)
    {
        folder = root;
        lastScan = juce::Time::getMillisecondCounterHiRes();
        oldest.clear();
        total = 0;
        if (!root.isDirectory()) return;
        for (auto dir : root.findChildFiles(juce::File::findDirectories, false))
        {
            auto shard = dir.getFileName();
            if (shard.length() != 2 || !shard.containsOnly("0123456789abcdef") || dir.isSymbolicLink()) continue;
            for (auto file : dir.findChildFiles(juce::File::findFiles, false, "*-v1.sps"))
            {
                auto hash = file.getFileName().dropLastCharacters(7);
                if (hash.startsWith(shard) && hash.length() <= 16 && hash.containsOnly("0123456789abcdef")
                    && !file.isSymbolicLink() && !file.withFileExtension(".png").isSymbolicLink() && owned(file))
                    add(file);
            }
        }
    }

    void trim(int keep, juce::int64 bytes)
    {
        std::vector<juce::File> locked;
        while (!oldest.empty() && ((int)oldest.size() > keep || total > bytes))
        {
            auto entry = oldest.begin()->second;
            oldest.erase(oldest.begin());
            total -= entry.bytes;
            auto& file = entry.gridFile;
            auto& png = entry.imageFile;
            if (file.getParentDirectory().isSymbolicLink() || file.isSymbolicLink() || png.isSymbolicLink()) continue;
            // Another process or the preview may have refreshed the entry since the scan.
            if (file.getLastModificationTime().toMilliseconds() != entry.modified)
            {
                if (file.existsAsFile()) add(file);
                continue;
            }
            if (!owned(file)) continue;
            if ((png.existsAsFile() && !png.deleteFile()) || !file.deleteFile())
                locked.push_back(file);
        }
        for (const auto& file : locked) add(file);
    }
};
CacheIndex indexState;
std::mutex statsMutex;
juce::File statsFolder;
int statsCount = 0;
juce::int64 statsBytes = 0;

void publishStats()
{
    const std::lock_guard lock(statsMutex);
    statsFolder = indexState.folder;
    statsCount = (int)indexState.oldest.size();
    statsBytes = indexState.total;
}
}

// Settings can be opened while the startup scan is still walking a large folder.
int spectrumCacheFileCount(const juce::File& folder)
{
    const std::lock_guard lock(statsMutex);
    return statsFolder == folder ? statsCount : 0;
}

juce::int64 spectrumCacheBytes(const juce::File& folder)
{
    const std::lock_guard lock(statsMutex);
    return statsFolder == folder ? statsBytes : 0;
}

void configureSpectrumCacheLimit(int gigabytes)
{
    budget = juce::jlimit(1, 4096, gigabytes) * 1024ll * 1024 * 1024;
}

void pruneSpectrumCache(const juce::File& folder, int keep, juce::int64 maxBytes)
{
    const std::lock_guard lock(maintenanceMutex);
    indexState.scan(folder);
    indexState.trim(keep, maxBytes < 0 ? budget.load() : maxBytes);
    publishStats();
}

bool writeSpectrumCache(const juce::File& source, const SpectrogramGrid& grid, const juce::File& folder,
                        const std::function<bool()>& canPublish)
{
    if (!source.existsAsFile() || !grid.valid() || (canPublish && !canPublish())) return false;
    const auto key = spectrumCacheKey(source);
    // Compression and colour mapping are independent across workers. Only the
    // file replacements and the shared LRU index need to be serialized.
    juce::MemoryOutputStream encoded, imageData;
    if (!encodeSpectrumGrid(key, grid, encoded)) return false;
    const auto image = renderSpectrumPng(grid);
    const bool haveImage = image.isValid() && juce::PNGImageFormat().writeImageToStream(image, imageData);

    const std::lock_guard lock(maintenanceMutex);
    const auto file = spectrumCacheFile(source, ".sps", folder);
    if (!source.existsAsFile() || spectrumCacheKey(source) != key || (canPublish && !canPublish())) return false;
    const auto png = file.withFileExtension(".png");
    const bool newRoot = !folder.isDirectory();
    const bool replacing = file.existsAsFile();
    if (file.getParentDirectory().isSymbolicLink() || file.isSymbolicLink() || png.isSymbolicLink()
        || !ensureDirectory(file.getParentDirectory())) return false;
    const bool ok = publishCacheFile(file, encoded);
    // A valid grid remains useful even when its optional PNG cannot be written.
    if (ok && haveImage) publishCacheFile(png, imageData);
    if (newRoot || indexState.folder != folder
        || (!indexState.oldest.empty() && !indexState.oldest.begin()->second.gridFile.existsAsFile())
        || juce::Time::getMillisecondCounterHiRes() - indexState.lastScan > 300000)
        indexState.scan(folder);
    else if (replacing)
    {
        for (auto it = indexState.oldest.begin(); it != indexState.oldest.end(); ++it)
            if (it->second.gridFile == file)
            {
                indexState.total -= it->second.bytes;
                indexState.oldest.erase(it);
                break;
            }
        if (file.existsAsFile()) indexState.add(file);
    }
    else if (ok) indexState.add(file);
    indexState.trim(0x7fffffff, budget);
    publishStats();
    return ok;
}
} // namespace sonicator
