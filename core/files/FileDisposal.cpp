#include "FileDisposal.h"
#include <filesystem>
#include <map>
#if JUCE_WINDOWS
 #include <windows.h>
 #include <shobjidl.h>
#elif JUCE_MAC
 #include <stdio.h>
#elif JUCE_LINUX
 #include <fcntl.h>
 #include <sys/syscall.h>
 #include <unistd.h>
#endif
#if JUCE_MAC || JUCE_LINUX
 #include <sys/stat.h>
#endif

namespace sonicator::files
{
namespace
{
bool renameWithoutReplacing(const juce::File& from, const juce::File& to)
{
   #if JUCE_WINDOWS
    return MoveFileW(from.getFullPathName().toWideCharPointer(), to.getFullPathName().toWideCharPointer()) != 0;
   #elif JUCE_MAC
    return renamex_np(from.getFullPathName().toRawUTF8(), to.getFullPathName().toRawUTF8(), RENAME_EXCL) == 0;
   #elif JUCE_LINUX && defined(SYS_renameat2)
    return syscall(SYS_renameat2, AT_FDCWD, from.getFullPathName().toRawUTF8(),
                   AT_FDCWD, to.getFullPathName().toRawUTF8(), 1u /* RENAME_NOREPLACE */) == 0;
   #else
    return false;
   #endif
}
} // namespace

namespace
{
namespace fs = std::filesystem;
juce::String objectStamp(const juce::File& file, bool identityOnly, bool changeTime)
{
    juce::String id;
   #if JUCE_WINDOWS
    const auto handle = CreateFileW(file.getFullPathName().toWideCharPointer(), FILE_READ_ATTRIBUTES,
        FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr, OPEN_EXISTING,
        FILE_FLAG_BACKUP_SEMANTICS | (identityOnly ? 0 : FILE_FLAG_OPEN_REPARSE_POINT), nullptr);
    if (handle == INVALID_HANDLE_VALUE) return {};
    BY_HANDLE_FILE_INFORMATION info {};
    FILE_BASIC_INFO basic {};
    const bool ok = GetFileInformationByHandle(handle, &info)
        && (identityOnly || GetFileInformationByHandleEx(handle, FileBasicInfo, &basic, sizeof basic));
    CloseHandle(handle);
    if (!ok || !(info.nFileIndexHigh || info.nFileIndexLow)) return {};
    id << (int)info.dwVolumeSerialNumber << ":" << (int)info.nFileIndexHigh << ":" << (int)info.nFileIndexLow;
    if (identityOnly) return id;
    id << "/";
    if (info.dwFileAttributes & FILE_ATTRIBUTE_REPARSE_POINT) return {};
    id << ":" << basic.CreationTime.QuadPart << ":" << basic.LastWriteTime.QuadPart
       << ":" << (int)info.nFileSizeHigh << ":" << (int)info.nFileSizeLow;
    if (changeTime) id << "|" << basic.ChangeTime.QuadPart;
   #else
    struct stat info {};
    const auto* path = file.getFullPathName().toRawUTF8();
    if ((identityOnly ? ::stat(path, &info) : ::lstat(path, &info)) != 0 || !info.st_ino) return {};
    id << (juce::int64)info.st_dev << ":" << (juce::int64)info.st_ino;
    if (identityOnly) return id;
    id << "/";
    if (!S_ISREG(info.st_mode) && !S_ISDIR(info.st_mode)) return {};
   #if JUCE_MAC
    const auto modified = info.st_mtimespec, changed = info.st_ctimespec;
    id << ":" << info.st_birthtimespec.tv_sec << ":" << info.st_birthtimespec.tv_nsec;
   #else
    const auto modified = info.st_mtim, changed = info.st_ctim;
   #endif
    id << ":" << info.st_size << ":" << modified.tv_sec << ":" << modified.tv_nsec;
    if (changeTime) id << "|" << changed.tv_sec << ":" << changed.tv_nsec;
   #endif
    return id;
}

juce::File fromNativePath(const fs::path& path)
{
    const auto utf8 = path.u8string();
    return juce::File(juce::String::fromUTF8(reinterpret_cast<const char*>(utf8.c_str())));
}

#if JUCE_LINUX
juce::StringArray mountRecords()
{
    juce::StringArray lines;
    juce::File("/proc/self/mountinfo").readLines(lines);
    // JUCE's addLines includes an empty final element for the terminating LF.
    // Reject partial reads and leave malformed interior records for validation.
    if (lines.isEmpty() || lines[lines.size() - 1].isNotEmpty()) return {};
    lines.remove(lines.size() - 1);
    return lines;
}

// A bind mount can start *inside* the protected tree. Its visible parents
// then never include the protected directory, even after realpath().
bool mountedBelow(const fs::path& ancestor, const fs::path& child)
{
    const auto lines = mountRecords();
    struct Location { juce::String device; fs::path path; size_t depth = 0; };
    Location parentLocation, childLocation;
    const auto decode = [](const juce::String& field)
    {
        return fs::path(field.replace("\\040", " ").replace("\\011", "\t")
            .replace("\\012", "\n").replace("\\134", "\\").toStdString());
    };
    for (const auto& line : lines)
    {
        const auto fields = juce::StringArray::fromTokens(line, " ", {});
        if (fields.size() < 5) return true;
        const auto mount = decode(fields[4]);
        const auto locate = [&](const fs::path& path, Location& location)
        {
            if (mount.native().size() <= location.depth) return;
            const auto relative = path.lexically_relative(mount);
            if (relative.empty() || *relative.begin() == "..") return;
            location = { fields[2], relative == "." ? decode(fields[3]) : decode(fields[3]) / relative,
                         mount.native().size() };
        };
        locate(ancestor, parentLocation);
        locate(child, childLocation);
    }
    if (!parentLocation.depth || !childLocation.depth) return true;
    const auto relative = childLocation.path.lexically_relative(parentLocation.path);
    return parentLocation.device == childLocation.device && !relative.empty() && *relative.begin() != "..";
}
#endif

}

juce::String deletionStamp(const juce::File& file, bool changeTime)
{
    return objectStamp(file, false, changeTime);
}

bool intersectsProtectedPath(const juce::File& candidate, const juce::File& path, bool tree)
{
    if (path == juce::File()) return false;
    const auto contains = [](const juce::File& ancestor, juce::File child)
    {
        if (ancestor == child || child.isAChildOf(ancestor)) return true;
        const auto identity = objectStamp(ancestor, true, false);
        if (identity.isEmpty())
        {
            std::error_code error;
            const auto status = fs::symlink_status(fs::u8path(ancestor.getFullPathName().toRawUTF8()), error);
            return fs::exists(status) || (error && error != std::errc::no_such_file_or_directory);
        }
        for (;;)
        {
            std::error_code ec;
            const auto native = fs::u8path(child.getFullPathName().toRawUTF8());
            const auto status = fs::symlink_status(native, ec);
            if (ec && ec != std::errc::no_such_file_or_directory) return true;
            if (fs::exists(status))
            {
                const auto resolved = fs::canonical(native, ec);
                if (ec) return true;
               #if JUCE_LINUX
                const auto root = fs::canonical(fs::u8path(ancestor.getFullPathName().toRawUTF8()), ec);
                if (ec || mountedBelow(root, resolved)) return true;
               #endif
                for (auto current = fromNativePath(resolved);; current = current.getParentDirectory())
                {
                    const auto id = objectStamp(current, true, false);
                    if (id.isEmpty() || id == identity) return true;
                    if (current == current.getParentDirectory()) return false;
                }
            }
            if (child == child.getParentDirectory()) return true;
            child = child.getParentDirectory();
        }
    };
    return contains(candidate, path) || (tree && contains(path, candidate));
}

bool hasLinkedParent(const juce::File& file)
{
    auto parent = file.getParentDirectory();
    while (parent != parent.getParentDirectory())
    {
        if (parent.isSymbolicLink()) return true;
        parent = parent.getParentDirectory();
    }
    return false;
}

juce::File makeStagedDeletionPath(const juce::File& original)
{
    return original.getSiblingFile(juce::String(pendingDeletePrefix) + juce::Uuid().toString())
        .getChildFile(original.getFileName());
}

bool isStagedDeletionPath(const juce::File& staged, const juce::File& original)
{
    const auto folder = staged.getParentDirectory();
    const auto name = folder.getFileName();
    const auto id = name.fromFirstOccurrenceOf(pendingDeletePrefix, false, false);
    return staged != juce::File() && original != juce::File()
        && name.startsWith(pendingDeletePrefix) && id.length() == 32
        && id.containsOnly("0123456789abcdefABCDEF")
        && folder.getParentDirectory() == original.getParentDirectory()
        && original.getFileName() == staged.getFileName() && !hasLinkedParent(staged);
}

DisposalOutcome stageFileDeletion(const juce::File& original, const juce::File& staged)
{
    if (!original.existsAsFile() || original.isSymbolicLink())
        return { false, "Cannot stage this file: " + original.getFullPathName(), original };
    const auto folder = staged.getParentDirectory();
    if (!isStagedDeletionPath(staged, original) || folder.exists() || folder.createDirectory().failed())
        return { false, "Could not create the undo folder: " + folder.getFullPathName(), original };
    if (!renameWithoutReplacing(original, staged))
    {
        if (!folder.isSymbolicLink() && folder.getNumberOfChildFiles(juce::File::findFilesAndDirectories) == 0)
            folder.deleteFile();
        return { false, "Could not move file for undo: " + original.getFullPathName(), original };
    }
    return { true, {}, staged };
}

DisposalOutcome restoreStagedDeletion(const juce::File& staged, const juce::File& original)
{
    const auto folder = staged.getParentDirectory();
    if (staged.isSymbolicLink() || !staged.existsAsFile() || !isStagedDeletionPath(staged, original))
        return { false, "Cannot restore file from: " + staged.getFullPathName(), staged };
    if (!renameWithoutReplacing(staged, original))
        return { false, "Could not restore file to: " + original.getFullPathName()
                        + "\nThe file is still at: " + staged.getFullPathName(), staged };
    if (folder.getNumberOfChildFiles(juce::File::findFilesAndDirectories) == 0) folder.deleteFile();
    return { true, {}, {} };
}

namespace
{
DisposalOutcome moveToSystemTrash(const juce::File& path)
{
   #if JUCE_WINDOWS
    const auto com = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
    HRESULT result = com;
    BOOL aborted = TRUE;
    IFileOperation* operation = nullptr;
    IShellItem* item = nullptr;
    if (SUCCEEDED(com) || com == RPC_E_CHANGED_MODE)
        result = CoCreateInstance(CLSID_FileOperation, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&operation));
    if (SUCCEEDED(result))
        result = operation->SetOperationFlags(FOFX_RECYCLEONDELETE | FOF_SILENT | FOF_NOERRORUI
                                              | FOFX_EARLYFAILURE | FOF_WANTNUKEWARNING);
    if (SUCCEEDED(result))
        result = SHCreateItemFromParsingName(path.getFullPathName().toWideCharPointer(), nullptr,
                                            IID_PPV_ARGS(&item));
    if (SUCCEEDED(result)) result = operation->DeleteItem(item, nullptr);
    if (SUCCEEDED(result)) result = operation->PerformOperations();
    if (SUCCEEDED(result)) result = operation->GetAnyOperationsAborted(&aborted);
    if (item != nullptr) item->Release();
    if (operation != nullptr) operation->Release();
    if (SUCCEEDED(com)) CoUninitialize();
    if (SUCCEEDED(result) && !aborted && !path.exists()) return { true, {}, {} };
   #else
    if (path.moveToTrash() && !path.exists()) return { true, {}, {} };
   #endif
    return { false, "Could not move to Trash: " + path.getFullPathName(), path };
}
}

