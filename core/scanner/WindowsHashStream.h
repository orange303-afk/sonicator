#pragma once
#include "FileScanner.h"
#if JUCE_WINDOWS
 #ifndef NOMINMAX
  #define NOMINMAX
 #endif
 #include <windows.h>
 #include <bcrypt.h>
 #include <stdexcept>
 #pragma comment(lib, "bcrypt.lib")

namespace sonicator {
// Keep a digest of the contiguous prefix, independent of the decoder's read
// position. A metadata probe may jump to the end and then return to the PCM.
// Only new, consecutive bytes enter SHA-256. finish() covers any remaining tail.
class WindowsHashStream final : public juce::FileInputStream
{
public:
    WindowsHashStream(const juce::File& file, juce::int64 expectedSize)
        : FileInputStream(file), length(expectedSize)
    {
        if (openedOk() && length > 0 && getTotalLength() == length && provider() != nullptr)
            valid = BCryptCreateHash(provider(), &hash, nullptr, 0, nullptr, 0, 0) >= 0;
    }
    ~WindowsHashStream() override { if (hash != nullptr) BCryptDestroyHash(hash); }
    bool ready() const noexcept { return valid; }

    bool setPosition(juce::int64 position) override
    {
        const auto ok = FileInputStream::setPosition(position);
        if (!ok) valid = false;
        return ok;
    }

    int read(void* dest, int bytes) override
    {
        const auto start = getPosition();
        const int count = FileInputStream::read(dest, bytes);
        if (getStatus().failed() || (count <= 0 && bytes > 0 && start < length))
            valid = false;
        if (valid && start <= covered && start + count > covered)
        {
            const auto skip = (int)(covered - start);
            valid = BCryptHashData(hash, static_cast<PUCHAR>(dest) + skip, (ULONG)(count - skip), 0) >= 0;
            covered += count - skip;
        }
        return count;
    }

    juce::String finish(const CancelCheck& cancel)
    {
        if (valid && covered < length)
        {
            if (getPosition() != covered && !setPosition(covered)) valid = false;
            juce::HeapBlock<char> block(65536);
            while (valid && covered < length)
            {
                if (cancel && cancel()) throw std::runtime_error("Cancelled");
                const auto bytes = (int)juce::jmin<juce::int64>(65536, length - covered);
                if (read(block.getData(), bytes) != bytes) valid = false;
            }
        }
        UCHAR digest[32]{};
        if (!valid || covered != length || getTotalLength() != length
            || BCryptFinishHash(hash, digest, sizeof(digest), 0) < 0)
            throw std::runtime_error("File read or SHA-256 failed during hashing");
        valid = false;
        return juce::String::toHexString(digest, sizeof(digest), 0);
    }

private:
    static BCRYPT_ALG_HANDLE provider()
    {
        struct Provider
        {
            BCRYPT_ALG_HANDLE handle = nullptr;
            Provider()
            {
                if (BCryptOpenAlgorithmProvider(&handle, BCRYPT_SHA256_ALGORITHM, nullptr, 0) < 0)
                    handle = nullptr;
            }
            ~Provider() { if (handle != nullptr) BCryptCloseAlgorithmProvider(handle, 0); }
        };
        static const Provider shared;
        return shared.handle;
    }
    BCRYPT_HASH_HANDLE hash = nullptr;
    const juce::int64 length;
    juce::int64 covered = 0;
    bool valid = false;
};
} // namespace sonicator
#endif
