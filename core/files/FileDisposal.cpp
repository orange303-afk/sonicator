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

DisposalOutcome recycleStagedDeletion(const juce::File& staged)
{
   #if JUCE_WINDOWS
    if (!staged.existsAsFile() || staged.isSymbolicLink() || staged.getParentDirectory().isSymbolicLink())
        return { false, "Cannot recycle staged file: " + staged.getFullPathName(), staged };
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
        result = SHCreateItemFromParsingName(staged.getFullPathName().toWideCharPointer(), nullptr,
                                            IID_PPV_ARGS(&item));
    if (SUCCEEDED(result)) result = operation->DeleteItem(item, nullptr);
    if (SUCCEEDED(result)) result = operation->PerformOperations();
    if (SUCCEEDED(result)) result = operation->GetAnyOperationsAborted(&aborted);
    if (item != nullptr) item->Release();
    if (operation != nullptr) operation->Release();
    if (SUCCEEDED(com)) CoUninitialize();
    if (SUCCEEDED(result) && !aborted && !staged.exists()) return { true, {}, {} };
    return { false, "Could not recycle staged file: " + staged.getFullPathName(), staged };
   #else
    return disposeFile(staged, DisposalPolicy::Trash);
   #endif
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
} // namespace sonicator::files