DisposalOutcome recycleStagedDeletion(const juce::File& staged)
{
    if (!staged.existsAsFile() || staged.isSymbolicLink() || staged.getParentDirectory().isSymbolicLink())
        return { false, "Cannot recycle staged file: " + staged.getFullPathName(), staged };
    return moveToSystemTrash(staged);
}

juce::String disposalPolicyToString(const DisposalPolicy policy)
{
    return policy == DisposalPolicy::DeletePermanently ? "delete" : "trash";
}

DisposalPolicy disposalPolicyFromString(const juce::String& text, const DisposalPolicy fallback)
{
    const auto value = text.trim().toLowerCase();
    if (value == "delete" || value == "permanent" || value == "permanently")
        return DisposalPolicy::DeletePermanently;
    if (value == "trash" || value == "recycle") return DisposalPolicy::Trash;
    return fallback;
}

juce::String disposalPolicyLabel(const DisposalPolicy policy)
{
    return policy == DisposalPolicy::DeletePermanently ? "Delete permanently" : "Move to Trash";
}

DisposalOutcome disposeFile(const juce::File& file, const DisposalPolicy policy)
{
    if (! file.exists()) return { false, "File not found: " + file.getFullPathName(), file };
    if (file.isDirectory())
        return { false, "Not a file: " + file.getFullPathName(), file };
    // A link is not the file the user selected; deleting through it would remove the original.
    if (file.isSymbolicLink())
        return { false, "Symbolic link is left in place: " + file.getFullPathName(), file };
    if (policy == DisposalPolicy::Trash)
    {
        // Never a fallback to deleteFile(): a failed Trash move keeps the file and reports it.
        if (! file.moveToTrash())
            return { false, "Could not move the file to Trash: " + file.getFullPathName(), file };
        return { true, {}, {} };
    }
    if (! file.deleteFile())
        return { false, "Could not delete the file: " + file.getFullPathName(), file };
    return { true, {}, {} };
}

