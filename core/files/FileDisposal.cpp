#include "FileDisposal.h"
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

DisposalOutcome disposeFolder(const juce::File& folder, DisposalPolicy policy, juce::uint64 expectedId)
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
    juce::StringArray mountInfo;
    juce::File("/proc/self/mountinfo").readLines(mountInfo);
    if (mountInfo.isEmpty()) return { false, "Cannot verify the folder's mount points.", folder };
    for (const auto& line : mountInfo)
    {
        const auto fields = juce::StringArray::fromTokens(line, " ", {});
        if (fields.size() < 5) continue;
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
    std::vector<juce::File> directories { folder };
    while (!directories.empty())
    {
        const auto directory = directories.back();
        directories.pop_back();
       #if JUCE_MAC || JUCE_LINUX
        struct stat info {};
        if (!volume(directory, info) || !S_ISDIR(info.st_mode) || info.st_dev != parentInfo.st_dev)
            return { false, "Cannot remove a folder on a mounted volume: " + directory.getFullPathName(), folder };
       #endif
        if (directory.isSymbolicLink() || directory.getFileName().startsWithIgnoreCase(pendingDeletePrefix))
            return { false, "Folder contains a link or pending Sonicator undo data: " + directory.getFullPathName(), folder };
        for (const auto& entry : juce::RangedDirectoryIterator(directory, false, "*",
                 juce::File::findFilesAndDirectories, juce::File::FollowSymlinks::no))
        {
            const auto& child = entry.getFile();
            if (child.isSymbolicLink() || child.getFileName().startsWithIgnoreCase(pendingDeletePrefix))
                return { false, "Folder contains a link or pending Sonicator undo data: " + child.getFullPathName(), folder };
            if (entry.isDirectory()) directories.push_back(child);
        }
    }

    if (!unchanged()) return { false, "Folder changed before removal: " + folder.getFullPathName(), folder };
    if (policy == DisposalPolicy::Trash) return moveToSystemTrash(folder);
    if (!folder.deleteRecursively(false) || folder.exists())
        return { false, "Could not completely delete the folder: " + folder.getFullPathName()
                        + ". Some items may have been deleted. Scan the folder to update the catalog.", folder };
    return { true, {}, {} };
}
} // namespace sonicator::files
