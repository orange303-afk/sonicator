#include "FolderTree.h"
#include "core/database/PathRelocation.h"
#include "ui/shell/Theme.h"
#include "core/disc/DiscContentIndexer.h"
namespace sonicator {
class FolderTree::Item final : public juce::TreeViewItem
{
public:
    Item(FolderTree& o,juce::String p,bool top = false) : owner(o),path(std::move(p)),all(top) {}
    bool mightContainSubItems() override
    {
        if (all || path.isEmpty()) return ! owner.roots.isEmpty();
        if (owner.images.count(path)) return true;
        return ! owner.children[path].empty();
    }
    juce::String getUniqueName() const override
    {
        return all ? "All samples" : (path.isEmpty() ? juce::String("Favorites") : path);
    }
    int getItemHeight() const override { return 28; }
    void paintItem(juce::Graphics& g,int w,int h) override
    {
        if (! all && path.isEmpty()) return; // hidden container root
        if (isSelected()) { g.setColour(theme::selection); g.fillAll(); }
        const bool virtualFolder = owner.virtualFolders.count(path) != 0;
        const bool image = owner.images.count(path) != 0;
        const bool missing = path.isNotEmpty() && ! virtualFolder && ! image && ! juce::File(path).isDirectory();
        const bool ignored = path.isNotEmpty() && isPathIgnored(path, owner.ignoredEntries);
        g.setColour(owner.failedImages.count(path)
            ? (theme::isDark ? juce::Colour(0xffff8b8b) : juce::Colour(0xffb3261e))
            : (ignored ? theme::muted : (missing ? theme::muted : theme::text)));
        g.setFont(studio::bodyFont());
        auto baseName = virtualFolder ? owner.virtualFolders.at(path).name
            : (image ? "[IMG] " : "") + juce::File(path).getFileName();
        // Only a registered root can be renamed from the library tree; subfolders keep the real name.
        if (! all && ! image && ! virtualFolder && owner.roots.contains(path))
        {
            const auto alias = owner.aliases.getValue(path, {});
            if (alias.isNotEmpty()) baseName = alias;
        }
        const auto name = all ? juce::String("All samples")
            : baseName + (ignored && owner.showIgnored ? " [ignored]" : juce::String());
        g.drawText(name, 3,0,w-6,h,juce::Justification::centredLeft,true);
    }
    void itemSelectionChanged(bool selected) override
    {
        if (! selected || owner.restoring) return;
        if (auto found = owner.virtualFolders.find(path); found != owner.virtualFolders.end())
        {
            if (owner.onDiscFolder) owner.onDiscFolder(found->second.image, found->second.id);
        }
        else if (owner.onFolder && (all || path.isNotEmpty())) owner.onFolder(all ? juce::String() : path);
    }
    void itemClicked(const juce::MouseEvent& e) override
    {
        if (! e.mods.isPopupMenu() || owner.onContextMenu == nullptr) return;
        if (owner.virtualFolders.count(path)) return;
        if (! all && path.isEmpty()) return;
        if (! isSelected()) setSelected(true, true);
        // TreeView adjusts the event position to be item-relative but keeps the tree as the event
        // component, which would make getScreenPosition() too high by the item's own offset. The
        // unadjusted mouse-down position is still in tree coordinates and gives the real cursor.
        owner.onContextMenu(all ? juce::String() : path, all, e.getMouseDownScreenPosition());
    }
    void itemOpennessChanged(bool open) override
    {
        if (! open || getNumSubItems() != 0) return;
        if (owner.images.count(path) && owner.children[path].empty() && ! owner.restoring && owner.onFolder)
            owner.onFolder(path);
        if (all || path.isEmpty()) { for (const auto& p : owner.roots) addSubItem(new Item(owner,p)); }
        else { for (const auto& p : owner.children[path]) addSubItem(new Item(owner,p)); }
        // JUCE notifies before this callback runs, so the newly added rows need another update.
        treeHasChanged();
    }
private:
    FolderTree& owner;
    juce::String path;
    bool all;
};
FolderTree::FolderTree()
{
    addAndMakeVisible(tree); tree.setRootItemVisible(true); tree.setMultiSelectEnabled(false);
    // The tree owns its surface: the empty rows under the items are painted here, not by the panel
    // behind, so the area can never keep stale pixels after a splitter drag.
    tree.setColour(juce::TreeView::backgroundColourId,theme::panel); tree.setDefaultOpenness(false);
    tree.setIndentSize(14); tree.setWantsKeyboardFocus(true);
    // Names are elided, never scrolled sideways. Without this a drag of the panel divider leaves the
    // viewport one frame behind the new width and its horizontal scrollbar blinks in and out.
    if (auto* viewport = tree.getViewport()) viewport->setScrollBarsShown(true, false);
}
FolderTree::~FolderTree() { tree.setRootItem(nullptr); }
void FolderTree::resized() { tree.setBounds(getLocalBounds()); }
void FolderTree::clearSelection()
{
    if (auto* selected = tree.getSelectedItem(0)) selected->setSelected(false, true);
}
bool FolderTree::selectPath(const juce::String& path)
{
    if (path.isEmpty()) return false;
    auto* item = tree.getRootItem();
    if (item == nullptr) return false;
    // Favourite and session paths may carry the other separator; the tree holds catalog paths.
    const auto wanted = pathrelocation::toNative(path);
    if (pathrelocation::toNative(item->getUniqueName()) == wanted)
    { item->setSelected(true, true); return true; }
    item->setOpen(true);
    return selectPath(*item, wanted);
}
bool FolderTree::selectPath(juce::TreeViewItem& parent, const juce::String& path)
{
    for (int i = 0; i < parent.getNumSubItems(); ++i)
    {
        auto* child = parent.getSubItem(i);
        if (child == nullptr) continue;
        const auto name = pathrelocation::toNative(child->getUniqueName());
        if (name == path)
        {
            child->setSelected(true, true);
            tree.scrollToKeepItemVisible(child);
            return true;
        }
        if (name == "All samples" || name == "Favorites") continue;
        if (pathrelocation::isUnder(path, name))
        {
            child->setOpen(true);
            if (selectPath(*child, path)) return true;
        }
    }
    return false;
}
void FolderTree::lookAndFeelChanged()
{
    tree.setColour(juce::TreeView::backgroundColourId,theme::panel);
    tree.repaint();
}
void FolderTree::refresh(SampleRepository& repo)
{
    refresh(repo, repo.roots(), true, showIgnored);
}
void FolderTree::refresh(SampleRepository& repo, const juce::StringArray& rootPaths, bool showAllSamples,
                         bool revealIgnored)
{
    FolderIndexRequest request;
    request.roots = rootPaths;
    request.ignored = repo.ignoredPaths();
    request.revealIgnored = revealIgnored;
    request.showAllSamples = showAllSamples;
    showIgnored = revealIgnored;
    ignoredEntries = request.ignored;
    applyIndex(buildFolderIndex(repo, request), showAllSamples);
}
void FolderTree::applyIndex(FolderIndex index, bool showAllSamples)
{
    const juce::ScopedValueSetter<bool> restoreGuard(restoring,true);
    // A mass operation (split, extract, scan) refreshes the tree. Rebuilding it would otherwise
    // jump the list back to the top and drop the highlight from the current folder.
    const auto selectedPath = tree.getSelectedItem(0) != nullptr
        ? tree.getSelectedItem(0)->getUniqueName() : juce::String();
    const auto scrollY = tree.getViewport() != nullptr ? tree.getViewport()->getViewPositionY() : 0;
    auto openness = tree.getOpennessState(false);
    tree.setRootItem(nullptr); root.reset(); virtualFolders.clear();
    roots = index.roots;
    children = std::move(index.children);
    images = std::move(index.images);
    failedImages = std::move(index.failedImages);
    tree.setRootItemVisible(showAllSamples);
    if (roots.isEmpty())
    {
        root = std::make_unique<Item>(*this,juce::String(),showAllSamples);
        tree.setRootItem(root.get()); root->setOpen(true);
        return;
    }
    root = std::make_unique<Item>(*this,juce::String(),showAllSamples);
    tree.setRootItem(root.get()); root->setOpen(true);
    if (openness) tree.restoreOpennessState(*openness,true);
    if (selectedPath.isNotEmpty()) selectPath(selectedPath);
    if (auto* viewport = tree.getViewport()) viewport->setViewPosition(0, scrollY);
}
void FolderTree::setIgnoredPaths(const std::vector<IgnoredPath>& entries, bool revealIgnored)
{
    ignoredEntries = entries;
    showIgnored = revealIgnored;
    tree.repaint();
}
void FolderTree::setDiscFolders(const juce::String& image, DiscEntryId rootId, const std::vector<DiscEntry>& entries)
{
    const juce::ScopedValueSetter<bool> restoreGuard(restoring, true);
    const auto key = [&image, rootId](DiscEntryId id)
    { return id == rootId ? image : image + "::" + juce::String((juce::int64) id.value); };
    children[image].clear();
    failedImages.erase(image);
    for (const auto& entry : entries)
    {
        if (entry.kind == DiscEntryKind::file || entry.capability.isNotEmpty()) continue;
        const auto name = key(entry.id);
        virtualFolders[name] = { image, entry.displayName, entry.id };
        children[key(entry.parent)].insert(name);
    }
    // Re-materialise only this image's children, without changing the user's selection.
    std::function<void(juce::TreeViewItem*)> update = [&](juce::TreeViewItem* item)
    {
        if (! item) return;
        if (item->getUniqueName() == image)
        {
            item->clearSubItems();
            for (const auto& child : children[image]) item->addSubItem(new Item(*this, child));
            item->setOpen(true);
            item->treeHasChanged();
            return;
        }
        for (int i = 0; i < item->getNumSubItems(); ++i) update(item->getSubItem(i));
    };
    update(tree.getRootItem());
}
void FolderTree::setDiscError(const juce::String& image, bool failed)
{
    if (failed) failedImages.insert(image); else failedImages.erase(image);
    tree.repaint();
}
void FolderTree::setFolderAliases(const juce::StringPairArray& names)
{
    aliases = names;
    tree.repaint();
}
}