DisposalOutcome disposeFolder(const juce::File& folder, DisposalPolicy policy, juce::uint64 expectedId,
                              std::function<void()> afterInspection)
{
   #if JUCE_WINDOWS
    const auto path = folder.getFullPathName();
    if (path.startsWith("\\\\"))
    {
        auto segments = juce::StringArray::fromTokens(path, "\\", {});
        segments.removeEmptyStrings();
        if (segments.size() <= 2) return { false, "Cannot remove a network share root: " + path, folder };
    }
   #endif
    const auto unchanged = [&]
    {
        return folder != folder.getParentDirectory() && folder.isDirectory() && !folder.isSymbolicLink()
            && !hasLinkedParent(folder) && expectedId != 0 && folder.getFileIdentifier() == expectedId;
    };
    if (!unchanged()) return { false, "Folder is unavailable or has changed: " + folder.getFullPathName(), folder };

   #if JUCE_LINUX
    // Bind mounts can have the same device number as their parent.
    const auto mountInfo = mountRecords();
    if (mountInfo.isEmpty()) return { false, "Cannot verify the folder's mount points.", folder };
    for (const auto& line : mountInfo)
    {
        const auto fields = juce::StringArray::fromTokens(line, " ", {});
        if (fields.size() < 5) return { false, "Cannot verify the folder's mount points.", folder };
        const juce::File mount(fields[4].replace("\\040", " ").replace("\\011", "\t")
                                      .replace("\\012", "\n").replace("\\134", "\\"));
        if (mount == folder || mount.isAChildOf(folder))
            return { false, "Folder contains a mount point: " + mount.getFullPathName(), folder };
    }
   #endif

   #if JUCE_MAC || JUCE_LINUX
    const auto volume = [](const juce::File& path, struct stat& info)
    {
        return lstat(path.getFullPathName().toRawUTF8(), &info) == 0;
    };
    struct stat parentInfo {};
    if (!volume(folder.getParentDirectory(), parentInfo))
        return { false, "Cannot inspect the folder location: " + folder.getFullPathName(), folder };
   #endif
    using Tree = std::map<juce::String, juce::String>;
    const auto inspect = [&](Tree& snapshot)
    {
        std::vector<juce::File> directories { folder };
        while (!directories.empty())
        {
            const auto directory = directories.back();
            directories.pop_back();
           #if JUCE_MAC || JUCE_LINUX
            struct stat info {};
            if (!volume(directory, info) || !S_ISDIR(info.st_mode) || info.st_dev != parentInfo.st_dev)
                return false;
           #endif
           #if JUCE_WINDOWS
            const auto listing = CreateFileW(directory.getFullPathName().toWideCharPointer(), FILE_LIST_DIRECTORY,
                FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr, OPEN_EXISTING,
                FILE_FLAG_BACKUP_SEMANTICS | FILE_FLAG_OPEN_REPARSE_POINT, nullptr);
            if (listing == INVALID_HANDLE_VALUE) return false;
            CloseHandle(listing);
           #endif
            const auto before = deletionStamp(directory);
            if (before.isEmpty() || directory.getFileName().startsWithIgnoreCase(pendingDeletePrefix))
                return false;
            snapshot[directory.getFullPathName()] = before;
            std::error_code ec;
            fs::directory_iterator it(fs::u8path(directory.getFullPathName().toRawUTF8()), ec);
            for (; !ec && it != fs::directory_iterator(); it.increment(ec))
            {
                const auto child = fromNativePath(it->path());
                const auto stamp = deletionStamp(child);
                if (stamp.isEmpty() || child.getFileName().startsWithIgnoreCase(pendingDeletePrefix)
                    || child.getParentDirectory() != directory) return false;
                if (it->is_directory(ec)) directories.push_back(child);
                else snapshot[child.getFullPathName()] = stamp;
                if (ec) return false;
            }
            if (ec || before != deletionStamp(directory)) return false;
        }
        return true;
    };
    Tree plan, current;
    if (!inspect(plan)) return { false, "Cannot safely inspect folder: " + folder.getFullPathName(), folder };
    if (afterInspection) afterInspection();
    if (!unchanged() || !inspect(current) || plan != current || !unchanged())
        return { false, "Folder changed before removal: " + folder.getFullPathName(), folder };
    if (policy == DisposalPolicy::Trash)
    {
        for (const auto& entry : plan)
            if (deletionStamp(juce::File(entry.first)) != entry.second)
                return { false, "Folder changed before removal: " + entry.first, folder };
        return moveToSystemTrash(folder);
    }

    // Children sort after their parent. Never recurse into an unplanned entry.
    for (auto it = plan.rbegin(); it != plan.rend(); ++it)
    {
        const juce::File item(it->first);
        const auto stamp = deletionStamp(item);
        // Removing children changes directory timestamps.
        if (!hasLinkedParent(item) && stamp.isNotEmpty()
            && (item.isDirectory() ? stamp.upToFirstOccurrenceOf("/", false, false) == it->second.upToFirstOccurrenceOf("/", false, false)
                : stamp == it->second)
            && item.deleteFile()) continue;
        return { false, "Could not completely delete the folder: " + folder.getFullPathName()
                        + ". Some items may have been deleted. Scan the folder to update the catalog.", folder };
    }
    return { true, {}, {} };
}
} // namespace sonicator::files
