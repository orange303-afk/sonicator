#include "core/ucs/EditUcs.h"
#include "MainComponentInternal.h"

namespace sonicator {
using namespace ui_detail;

void MainComponent::showTypeFilterMenu()
{
    juce::PopupMenu menu;
    menu.setLookAndFeel(&look);
    menu.addItem(1, "All types", true, filter.types.empty());
    juce::StringArray entries;
    for (const auto& type : standardSampleTypeNames()) entries.addIfNotAlreadyThere(type);
    if (readRepo != nullptr)
    {
        try { for (const auto& type : readRepo->customTypes()) entries.addIfNotAlreadyThere(type); }
        catch (const std::exception&) {}
    }
    if (! entries.isEmpty()) menu.addSeparator();
    for (int i = 0; i < entries.size(); ++i)
    {
        const bool active = filter.types.size() == 1
            && filter.types.front().equalsIgnoreCase(entries[(size_t) i]);
        menu.addItem(100 + i, entries[(size_t) i], true, active);
    }
    juce::Component::SafePointer<MainComponent> safe(this);
    menu.showMenuAsync(juce::PopupMenu::Options().withTargetComponent(&typeFilter),
        [safe, entries](int result)
        {
            if (safe == nullptr || result <= 0) return;
            if (result == 1) { safe->clearTypeFilter(); return; }
            const int index = result - 100;
            if (index < 0 || index >= entries.size()) return;
            safe->filter.types = { entries[(size_t) index] };
            safe->updateTypeFilterChip();
            safe->pageOffset = 0;
            safe->reloadLibrary();
        });
}
void MainComponent::showCategoryFilterMenu()
{
    const auto& catalog = ucs::Catalog::get();
    const auto categories = catalog.categories();
    // The menu follows the published list: a category opens its subcategories, so a 715-entry
    // vocabulary stays two clicks deep instead of one endless scroll.
    juce::PopupMenu menu, categoryMenu;
    menu.setLookAndFeel(&look);
    menu.addItem(1, "All categories", true, filter.categories.empty());
    for (int i = 0; i < categories.size(); ++i)
    {
        juce::PopupMenu subMenu;
        const auto entries = catalog.inCategory(categories[i]);
        // The first item selects every subcategory of the category; the rest narrow to one.
        subMenu.addItem(10000 + i * 100, "All " + categories[i].toLowerCase(),
                        true, filter.categories.size() == (size_t) entries.size()
                            && std::all_of(filter.categories.begin(), filter.categories.end(),
                                [&entries](const juce::String& id)
                                {
                                    return std::any_of(entries.begin(), entries.end(),
                                        [&id](const ucs::Entry& e) { return e.catId == id; });
                                }));
        subMenu.addSeparator();
        for (int j = 0; j < (int) entries.size(); ++j)
        {
            const auto& entry = entries[(size_t) j];
            auto label = entry.subCategory.toLowerCase().replace("_", " ");
            label = label.substring(0, 1).toUpperCase() + label.substring(1);
            const bool active = filter.categories.size() == 1
                             && filter.categories.front() == entry.catId;
            subMenu.addItem(10000 + i * 100 + 1 + j, label, true, active);
        }
        categoryMenu.addSubMenu(categories[i], subMenu);
    }
    menu.addSeparator();
    menu.addSubMenu("Browse categories", categoryMenu, ! categories.isEmpty());
    juce::Component::SafePointer<MainComponent> safe(this);
    menu.showMenuAsync(juce::PopupMenu::Options().withTargetComponent(&categoryFilter),
        [safe, categories](int result)
        {
            if (safe == nullptr || result <= 0) return;
            if (result == 1) { safe->clearCategoryFilter(); return; }
            if (result < 10000) return;
            const int categoryIndex = (result - 10000) / 100;
            const int subIndex = (result - 10000) % 100;
            if (categoryIndex < 0 || categoryIndex >= categories.size()) return;
            const auto entries = ucs::Catalog::get().inCategory(categories[(size_t) categoryIndex]);
            if (subIndex == 0)
            {
                juce::StringArray ids;
                for (const auto& entry : entries) ids.add(entry.catId);
                safe->filter.categories.assign(ids.begin(), ids.end());
            }
            else
            {
                const int index = subIndex - 1;
                if (index < 0 || index >= (int) entries.size()) return;
                safe->filter.categories = { entries[(size_t) index].catId };
            }
            safe->updateCategoryFilterChip();
            safe->pageOffset = 0;
            safe->reloadLibrary();
        });
}
void MainComponent::showTagFilterMenu()
{
    if (! readRepo) return;
    try { allTags = readRepo->tags(); }
    catch (const std::exception& e) { status.setText(juce::String::fromUTF8(e.what()),juce::dontSendNotification); return; }
    juce::PopupMenu menu, excludes, manage;
    menu.setLookAndFeel(&look);
    if (allTags.empty()) menu.addSectionHeader("No tags yet");
    for (int i = 0; i < (int) allTags.size(); ++i)
    {
        const auto& tag = allTags[(size_t) i];
        menu.addItem(1000+i, tag.name + "  (" + juce::String(tag.sampleCount) + ")", true, contains(filter.includeTags, tag.id));
        excludes.addItem(2000+i, tag.name, true, contains(filter.excludeTags, tag.id));
        juce::PopupMenu actions;
        actions.addItem(4000+i*10, "Change colour...");
        actions.addItem(4000+i*10+1, "Rename...");
        if (! tag.builtin) actions.addItem(4000+i*10+2, "Delete");
        manage.addSubMenu(tag.name, actions);
    }
    menu.addSeparator();
    menu.addSubMenu("Exclude tags", excludes);
    menu.addItem(3000, "Match all selected", true, ! filter.matchAnyTag);
    menu.addItem(3001, "Match any selected", true, filter.matchAnyTag);
    menu.addSeparator();
    menu.addItem(3010, "New tag...");
    if (! allTags.empty()) menu.addSubMenu("Manage tags", manage);
    menu.showMenuAsync(juce::PopupMenu::Options().withTargetComponent(&tagFilter).withMaximumNumColumns(1),
        [safe = juce::Component::SafePointer<MainComponent>(this)](int result)
        {
            if (safe == nullptr || result == 0) return;
            auto& f = safe->filter;
            if (result >= 1000 && result < 2000)
            {
                const size_t index = (size_t) (result - 1000);
                if (index >= safe->allTags.size()) return;
                const auto id = safe->allTags[index].id;
                const auto excluded = std::find(f.excludeTags.begin(), f.excludeTags.end(), id);
                if (excluded != f.excludeTags.end()) f.excludeTags.erase(excluded);
                toggle(f.includeTags, id);
            }
            else if (result >= 2000 && result < 3000)
            {
                const size_t index = (size_t) (result - 2000);
                if (index >= safe->allTags.size()) return;
                const auto id = safe->allTags[index].id;
                const auto included = std::find(f.includeTags.begin(), f.includeTags.end(), id);
                if (included != f.includeTags.end()) f.includeTags.erase(included);
                toggle(f.excludeTags, id);
            }
            else if (result == 3000) f.matchAnyTag = false;
            else if (result == 3001) f.matchAnyTag = true;
            else if (result == 3010)
            {
                safe->promptTagName("New tag", {}, [safe](juce::String name)
                {
                    if (safe == nullptr || name.trim().isEmpty() || safe->writeRepo == nullptr) return;
                    try
                    {
                        const auto colour = tagPalette[safe->allTags.size() % std::size(tagPalette)].colour;
                        safe->writeRepo->createTag(name, colour);
                        safe->reloadLibrary();
                    }
                    catch (const std::exception& e) { safe->status.setText(juce::String::fromUTF8(e.what()),juce::dontSendNotification); }
                });
                return;
            }
            else if (result >= 4000)
            {
                const size_t index = (size_t) (result - 4000) / 10;
                const int action = (result - 4000) % 10;
                if (index >= safe->allTags.size()) return;
                const auto tag = safe->allTags[index];
                if (action == 0) { safe->showTagColourMenu(tag.id); return; }
                if (action == 2 && ! tag.builtin)
                {
                    dialogs::showAlert(*safe, "Delete tag",
                        "Remove \"" + tag.name + "\" from every sample?",
                        { { "Delete", 1 }, { "Cancel", 0 } },
                        [safe, id = tag.id](int choice)
                        {
                            if (safe == nullptr || choice != 1) return;
                            try { safe->writeRepo->deleteTag(id); safe->scheduleLearningReload(); safe->reloadLibrary(); }
                            catch (const std::exception& e) { safe->status.setText(juce::String::fromUTF8(e.what()),juce::dontSendNotification); }
                        }, juce::MessageBoxIconType::WarningIcon);
                    return;
                }
                if (action == 1)
                {
                    safe->promptTagName("Rename tag", tag.name, [safe, id = tag.id](juce::String name)
                    {
                        if (safe == nullptr || name.trim().isEmpty() || safe->writeRepo == nullptr) return;
                        if (! safe->writeRepo->renameTag(id, name))
                            safe->status.setText("That tag name is already in use.",juce::dontSendNotification);
                        else
                            safe->scheduleLearningReload();
                        safe->reloadLibrary();
                    });
                    return;
                }
            }
            safe->pageOffset = 0;
            safe->reloadLibrary();
        });
}
void MainComponent::showTagColourMenu(int64_t tagId)
{
    juce::PopupMenu menu;
    menu.setLookAndFeel(&look);
    for (int i = 0; i < (int) std::size(tagPalette); ++i) menu.addItem(i+1, tagPalette[i].name);
    menu.showMenuAsync(juce::PopupMenu::Options().withTargetComponent(&tagFilter),
        [safe = juce::Component::SafePointer<MainComponent>(this), tagId](int result)
        {
            if (safe == nullptr || result <= 0 || result > (int) std::size(tagPalette) || safe->writeRepo == nullptr) return;
            safe->writeRepo->setTagColour(tagId, tagPalette[result-1].colour);
            safe->reloadLibrary();
        });
}
int MainComponent::assignTagAndRemember(const std::vector<int64_t>& sampleIds, int64_t tagId)
{
    if (writeRepo == nullptr || sampleIds.empty() || tagId <= 0) return 0;
    const auto visible = writeRepo->visibleIds(sampleIds);
    if (visible.empty()) return 0;
    const int added = writeRepo->assignTagBatch(visible, tagId, {}, true).added;
    if (added > 0)
    {
        writeRepo->recordRecentTag(tagId);
        writeRepo->recordTagUse(tagId);
        triggerAdaptiveLearning(visible);
    }
    return added;
}
namespace
{
struct BuiltRoundItems
{
    // Orbit 0 holds eight tags, orbit 1 seven more plus "All tagsвЂ¦", then two more of eight.
    std::vector<std::vector<RoundTagItem>> rings;
};
BuiltRoundItems buildRoundItems(const std::vector<Tag>& ranked, bool forFolder,
                               const std::function<bool(int64_t)>& hasEverywhere)
{
    BuiltRoundItems out;
    out.rings.emplace_back();
    size_t limit = 8;
    for (const auto& tag : ranked)
    {
        if (out.rings.size() > 4) break;
        if (out.rings.back().size() >= limit)
        {
            out.rings.emplace_back();
            limit = out.rings.size() == 2 ? 7 : 8;
        }
        RoundTagItem item;
        item.tagId = tag.id;
        item.label = tag.name;
        item.colour = juce::Colour(tag.colour);
        item.assigned = ! forFolder && hasEverywhere(tag.id);
        out.rings.back().push_back(item);
    }
    while (out.rings.size() > 1 && out.rings.back().empty()) out.rings.pop_back();
    if (out.rings.size() < 2) out.rings.emplace_back();
    RoundTagItem all;
    all.action = true;
    all.label = "All tags" + juce::String::charToString((juce::juce_wchar) 0x2026);
    all.colour = theme::muted;
    out.rings[1].push_back(all);
    return out;
}
}

juce::Point<int> MainComponent::commandAnchor(bool preferFolders) const
{
    const auto screen = juce::Desktop::getMousePosition();
    const auto local = getLocalPoint(nullptr, screen);
    if (getLocalBounds().contains(local)) return local;
    return preferFolders ? folders.getBounds().getCentre() : library.getBounds().getCentre();
}

void MainComponent::showRoundTagMenuAt(juce::Point<int> anchor, bool forFolder)
{
    if (! appSettings.roundTagMenu) return;
    if (forFolder)
    {
        if (! selectedFolder.isEmpty()) showRoundTagMenuForFolder(selectedFolder, anchor);
        return;
    }
    std::vector<int64_t> ids;
    for (const auto& record : library.getSelectedSamples()) ids.push_back(record.id);
    showRoundTagMenuForIds(ids, anchor);
}

void MainComponent::showRoundTagMenuForIds(const std::vector<int64_t>& ids, juce::Point<int> anchor)
{
    if (! appSettings.roundTagMenu || readRepo == nullptr || writeRepo == nullptr
        || roundTagMenu == nullptr || ids.empty())
        return;
    std::vector<Tag> ranked;
    std::map<int64_t, std::vector<Tag>> assigned;
    try
    {
        ranked = readRepo->rankedTags(31, -1);
        assigned = readRepo->tagsForSamples(ids);
    }
    catch (const std::exception& e)
    {
        status.setText(juce::String::fromUTF8(e.what()), juce::dontSendNotification);
        return;
    }
    const auto hasEverywhere = [&assigned, &ids](int64_t tagId)
    {
        for (const auto id : ids)
        {
            const auto found = assigned.find(id);
            if (found == assigned.end()) return false;
            bool has = false;
            for (const auto& tag : found->second)
                if (tag.id == tagId) { has = true; break; }
            if (! has) return false;
        }
        return true;
    };
    auto items = buildRoundItems(ranked, false, hasEverywhere);
    auto names = std::make_shared<std::map<int64_t, juce::String>>();
    auto allHave = std::make_shared<std::set<int64_t>>();
    for (const auto& tag : ranked)
    {
        (*names)[tag.id] = tag.name;
        if (! assigned.empty() && hasEverywhere(tag.id)) allHave->insert(tag.id);
    }
    roundTagAnchorScreen = getScreenPosition() + anchor;
    const auto catalogPath = dbPath;
    roundTagMenu->onTagPicked = [safe = juce::Component::SafePointer<MainComponent>(this),
                                 ids, names, allHave, catalogPath](int64_t tagId)
    {
        if (safe == nullptr || safe->dbPath != catalogPath || safe->writeRepo == nullptr) return;
        if (safe->isSplitRunning() || safe->isExtractRunning())
        {
            safe->status.setText("Wait for the running job to finish.",
                                 juce::dontSendNotification);
            return;
        }
        const auto nameIt = names->find(tagId);
        const auto name = nameIt != names->end() ? nameIt->second : juce::String("tag");
        if (allHave->count(tagId) > 0)
        {
            safe->writeRepo->recordTagEvidence(ids, tagId, false);
            safe->triggerAdaptiveLearning(ids);
            safe->status.setText("Removed " + name + " from " + juce::String((int) ids.size())
                                     + " file(s)", juce::dontSendNotification);
        }
        else
        {
            const int added = safe->assignTagAndRemember(ids, tagId);
            safe->status.setText(added > 0
                ? "Tagged " + juce::String(added) + " of " + juce::String((int) ids.size())
                      + " file(s) as " + name
                : "All selected files already have the tag " + name,
                juce::dontSendNotification);
        }
        safe->reloadLibrary();
    };
    roundTagMenu->onAllTagsPicked = [safe = juce::Component::SafePointer<MainComponent>(this),
                                     ids, catalogPath]
    {
        if (safe == nullptr || safe->dbPath != catalogPath) return;
        safe->showAllTagsMenu(ids, safe->roundTagAnchorScreen);
    };
    const auto font = fonts::font(10.5f, fonts::Weight::medium);
    auto geometry = layoutRoundTagMenu(anchor, getLocalBounds(), items.rings, font);
    roundTagMenu->open(std::move(geometry),
                       ids.size() == 1 ? juce::String("1 file")
                                       : juce::String((int) ids.size()) + " files",
                       "TAGS");
}

void MainComponent::showRoundTagMenuForFolder(const juce::String& folder, juce::Point<int> anchor)
{
    if (! appSettings.roundTagMenu || readRepo == nullptr || roundTagMenu == nullptr)
        return;
    std::vector<Tag> ranked;
    int catalogued = 0;
    try
    {
        ranked = readRepo->rankedTags(31, -1);
        catalogued = readRepo->countInFolder(folder);
    }
    catch (const std::exception& e)
    {
        status.setText(juce::String::fromUTF8(e.what()), juce::dontSendNotification);
        return;
    }
    if (catalogued <= 0)
    {
        status.setText("No catalogued files below " + folder, juce::dontSendNotification);
        return;
    }
    const auto items = buildRoundItems(ranked, true, [](int64_t) { return false; });
    roundTagAnchorScreen = getScreenPosition() + anchor;
    const auto catalogPath = dbPath;
    const auto folderPath = folder;
    roundTagMenu->onTagPicked = [safe = juce::Component::SafePointer<MainComponent>(this),
                                 folderPath, catalogPath](int64_t tagId)
    {
        if (safe == nullptr || safe->dbPath != catalogPath) return;
        safe->confirmTagFolder(folderPath, tagId);
    };
    roundTagMenu->onAllTagsPicked = [safe = juce::Component::SafePointer<MainComponent>(this),
                                     folderPath, catalogPath]
    {
        if (safe == nullptr || safe->dbPath != catalogPath) return;
        safe->showAllTagsMenuForFolder(folderPath, safe->roundTagAnchorScreen);
    };
    const auto font = fonts::font(10.5f, fonts::Weight::medium);
    auto geometry = layoutRoundTagMenu(anchor, getLocalBounds(), items.rings, font);
    auto name = juce::File(folder).getFileName();
    if (name.isEmpty()) name = folder;
    roundTagMenu->open(std::move(geometry), name,
                       catalogued == 1 ? juce::String("1 file")
                                       : juce::String(catalogued) + " files");
}

void MainComponent::showAllTagsMenu(const std::vector<int64_t>& ids, juce::Point<int> screenPosition)
{
    if (readRepo == nullptr || writeRepo == nullptr || ids.empty()) return;
    std::vector<Tag> tags;
    std::map<int64_t, std::vector<Tag>> assigned;
    try
    {
        tags = readRepo->tags();
        assigned = readRepo->tagsForSamples(ids);
    }
    catch (...) { return; }
    std::map<int64_t, bool> allHave;
    for (const auto& tag : tags)
    {
        bool every = true;
        for (const auto id : ids)
        {
            bool has = false;
            const auto found = assigned.find(id);
            if (found != assigned.end())
                for (const auto& current : found->second)
                    if (current.id == tag.id) { has = true; break; }
            if (! has) { every = false; break; }
        }
        allHave[tag.id] = every;
    }
    juce::PopupMenu menu;
    menu.setLookAndFeel(&look);
    for (int i = 0; i < (int) tags.size(); ++i)
        menu.addItem(10000 + i, tags[(size_t) i].name, true, allHave[tags[(size_t) i].id],
                     tagDotImage(tags[(size_t) i].colour));
    if (tags.empty()) menu.addSectionHeader("No tags yet");
    if (! tags.empty()) menu.addSeparator();
    menu.addItem(9003, "New tag...");
    const auto catalogPath = dbPath;
    menu.showMenuAsync(juce::PopupMenu::Options().withTargetScreenArea(
                           { screenPosition.x, screenPosition.y, 1, 1 })
                           .withMaximumNumColumns(1),
        [safe = juce::Component::SafePointer<MainComponent>(this), ids, tags, allHave,
         catalogPath](int result)
        {
            if (safe == nullptr || result == 0 || safe->dbPath != catalogPath
                || safe->writeRepo == nullptr)
                return;
            if (result == 9003)
            {
                safe->promptTagName("New tag", {}, [safe, ids](juce::String name)
                {
                    if (safe == nullptr || name.trim().isEmpty() || safe->writeRepo == nullptr) return;
                    try
                    {
                        const auto colour = tagPalette[safe->allTags.size() % std::size(tagPalette)].colour;
                        const auto id = safe->writeRepo->createTag(name, colour);
                        safe->assignTagAndRemember(ids, id);
                        safe->reloadLibrary();
                    }
                    catch (const std::exception& e)
                    {
                        safe->status.setText(juce::String::fromUTF8(e.what()),
                                             juce::dontSendNotification);
                    }
                });
                return;
            }
            const size_t index = (size_t) (result - 10000);
            if (index >= tags.size()) return;
            const auto tag = tags[index];
            const auto state = allHave.find(tag.id);
            const bool assign = state == allHave.end() || ! state->second;
            if (assign) safe->assignTagAndRemember(ids, tag.id);
            else
            {
                safe->writeRepo->recordTagEvidence(ids, tag.id, false);
                safe->triggerAdaptiveLearning(ids);
            }
            safe->reloadLibrary();
        });
}

void MainComponent::showAllTagsMenuForFolder(const juce::String& folder,
                                             juce::Point<int> screenPosition)
{
    if (readRepo == nullptr) return;
    std::vector<Tag> tags;
    try { tags = readRepo->tags(); } catch (...) { return; }
    juce::PopupMenu menu;
    menu.setLookAndFeel(&look);
    for (int i = 0; i < (int) tags.size(); ++i)
        menu.addItem(11000 + i, tags[(size_t) i].name, true, false,
                     tagDotImage(tags[(size_t) i].colour));
    if (tags.empty()) menu.addSectionHeader("No tags yet");
    const auto catalogPath = dbPath;
    menu.showMenuAsync(juce::PopupMenu::Options().withTargetScreenArea(
                           { screenPosition.x, screenPosition.y, 1, 1 })
                           .withMaximumNumColumns(1),
        [safe = juce::Component::SafePointer<MainComponent>(this), folder, tags,
         catalogPath](int result)
        {
            if (safe == nullptr || result == 0 || safe->dbPath != catalogPath) return;
            const size_t index = (size_t) (result - 11000);
            if (index >= tags.size()) return;
            safe->confirmTagFolder(folder, tags[index].id);
        });
}

void MainComponent::confirmTagFolder(const juce::String& folderPath, int64_t tagId)
{
    if (readRepo == nullptr || writeRepo == nullptr || folderPath.isEmpty() || tagId <= 0) return;
    if (isSplitRunning() || isExtractRunning())
    {
        status.setText("Wait for the running job to finish.", juce::dontSendNotification);
        return;
    }
    std::vector<Tag> tags;
    int catalogued = 0, already = 0;
    try
    {
        tags = readRepo->tags();
        catalogued = readRepo->countInFolder(folderPath);
        already = readRepo->countWithTagInFolder(folderPath, tagId);
    }
    catch (const std::exception& e)
    {
        status.setText(juce::String::fromUTF8(e.what()), juce::dontSendNotification);
        return;
    }
    const auto found = std::find_if(tags.begin(), tags.end(),
                                    [tagId](const Tag& tag) { return tag.id == tagId; });
    if (found == tags.end()) return;
    const auto tag = *found;
    const int added = juce::jmax(0, catalogued - already);
    dialogs::showAlert(*this, "Tag folder",
        "Folder:\n" + folderPath
            + "\n\nIncludes every subfolder."
            + "\nCatalogued files: " + juce::String(catalogued)
            + "\nNew assignments: " + juce::String(added)
            + "\nAlready tagged: " + juce::String(already)
            + "\n\nOriginal files are not changed. Repeating this is safe.",
        { { "Tag", 1 }, { "Cancel", 0 } },
        [safe = juce::Component::SafePointer<MainComponent>(this), folderPath, tag](int choice)
        {
            if (safe == nullptr || choice != 1 || safe->tagging == nullptr) return;
            if (safe->tagging->progress().running)
            {
                safe->status.setText("Another tagging operation is already running.",
                                     juce::dontSendNotification);
                return;
            }
            if (safe->autoTag != nullptr && safe->autoTag->progress().running)
            {
                safe->status.setText("Wait for AutoTag to finish before tagging the folder.",
                                     juce::dontSendNotification);
                return;
            }
            if (safe->tagging->startTagFolder(folderPath, tag.id))
                safe->status.setText("Tagging catalogued files in " + folderPath,
                                     juce::dontSendNotification);
            else
                safe->status.setText("Tagging could not start.", juce::dontSendNotification);
        });
}
void MainComponent::showEditTagsMenu()
{
    if (! readRepo || selectedSampleId <= 0)
        return;
    if (appSettings.roundTagMenu)
    {
        showRoundTagMenuForIds({ selectedSampleId }, editTags.getBounds().getCentre());
        return;
    }
    const auto sampleId = selectedSampleId;
    auto assigned = readRepo->tagsForSample(sampleId);
    juce::PopupMenu menu;
    menu.setLookAndFeel(&look);
    for (int i = 0; i < (int) allTags.size(); ++i)
    {
        bool isAssigned = false;
        for (const auto& tag : assigned) if (tag.id == allTags[(size_t) i].id) isAssigned = true;
        menu.addItem(6000+i, allTags[(size_t) i].name, true, isAssigned);
    }
    if (allTags.empty()) menu.addSectionHeader("No tags yet");
    menu.addSeparator();
    menu.addItem(6999, "New tag...");
    menu.showMenuAsync(juce::PopupMenu::Options().withTargetComponent(&editTags).withMaximumNumColumns(1),
        [safe = juce::Component::SafePointer<MainComponent>(this), sampleId](int result)
        {
            if (safe == nullptr || result == 0 || safe->writeRepo == nullptr) return;
            if (result == 6999)
            {
                safe->promptTagName("New tag", {}, [safe, sampleId](juce::String name)
                {
                    if (safe == nullptr || name.trim().isEmpty() || safe->writeRepo == nullptr) return;
                    try
                    {
                        const auto colour = tagPalette[safe->allTags.size() % std::size(tagPalette)].colour;
                        const auto id = safe->writeRepo->createTag(name, colour);
                        safe->assignTagAndRemember({ sampleId }, id);
                        safe->reloadLibrary();
                    }
                    catch (const std::exception& e) { safe->status.setText(juce::String::fromUTF8(e.what()),juce::dontSendNotification); }
                });
                return;
            }
            const size_t index = (size_t) (result - 6000);
            if (index >= safe->allTags.size()) return;
            const auto tag = safe->allTags[index];
            bool isAssigned = false;
            for (const auto& current : safe->readRepo->tagsForSample(sampleId))
                if (current.id == tag.id) isAssigned = true;
            if (isAssigned) { safe->writeRepo->recordTagEvidence(sampleId, tag.id, false); safe->triggerAdaptiveLearning({ sampleId }); }
            else safe->assignTagAndRemember({ sampleId }, tag.id);
            safe->reloadLibrary();
        });
}
namespace
{
constexpr int moveFolderToTrash = 7020;
constexpr int deleteFolderCompletely = 7021;

void addFolderDeletionItems(juce::PopupMenu& menu)
{
    menu.addSeparator();
    menu.addColouredItem(moveFolderToTrash, "Move to trash", theme::danger);
    menu.addColouredItem(deleteFolderCompletely, "Delete completely", theme::danger);
}
}

void MainComponent::showFavoriteContextMenu(const juce::String& path, juce::Point<int> screenPosition)
{
    if (path.isEmpty()) return;
    const juce::File folder(path);
    const bool favoriteRoot = isFavoriteFolder(path);
    const bool canDelete = canDeleteFolderFromDisk(folder);
    if (!favoriteRoot && !canDelete) return;
    juce::PopupMenu menu;
    menu.setLookAndFeel(&look);
    if (favoriteRoot)
    {
        menu.addItem(7201, "Remove from favorites");
        menu.addItem(7202, "Rename folder...");
        if (! embeddedUi) menu.addItem(7203, "Find duplicates...");
    }
    if (canDelete) addFolderDeletionItems(menu);
    menu.showMenuAsync(juce::PopupMenu::Options().withTargetComponent(&favorites).withTargetScreenArea(
                           { screenPosition.x, screenPosition.y, 1, 1 })
                           .withMaximumNumColumns(1)
                           .withPreferredPopupDirection(juce::PopupMenu::Options::PopupDirection::downwards),
        [safe = juce::Component::SafePointer<MainComponent>(this), path, catalog = dbPath](int result)
        {
            if (safe == nullptr || safe->dbPath != catalog) return;
            if (result == 7201) safe->toggleFavoriteFolder(path);
            else if (result == 7202) safe->promptRenameFolder(path);
            else if (result == 7203) safe->openDuplicateCleanup(path);
            else if (result == moveFolderToTrash || result == deleteFolderCompletely)
                safe->confirmFolderDeletion(juce::File(path), result == moveFolderToTrash
                    ? files::DisposalPolicy::Trash : files::DisposalPolicy::DeletePermanently);
        });
}
void MainComponent::promptRenameFolder(const juce::String& path)
{
    if (readRepo == nullptr) return;
    const auto canonical = canonicalFolderPath(path);
    if (canonical.isEmpty()) return;
    const auto current = appSettings.folderAliases.getValue(
        canonical, juce::File(canonical).getFileName());
    dialogs::showPrompt(*this, "Rename folder", "Display name:", current,
        [safe = juce::Component::SafePointer<MainComponent>(this), canonical](const juce::String& value)
        {
            if (safe == nullptr) return;
            const auto name = value.trim();
            const auto original = juce::File(canonical).getFileName();
            auto aliases = safe->appSettings.folderAliases;
            if (name.isEmpty() || name == original) aliases.remove(juce::StringRef(canonical));
            else aliases.set(canonical, name);
            try
            {
                safe->settingsStore.update([aliases](AppSettings& saved) { saved.folderAliases = aliases; });
                safe->appSettings.folderAliases = aliases;
                safe->folders.setFolderAliases(aliases);
                safe->favorites.setFolderAliases(aliases);
                safe->status.setText("Folder shown as \"" + (name.isEmpty() ? original : name) + "\"",
                                     juce::dontSendNotification);
            }
            catch (const std::exception& e)
            {
                safe->status.setText("Could not save the folder name: "
                    + juce::String::fromUTF8(e.what()), juce::dontSendNotification);
            }
        });
}
void MainComponent::showFolderContextMenu(const juce::String& path, bool allSamples,
                                          juce::Point<int> screenPosition)
{
    // All samples is a virtual node: no filesystem open and no implicit whole-catalog bulk work.
    if (allSamples || path.isEmpty() || readRepo == nullptr) return;
    const juce::File folder(path);
    const bool available = folder.isDirectory();
    int catalogued = 0;
    try
    {
        catalogued = readRepo->countInFolder(path);
        allTags = readRepo->tags();
    }
    catch (const std::exception& e) { status.setText(juce::String::fromUTF8(e.what()),juce::dontSendNotification); return; }
#if JUCE_MAC
    const juce::String openLabel = "Open in Finder";
#elif JUCE_WINDOWS
    const juce::String openLabel = "Open in Explorer";
#else
    const juce::String openLabel = "Open folder";
#endif
    const MenuShortcuts hints(commands, shortcutProfile);
    juce::PopupMenu menu, tagMenu, genreMenu;
    menu.setLookAndFeel(&look);
    for (int i = 0; i < (int) allTags.size(); ++i)
        tagMenu.addItem(7100 + i, allTags[(size_t) i].name, true, false,
                        tagDotImage(allTags[(size_t) i].colour));
    if (allTags.empty()) tagMenu.addSectionHeader("No tags yet");
    const bool exactFavorite = isFavoriteFolder(path);
    const bool underFavorite = isUnderFavoriteFolder(path);
    const juce::String favoriteLabel = exactFavorite ? "Remove from favorites"
        : (underFavorite ? "Already in favorites" : "Add to favorites");
    menu.addItem(7001, openLabel, available);
    menu.addItem(7006, favoriteLabel, exactFavorite || ! underFavorite);
    const bool exactIgnore = readRepo->hasExactIgnore(path);
    const bool inheritedIgnore = ! exactIgnore && readRepo->isIgnored(path);
    menu.addItem(7007, inheritedIgnore ? "Ignored with parent folder" : "Ignore",
                 ! inheritedIgnore, exactIgnore);
    // Only a registered root gets a display name; subfolders keep the real folder name.
    const bool isRoot = readRepo->roots().contains(path);
    if (isRoot) menu.addItem(7011, "Rename folder...");
    menu.addSeparator();
    const bool splitBusy = isSplitRunning();
    // A disc image is shown as a container node in the tree, so its own menu offers Extract too.
    const bool isDiscImage = isDiscExtractSource(folder);
    const bool extractIdle = extractor != nullptr && ! isExtractRunning()
        && (indexer == nullptr || ! indexer->progress().running)
        && (smart == nullptr || ! smart->progress().running)
        && (tagging == nullptr || ! tagging->progress().running)
        && (autoTag == nullptr || ! autoTag->progress().running)
        && ! splitBusy;
    const bool autoTagIdle = autoTag != nullptr && ! autoTag->progress().running
        && (indexer == nullptr || ! indexer->progress().running)
        && (smart == nullptr || ! smart->progress().running)
        && (tagging == nullptr || ! tagging->progress().running)
        && ! splitBusy;
    // The plugin browses and tags; jobs that own the catalog or rewrite files stay in the app.
    if (embeddedUi)
    {
        menu.addSectionHeader("Scan, analyze, extract and batch run in the SONICATOR app");
    }
    else
    {
        if (isDiscImage) menu.addItem(7012, "Extract samples...", extractIdle);
        menu.addItem(hints.item(7013, "Batch Processing...", "folders.batchProcess",
                                catalogued > 0 && ! isBatchRunning() && ! splitBusy));
        menu.addItem(7015, "Find duplicates...", catalogued > 1 && ! splitBusy && ! isBatchRunning());
        menu.addItem(7002, "Scan folder", indexer != nullptr && ! indexer->progress().running && ! splitBusy);
        menu.addItem(7003, "Analyze smart metadata (" + juce::String(catalogued) + ")",
                     smart != nullptr && ! smart->progress().running && ! splitBusy
                         && (indexer == nullptr || ! indexer->progress().running));
        menu.addItem(7016, "Spectral analysis (" + juce::String(catalogued) + ")...",
                     catalogued > 0 && ! fullScanRunning() && ! splitBusy && ! isBatchRunning()
                         && (spectralAnalysis == nullptr || ! spectralAnalysis->isRunning()));
        menu.addItem(7017, "Full scan (index, metadata)",
                     available && ! splitBusy && ! isBatchRunning()
                         && ! (indexer && indexer->progress().running)
                         && ! (smart && smart->progress().running)
                         && ! (spectralAnalysis && spectralAnalysis->isRunning()));
        menu.addItem(7004, "AutoTag folder...", autoTagIdle && catalogued > 0);
    }
    menu.addSeparator();
    if (appSettings.roundTagMenu)
        menu.addItem(hints.item(7014, "Tag folder...", "folders.roundTagMenu", catalogued > 0 && ! splitBusy));
    else
        menu.addSubMenu("Tag folder...", tagMenu, ! allTags.empty() && catalogued > 0 && ! splitBusy);
    const auto genreNames = readRepo->genreNames();
    for (int i = 0; i < genreNames.size(); ++i)
        genreMenu.addItem(genreMenuFirstId + i, genreNames[i]);
    genreMenu.addSeparator();
    genreMenu.addItem(7090, "+ Custom genre...");
    menu.addSubMenu("Set genre...", genreMenu,
                   catalogued > 0 && writeRepo != nullptr && normalizeJobIdle() && ! isNormalizeRunning());
    menu.addItem(7005, "Reset tags...", ! embeddedUi && catalogued > 0 && autoTagIdle
                                            && autoTagDialog == nullptr);
    if (soundDesignEnabled() && ! embeddedUi)
        menu.addItem(7018, "Import UCS categories from file names...", catalogued > 0 && ! splitBusy);
    const bool removable = available || readRepo->roots().contains(path);
    if (removable)
    {
        menu.addSeparator();
        menu.addItem(7008, "Remove from library...", autoTagIdle && ! embeddedUi);
    }
    if (canDeleteFolderFromDisk(folder)) addFolderDeletionItems(menu);
    const juce::String folderPath = path;
    menu.showMenuAsync(juce::PopupMenu::Options().withTargetComponent(&folders).withTargetScreenArea(
                           { screenPosition.x, screenPosition.y, 1, 1 })
                           .withMaximumNumColumns(1)
                           .withPreferredPopupDirection(juce::PopupMenu::Options::PopupDirection::downwards),
        [safe = juce::Component::SafePointer<MainComponent>(this), folderPath, catalogued, exactIgnore,
         catalogPath = dbPath, genreNames, screenPosition](int result)
        {
            if (safe == nullptr || result == 0 || safe->dbPath != catalogPath) return;
            if (result == moveFolderToTrash || result == deleteFolderCompletely)
            {
                safe->confirmFolderDeletion(juce::File(folderPath), result == moveFolderToTrash
                    ? files::DisposalPolicy::Trash : files::DisposalPolicy::DeletePermanently);
                return;
            }
            if (result == 7014)
            {
                safe->showRoundTagMenuForFolder(folderPath,
                                                safe->getLocalPoint(nullptr, screenPosition));
                return;
            }
            if (safe->folderGenreWork.valid() && result != 7001 && result != 7006 && result != 7011)
            {
                safe->status.setText("Wait for folder genre assignment to finish.", juce::dontSendNotification);
                return;
            }
            if (safe->isSplitRunning() && result != 7001 && result != 7006 && result != 7007
                && result != 7011)
            {
                safe->status.setText("Wait for Split to finish.", juce::dontSendNotification);
                return;
            }
            if (safe->isBatchRunning() && result != 7001 && result != 7006)
            {
                safe->status.setText("Wait for Batch Processing to finish.",
                                     juce::dontSendNotification);
                return;
            }
            if (result == 7013)
            {
                batch::SourceSelection batchSelection;
                batchSelection.kind = batch::SourceSelection::Kind::folder;
                batchSelection.folder = folderPath;
                safe->openBatchProcessing(batchSelection);
                return;
            }
            if (result == 7017)
            {
                safe->startFullScan(folderPath);
                return;
            }
            if (result == 7018)
            {
                safe->importUcsFromFolder(folderPath);
                return;
            }
            if (result == 7016)
            {
                if (safe->dbPath == catalogPath && !safe->fullScanRunning())
                    safe->startFolderSpectra(folderPath);
                return;
            }
            try
            {
                if (result >= genreMenuFirstId)
                {
                    const int index = result - genreMenuFirstId;
                    if (index < genreNames.size()) safe->setGenreForFolder(folderPath, genreNames[index]);
                    return;
                }
                if (result == 7090)
                {
                    dialogs::showPrompt(*safe, "Set folder genre", "Genre name", {},
                        [safe, folderPath, catalogPath](const juce::String& name)
                        {
                            if (safe != nullptr && safe->dbPath == catalogPath)
                                safe->setGenreForFolder(folderPath, name);
                        });
                    return;
                }
                if (result == 7015)
                {
                    safe->openDuplicateCleanup(folderPath);
                }
                else if (result == 7012)
                {
                    const juce::File image(folderPath);
                    if (isDiscExtractSource(image)) safe->startExtract({ image });
                }
                else if (result == 7011)
                {
                    safe->promptRenameFolder(folderPath);
                }
                else if (result == 7007)
                {
                    if (safe->writeRepo == nullptr) return;
                    if (exactIgnore) safe->writeRepo->unignorePath(folderPath);
                    else safe->writeRepo->ignorePath(folderPath, true);
                    safe->ensureSelectedFolderVisible();
                    safe->reloadLibrary();
                    safe->requestFolderTreeRefresh();
                    safe->refreshFavorites();
                    safe->status.setText(exactIgnore ? "Ignoring removed for " + folderPath
                                                     : "Ignoring " + folderPath,
                                         juce::dontSendNotification);
                }
                if (result >= 7100)
                {
                    const size_t index = (size_t) (result - 7100);
                    if (index >= safe->allTags.size() || safe->readRepo == nullptr) return;
                    safe->confirmTagFolder(folderPath, safe->allTags[index].id);
                }
                else if (result == 7006)
                {
                    safe->toggleFavoriteFolder(folderPath);
                }
                else if (result == 7005)
                {
                    safe->resetTagsFolder(folderPath, catalogued);
                }
                else if (result == 7001)
                {
                    const juce::File target(folderPath);
                    if (! target.isDirectory())
                        safe->status.setText("Folder is not available: " + folderPath, juce::dontSendNotification);
                    else if (! juce::Process::openDocument(folderPath, {}))
                        safe->status.setText("Could not open " + folderPath, juce::dontSendNotification);
                }
                else if (result == 7002)
                {
                    if (safe->indexer == nullptr || safe->indexer->progress().running)
                    {
                        safe->status.setText("Another scan is already running.", juce::dontSendNotification);
                        return;
                    }
                    if (safe->smart != nullptr && safe->smart->progress().running)
                    {
                        safe->status.setText("Wait for smart analysis to finish before scanning.", juce::dontSendNotification);
                        return;
                    }
                    if (safe->indexer->startSubtree(folderPath))
                    {
                        safe->wasRunning = true;
                        safe->status.setText("Scanning " + folderPath, juce::dontSendNotification);
                    }
                    else
                        safe->status.setText("Scan could not start.", juce::dontSendNotification);
                }
                else if (result == 7003)
                {
                    if (safe->smart == nullptr || safe->smart->progress().running)
                    {
                        safe->status.setText("Smart analysis is already running.", juce::dontSendNotification);
                        return;
                    }
                    if (safe->indexer != nullptr && safe->indexer->progress().running)
                    {
                        safe->status.setText("Wait for the scan to finish before analyzing metadata.", juce::dontSendNotification);
                        return;
                    }
                    if (safe->smart->startFolder(folderPath))
                    {
                        safe->smartWasRunning = true;
                        safe->status.setText("Analyzing metadata for " + juce::String(catalogued)
                            + " catalogued file(s)", juce::dontSendNotification);
                    }
                    else
                        safe->status.setText("Smart analysis could not start.", juce::dontSendNotification);
                }
                else if (result == 7004)
                {
                    safe->startAutoTagFolder(folderPath);
                }
                else if (result == 7008)
                {
                    dialogs::showAlert(*safe, "Remove folder from library",
                        "Folder:\n" + folderPath
                            + "\n\nCatalogued files: " + juce::String(catalogued)
                            + "\n\nTheir catalog rows, tags and analysis are removed from this catalog."
                            + "\nFiles on disk are not changed."
                            + (safe->readRepo->roots().contains(folderPath)
                                   ? "\n\nThe folder is also removed from the library roots."
                                   : "\n\nA later scan of the parent folder will not bring it back."),
                        { { "Remove", 1 }, { "Cancel", 0 } },
                        [safe, folderPath](int choice)
                        {
                            if (safe != nullptr && choice == 1) safe->removeFolderFromLibrary(folderPath);
                        }, juce::MessageBoxIconType::WarningIcon);
                }
            }
            catch (const std::exception& e)
            {
                safe->status.setText(juce::String::fromUTF8(e.what()), juce::dontSendNotification);
            }
        });
}
void MainComponent::showSampleContextMenu(const std::vector<SampleRecord>& selection,
                                          const SampleRecord& lead,
                                          juce::Point<int> screenPosition)
{
    if (selection.empty() || readRepo == nullptr) return;
    std::vector<IgnoredPath> ignoredPaths;
    try { allTags = readRepo->tags(); ignoredPaths = readRepo->ignoredPaths(); }
    catch (const std::exception& e) { status.setText(juce::String::fromUTF8(e.what()),juce::dontSendNotification); return; }
    std::vector<int64_t> ids;
    bool allStarred = true, anyExisting = false;
    for (const auto& record : selection)
    {
        ids.push_back(record.id);
        allStarred = allStarred && record.starred;
        anyExisting = anyExisting || juce::File(record.filePath).existsAsFile();
    }
    bool allIgnored = true, anyInherited = false;
    for (const auto& record : selection)
    {
        const bool ignored = isPathIgnored(record.filePath, ignoredPaths);
        allIgnored = allIgnored && ignored;
        if (ignored && ! readRepo->hasExactIgnore(record.filePath)) anyInherited = true;
    }
    std::vector<juce::File> existingFiles, splitCandidates;
    for (const auto& record : selection)
    {
        const juce::File file(record.filePath);
        if (! file.existsAsFile() || isPathIgnored(record.filePath, ignoredPaths)) continue;
        if (! FileScanner::isSupportedFormat(file)) continue;
        existingFiles.push_back(file);
        if (! FileScanner::isMetadataOnlyFormat(file)) splitCandidates.push_back(file);
    }
    // Embedded banks and disc images are metadata-only for scanning, and a disc sample row has a
    // synthetic path, so they are collected from the records rather than from the file list.
    const auto extractCandidates = collectExtractCandidates(selection,
        [&ignoredPaths](const juce::String& path) { return isPathIgnored(path, ignoredPaths); });
    const auto normalizeRecords = normalizeCandidates(selection);
    const auto assignments = readRepo->tagsForSamples(ids);
    std::map<int64_t, bool> allHave;
    for (const auto& tag : allTags)
    {
        bool every = true;
        for (auto id : ids)
        {
            bool has = false;
            const auto found = assignments.find(id);
            if (found != assignments.end())
                for (const auto& assigned : found->second)
                    if (assigned.id == tag.id) { has = true; break; }
            if (! has) { every = false; break; }
        }
        allHave[tag.id] = every;
    }

    auto recent = readRepo->recentTags();
    const MenuShortcuts hints(commands, shortcutProfile);
    juce::PopupMenu menu, tagsMenu;
    menu.setLookAndFeel(&look);
    std::shared_ptr<juce::Point<int>> roundTagPillCentre;
    if (appSettings.roundTagMenu)
    {
        roundTagPillCentre = std::make_shared<juce::Point<int>>(screenPosition);
        auto pill = std::make_unique<TagsMenuPill>(roundTagPillCentre,
            [safe = juce::Component::SafePointer<MainComponent>(this), roundTagPillCentre,
             ids, catalogPath = dbPath]
            {
                juce::MessageManager::callAsync([safe, roundTagPillCentre, ids, catalogPath]
                {
                    if (safe == nullptr || safe->dbPath != catalogPath) return;
                    juce::PopupMenu::dismissAllActiveMenus();
                    safe->showRoundTagMenuForIds(ids,
                                                 safe->getLocalPoint(nullptr, *roundTagPillCentre));
                });
            }, hints.text("library.roundTagMenu"));
        menu.addCustomItem(9026, std::move(pill), nullptr, "Tags");
        menu.addSeparator();
    }
    else
    {
        for (int i = 0; i < (int) recent.size(); ++i)
        {
            const auto& tag = recent[(size_t)i];
            auto item = hints.item(20000 + i, tag.name, i == 0 ? "library.addLastTag" : "");
            auto dot = std::make_unique<juce::DrawableImage>();
            dot->setImage(tagDotImage(tag.colour));
            item.setImage(std::move(dot));
            menu.addItem(std::move(item));
        }
        if (! recent.empty()) menu.addSeparator();
    }
    menu.addItem(9000, "Copy", anyExisting);
    menu.addItem(9009, anyInherited ? "Ignored with folder" : "Ignore",
                 ! anyInherited, allIgnored);
    // File-processing jobs write many files and own the catalog for minutes; in a plugin they
    // stay in the application, where the user started them.
    if (embeddedUi)
    {
        menu.addSectionHeader("Processing");
    }
    else
    {
        menu.addItem(9008, splitCandidates.size() > 1
            ? "Split by silence (" + juce::String((int) splitCandidates.size()) + ")..."
            : juce::String("Split by silence..."), ! splitCandidates.empty());
        menu.addItem(9010, extractCandidates.sourceCount() > 1
            ? "Extract samples from " + juce::String(extractCandidates.sourceCount()) + " item(s)..."
            : juce::String("Extract samples..."), ! extractCandidates.empty());
        const auto* normalize = findEditCommand(EditAction::normalizeSelected);
        menu.addItem(hints.item(normalize->id, normalize->label, editCommandId(normalize->action),
                                ! normalizeRecords.empty() && ! isNormalizeRunning()));
        menu.addItem(hints.item(9025, "Batch Processing...", "library.batchProcess",
                                ! existingFiles.empty() && ! isBatchRunning()));
        menu.addItem(9030, "Spectral analysis (" + juce::String((int) existingFiles.size()) + ")...",
                     ! existingFiles.empty() && ! isBatchRunning()
                         && (spectralAnalysis == nullptr || ! spectralAnalysis->isRunning()));
    }
    if (! appSettings.roundTagMenu)
    {
        for (int i = 0; i < (int) allTags.size(); ++i)
            tagsMenu.addItem(10000 + i, allTags[(size_t) i].name, true,
                             allHave[allTags[(size_t) i].id], tagDotImage(allTags[(size_t) i].colour));
        if (! allTags.empty()) tagsMenu.addSeparator();
        tagsMenu.addItem(9003, "New tag...");
        menu.addSubMenu("Tag", tagsMenu);
    }

    juce::PopupMenu typeMenu;
    const auto standardTypes = standardSampleTypeNames();
    juce::String commonType;
    bool hasFirst = false;
    bool uniformType = true;
    bool anyTypeOverride = false;
    const auto displays = readRepo->smartDisplays(ids);
    for (size_t i = 0; i < ids.size(); ++i)
    {
        const auto it = displays.find(ids[i]);
        if (it != displays.end())
        {
            if (it->second.typeOverride != OverrideState::None)
                anyTypeOverride = true;
            if (! hasFirst)
            {
                commonType = it->second.type;
                hasFirst = true;
            }
            else if (! commonType.equalsIgnoreCase(it->second.type))
                uniformType = false;
        }
    }

    for (int i = 0; i < standardTypes.size(); ++i)
    {
        const auto& t = standardTypes[i];
        const bool isChecked = uniformType && commonType.equalsIgnoreCase(t);
        typeMenu.addItem(30000 + i, t, true, isChecked);
    }

    auto customList = readRepo->customTypes();
    std::sort(customList.begin(), customList.end(), [](const juce::String& a, const juce::String& b) {
        return a.compareIgnoreCase(b) < 0;
    });
    if (! customList.empty())
    {
        typeMenu.addSeparator();
        for (int i = 0; i < (int) customList.size(); ++i)
        {
            const auto& t = customList[(size_t) i];
            const bool isChecked = uniformType && commonType.equalsIgnoreCase(t);
            typeMenu.addItem(40000 + i, t, true, isChecked);
        }
    }

    typeMenu.addSeparator();
    typeMenu.addItem(9021, "+ Custom type...");
    typeMenu.addItem(9020, "Reset type override", anyTypeOverride);
    menu.addSubMenu("Type", typeMenu);

    // Structure is independent of Type: a loop can be a pad or a drum break, and correcting the
    // analysis here also decides whether an automatic BPM is applicable.
    juce::String commonStructure;
    bool haveCommonStructure = false, uniformStructure = true, anyStructureOverride = false;
    for (const auto id : ids)
    {
        const auto it = displays.find(id);
        if (it == displays.end()) continue;
        if (it->second.structureOverride != OverrideState::None) anyStructureOverride = true;
        if (! haveCommonStructure)
        {
            commonStructure = it->second.structure;
            haveCommonStructure = true;
        }
        else if (! commonStructure.equalsIgnoreCase(it->second.structure))
            uniformStructure = false;
    }
    juce::PopupMenu structureMenu;
    structureMenu.addItem(27000, "Loop", true,
                          uniformStructure && commonStructure.equalsIgnoreCase("loop"));
    structureMenu.addItem(27001, "One-shot", true, uniformStructure
                          && (commonStructure.equalsIgnoreCase("one-shot")
                              || commonStructure.equalsIgnoreCase("oneshot")));
    structureMenu.addSeparator();
    structureMenu.addItem(27002, "Reset structure override", anyStructureOverride);
    menu.addSubMenu("Structure", structureMenu);

    bool anyManualBpm = false;
    for (const auto id : ids)
    {
        const auto it = displays.find(id);
        if (it != displays.end() && it->second.bpmOverride == OverrideState::Value) anyManualBpm = true;
    }
    juce::PopupMenu bpmMenu;
    bpmMenu.addItem(25001, "Set BPM...");
    bpmMenu.addItem(25003, "Clear manual BPM", anyManualBpm);
    menu.addSubMenu("BPM", bpmMenu);

    // Genre: one value per file, with a manual override that survives reanalysis.
    const auto genreNames = readRepo->genreNames();
    bool anyGenreOverride = false, anyGenreUnknown = false;
    juce::String commonGenre;
    bool haveCommonGenre = false, uniformGenre = true;
    for (const auto id : ids)
    {
        const auto it = displays.find(id);
        if (it == displays.end()) { uniformGenre = false; continue; }
        const auto& d = it->second;
        if (d.genreOverride != OverrideState::None) anyGenreOverride = true;
        if (d.genreOverride == OverrideState::Unknown) anyGenreUnknown = true;
        if (! haveCommonGenre) { commonGenre = d.genre; haveCommonGenre = true; }
        else if (! commonGenre.equalsIgnoreCase(d.genre)) uniformGenre = false;
    }
    juce::PopupMenu genreMenu;
    for (int i = 0; i < genreNames.size(); ++i)
        genreMenu.addItem(genreMenuFirstId + i, genreNames[i], true,
                          uniformGenre && commonGenre.equalsIgnoreCase(genreNames[i]));
    genreMenu.addSeparator();
    genreMenu.addItem(26190, "Unknown", true, anyGenreUnknown);
    genreMenu.addItem(26191, "Clear manual genre", anyGenreOverride);
    genreMenu.addItem(26192, "+ Custom genre...");
    menu.addSubMenu("Genre", genreMenu);

    // Sound Design: the UCS category, one per sample. The menu mirrors the published vocabulary,
    // so a 715-entry list stays two clicks deep. Hidden while the module is off.
    struct CategoryChoice { juce::String catId; };
    if (soundDesignEnabled())
    {
        const auto& catalog = ucs::Catalog::get();
        auto assigned = readRepo->ucsCategories(ids);
        juce::String commonCategory;
        bool haveCommonCategory = false, uniformCategory = true, anyCategory = false;
        for (auto id : ids)
        {
            const auto found = assigned.find(id);
            const auto value = found == assigned.end() ? juce::String() : found->second;
            anyCategory = anyCategory || value.isNotEmpty();
            if (! haveCommonCategory) { commonCategory = value; haveCommonCategory = true; }
            else if (value != commonCategory) uniformCategory = false;
        }
        juce::PopupMenu categoryMenu;
        categoryMenu.addItem(58190, "Clear category", anyCategory);
        if (!embeddedUi)
        {
            categoryMenu.addItem(58192, "Write UCS tags to files...", anyCategory);
            categoryMenu.addItem(58193, "Remove UCS tags from files...");
        }
        categoryMenu.addSeparator();
        const auto categoryNames = catalog.categories();
        for (int i = 0; i < categoryNames.size(); ++i)
        {
            const auto entries = catalog.inCategory(categoryNames[(size_t) i]);
            juce::PopupMenu sub;
            for (int j = 0; j < (int) entries.size(); ++j)
            {
                const auto& entry = entries[(size_t) j];
                auto label = entry.subCategory.toLowerCase().replace("_", " ");
                label = label.substring(0, 1).toUpperCase() + label.substring(1);
                const bool checked = uniformCategory && commonCategory == entry.catId;
                sub.addItem(50000 + i * 100 + j, label, true, checked);
            }
            categoryMenu.addSubMenu(categoryNames[(size_t) i], sub);
        }
        menu.addSubMenu("Category", categoryMenu);
        // The import reads a CatID the file name already carries; it renames nothing and leaves
        // every row a person classified or cleared untouched.
        int namedRows = 0;
        for (const auto& record : selection)
            if (ucs::Catalog::catIdFromFileName(record.fileName).isNotEmpty()) ++namedRows;
        menu.addItem(58191, namedRows > 0
            ? "Import category from file names (" + juce::String(namedRows) + ")..."
            : juce::String("Import category from file names..."), namedRows > 0);
    }

    menu.addItem(9001, allStarred ? "Unstar" : "Star", true, false, starMenuImage());
    // Analysis and AutoTag decode audio and write the catalog in batches; a plugin leaves both to
    // the application, like scanning and file processing.
    if (embeddedUi)
    {
        menu.addSectionHeader("Analysis and AutoTag run in the SONICATOR app");
    }
    else
    {
        const bool smartAvailable = smart != nullptr && ! (indexer && indexer->progress().running);
        menu.addItem(9005, selection.size() > 1 ? "Analyze selected (" + juce::String(selection.size()) + ")"
                                                : juce::String("Analyze selected"),
                     smartAvailable);
        const bool autoTagIdle = autoTag != nullptr && ! autoTag->progress().running
            && ! (indexer && indexer->progress().running)
            && ! (smart && smart->progress().running)
            && (tagging == nullptr || ! tagging->progress().running);
        menu.addItem(9006, "AutoTag selected...", autoTagIdle);
        const bool resetIdle = ! ids.empty() && autoTagDialog == nullptr
            && (tagging == nullptr || ! tagging->progress().running)
            && (autoTag == nullptr || ! autoTag->progress().running);
        menu.addItem(9007, "Reset tags...", resetIdle);
    }
#if JUCE_MAC
    const juce::String openLabel = "Open in Finder";
#elif JUCE_WINDOWS
    const juce::String openLabel = "Open in Explorer";
#else
    const juce::String openLabel = "Open folder";
#endif
    const juce::File leadFile(lead.filePath);
    menu.addItem(9002, openLabel, leadFile.existsAsFile() || leadFile.getParentDirectory().isDirectory());
    const auto duplicate = readRepo->duplicateInfo(lead.id);
    if (duplicate.has_value() && duplicate->groupSize > 1)
        menu.addItem(9004, "Show all " + juce::String(duplicate->groupSize) + " copies");
    DeletionStamps stamps;
    if (! embeddedUi)
    {
        menu.addSeparator();
        stamps = freezeDiskDeletion(selection);
        const bool canDelete = !stamps.empty();
        const auto addDeleteAction = [&](int id, const juce::String& commandId)
        {
            const auto* command = commands.find(commandId);
            jassert(command != nullptr);
            if (command == nullptr) return;
            auto item = hints.item(id, command->name, commandId, canDelete);
            item.colour = theme::danger;
            menu.addItem(std::move(item));
        };
        addDeleteAction(9028, "library.deleteFromDisk");
        addDeleteAction(9032, "library.deletePermanently");
        // Duplicate cleanup is a whole-catalog action; it lives in the library menu and here.
        menu.addItem(9029, "Find duplicates...", ! isSplitRunning() && ! isExtractRunning()
                                                   && ! isNormalizeRunning() && ! isBatchRunning());
        // The query file, not the whole selection: a similarity search needs one reference sound.
        const bool leadSearchable = lead.fileHash.isNotEmpty()
            && FileScanner::isSupportedFormat(juce::File(lead.filePath))
            && juce::File(lead.filePath).existsAsFile();
        menu.addItem(9031, "Find similar...", leadSearchable
            && ! isSplitRunning() && ! isExtractRunning() && ! isNormalizeRunning() && ! isBatchRunning());
    }
    menu.showMenuAsync(juce::PopupMenu::Options().withTargetComponent(&library).withTargetScreenArea(
                           { screenPosition.x, screenPosition.y, 1, 1 })
                           .withMaximumNumColumns(1)
                           .withPreferredPopupDirection(juce::PopupMenu::Options::PopupDirection::downwards),
        [safe = juce::Component::SafePointer<MainComponent>(this), ids, allStarred, allHave, recent,
         stamps = std::move(stamps), files = selection, leadRef = lead, leadPath = lead.filePath, leadHash = lead.fileHash,
         ignoredPaths, allIgnored, anyInherited, splitCandidates,
         extractCandidates, customList,
          standardTypes, normalizeRecords, genreNames, catalogPath = dbPath,
          roundTagPillCentre](int result)
        {
            if (safe == nullptr || result == 0 || safe->dbPath != catalogPath) return;
            if (result == 9026)
            {
                if (roundTagPillCentre != nullptr)
                    safe->showRoundTagMenuForIds(
                        ids, safe->getLocalPoint(nullptr, *roundTagPillCentre));
                return;
            }
            // Defence in depth: the plugin hides these items, and no path may start them either.
            if (safe->embeddedUi && (result == 9005 || result == 9006 || result == 9007
                                     || result == 9008 || result == 9010 || result == 9025
                                     || result == 9028 || result == 9029 || result == 9031 || result == 9032))
                return;
            if ((safe->isSplitRunning() || safe->isExtractRunning())
                && result != 9000 && result != 9002 && result != 9004)
            {
                safe->status.setText("Wait for the running job to finish.", juce::dontSendNotification);
                return;
            }
            try
            {
                if (result == 9028)
                {
                    safe->deleteFilesFromDisk(files, stamps);
                    return;
                }
                if (result == 9032)
                {
                    safe->deleteFilesPermanently(files, stamps);
                    return;
                }
                if (result == 9029)
                {
                    safe->openDuplicateCleanup();
                    return;
                }
                if (result == 9031)
                {
                    safe->startSimilarSearch(leadRef);
                    return;
                }
                if (result == 9025)
                {
                    batch::SourceSelection batchSelection;
                    batchSelection.kind = batch::SourceSelection::Kind::rows;
                    batchSelection.rows = ids;
                    safe->openBatchProcessing(batchSelection);
                    return;
                }
                if (result == 9030)
                {
                    std::vector<juce::File> spectralFiles;
                    for (const auto& record : files)
                    {
                        const juce::File file(record.filePath);
                        if (file.existsAsFile()) spectralFiles.push_back(file);
                    }
                    safe->startSpectralAnalysis(std::move(spectralFiles));
                    return;
                }
                if (result == 25001)
                {
                    juce::String initial = "120";
                    if (ids.size() == 1)
                    {
                        const auto bpmDisplays = safe->readRepo->smartDisplays(ids);
                        if (! bpmDisplays.empty() && bpmDisplays.begin()->second.hasBpm)
                            initial = juce::String(bpmDisplays.begin()->second.bpm, 2);
                    }
                    auto captured = ids;
                    dialogs::showPrompt(*safe, "Set BPM", "Tempo (20 to 300)", initial,
                        [safe, captured](const juce::String& text)
                        {
                            if (safe == nullptr) return;
                            const auto bpm = text.getDoubleValue();
                            if (! (bpm >= 20.0 && bpm <= 300.0))
                            {
                                safe->status.setText("BPM must be between 20 and 300",
                                                     juce::dontSendNotification);
                                return;
                            }
                            safe->setBpmForRows(captured, bpm);
                        });
                    return;
                }
                if (result == 25003)
                {
                    safe->clearBpmForRows(ids);
                    return;
                }
                if ((result == 58192 || result == 58193) && !safe->embeddedUi)
                {
                    if (safe->diskDeletionBlocked() || safe->readRepo == nullptr)
                    {
                        safe->status.setText("Finish scanning or processing files first", juce::dontSendNotification);
                        return;
                    }
                    const bool remove = result == 58193;
                    struct Edit { juce::File file; juce::String stamp, code; int64_t id; };
                    std::vector<Edit> edits;
                    const auto assigned = safe->readRepo->ucsCategories(ids);
                    for (const auto& row : safe->diskDeletionCandidates(files, &stamps))
                    {
                        juce::File f(row.filePath);
                        if (!f.hasFileExtension("wav;aif;aiff;flac;ogg;mp3;m4a;aac")) continue;
                        const auto it = assigned.find(row.id);
                        if (!remove && (it == assigned.end() || !ucs::Catalog::get().contains(it->second))) continue;
                        edits.push_back({ f, stamps.at(row.filePath), remove ? juce::String() : it->second, row.id });
                    }
                    if (edits.empty())
                    {
                        safe->status.setText("No eligible files for UCS editing", juce::dontSendNotification);
                        return;
                    }
                    auto root = juce::File::getSpecialLocation(juce::File::userDocumentsDirectory);
                   #if JUCE_WINDOWS
                    if (juce::File("D:\\").isDirectory()) root = juce::File("D:\\");
                   #endif
                    const auto folder = root.getChildFile("Sonicator Backups").getChildFile(
                        "UCS-edits-" + juce::Time::getCurrentTime().formatted("%Y%m%d-%H%M%S")
                        + "-" + juce::Uuid().toString().substring(0, 8));
                    const juce::String title = remove ? "Remove embedded UCS tags" : "Write UCS tags to files";
                    auto message = juce::String(remove ? "Remove embedded UCS fields from " : "Write each catalog category into ")
                        + juce::String((int)edits.size()) + " of " + juce::String((int)files.size())
                        + " selected file(s)? Manual catalog choices stay in place.\n\nOriginals will be backed up in\n"
                        + folder.getFullPathName();
                    dialogs::showAlert(*safe, title, message, { { remove ? "Remove" : "Write", 1 }, { "Cancel", 0 } },
                        [safe, edits, folder, title](int choice)
                        {
                            if (choice != 1 || !safe || safe->diskDeletionBlocked()) return;
                            safe->status.setText("Verifying UCS edits...", juce::dontSendNotification);
                            safe->cacheMaintenance.addJob([safe, edits, folder, title]
                            {
                                std::vector<Edit> done;
                                juce::StringArray errors;
                                for (const auto& edit : edits)
                                {
                                    const auto* job = juce::ThreadPoolJob::getCurrentThreadPoolJob();
                                    if (job && job->shouldExit()) break;
                                    const auto backup = folder.getChildFile(juce::String((juce::int64)edit.id))
                                                              .getChildFile(edit.file.getFileName());
                                    auto outcome = ucs::editEmbedded(edit.file, edit.stamp, edit.code, backup);
                                    if (outcome.wasOk()) done.push_back(edit);
                                    else errors.add(edit.file.getFullPathName() + "  " + outcome.getErrorMessage());
                                }
                                juce::MessageManager::callAsync([safe, done, errors, folder, title]
                                {
                                    if (!safe) return;
                                    for (const auto& edit : done)
                                        safe->enqueueCatalogSync(edit.file, edit.id, false);
                                    auto report = juce::String((int)done.size()) + " updated, " + juce::String(errors.size())
                                        + " skipped.\n" + folder.getFullPathName();
                                    if (!errors.isEmpty()) report += "\n\n" + errors.joinIntoString("\n", 0, 4);
                                    dialogs::showAlert(*safe, title, report, { { "OK", 1 } }, [](int) {},
                                        juce::MessageBoxIconType::InfoIcon);
                                });
                            });
                        }, juce::MessageBoxIconType::WarningIcon);
                    return;
                }
                if (result == 58191)
                {
                    safe->importUcsFromNames(files);
                    return;
                }
                if (result == 58190 || (result >= 50000 && result < 50000 + 100 * 82))
                {
                    if (safe->writeRepo == nullptr) return;
                    juce::String catId;
                    if (result != 58190)
                    {
                        const auto names = ucs::Catalog::get().categories();
                        const int categoryIndex = (result - 50000) / 100;
                        const int subIndex = (result - 50000) % 100;
                        if (categoryIndex < 0 || categoryIndex >= names.size()) return;
                        const auto entries =
                            ucs::Catalog::get().inCategory(names[(size_t) categoryIndex]);
                        if (subIndex < 0 || subIndex >= (int) entries.size()) return;
                        catId = entries[(size_t) subIndex].catId;
                    }
                    // A category write is a person's decision: it always wins, and clearing it
                    // records a manual clear so a later UCS file-name import cannot undo it.
                    const auto outcome = safe->writeRepo->setUcsCategory(
                        ids, catId, result == 58190 ? SampleRepository::UcsSource::manualClear
                                                    : SampleRepository::UcsSource::manual);
                    safe->reloadLibrary();
                    safe->status.setText(
                        result == 58190
                            ? "Category cleared for " + juce::String(outcome.changed) + " sample(s)"
                            : "Category set to " + ucs::Catalog::get().label(catId) + " for "
                                  + juce::String(outcome.changed) + " sample(s)",
                        juce::dontSendNotification);
                    return;
                }
                if (result >= genreMenuFirstId)
                {
                    const int index = result - genreMenuFirstId;
                    if (index < genreNames.size())
                    {
                        SmartOverride value;
                        value.textValue = genreNames[index];
                        for (auto id : ids)
                            safe->writeRepo->setSmartOverride(id, SmartField::Genre, value);
                        safe->reloadLibrary();
                        safe->status.setText("Genre set to " + genreNames[index] + " for "
                                             + juce::String(ids.size()) + " sample(s)",
                                             juce::dontSendNotification);
                    }
                    return;
                }
                if (result == 26190 || result == 26191)
                {
                    for (auto id : ids)
                    {
                        if (result == 26191)
                        {
                            safe->writeRepo->clearSmartOverride(id, SmartField::Genre);
                        }
                        else
                        {
                            SmartOverride unknown;
                            unknown.cleared = true;
                            safe->writeRepo->setSmartOverride(id, SmartField::Genre, unknown);
                        }
                    }
                    safe->reloadLibrary();
                    safe->status.setText((result == 26191 ? "Manual genre cleared for "
                                                          : "Genre marked unknown for ")
                                         + juce::String(ids.size()) + " sample(s)",
                                         juce::dontSendNotification);
                    return;
                }
                if (result == 26192)
                {
                    dialogs::showPrompt(*safe, "Custom genre", "Genre name",
                                        juce::String(),
                        [safe, ids, catalogPath](const juce::String& name)
                        {
                            if (safe == nullptr || safe->dbPath != catalogPath
                                || name.trim().isEmpty() || safe->writeRepo == nullptr)
                                return;
                            SmartOverride value;
                            value.textValue = name.trim();
                            for (auto id : ids)
                                safe->writeRepo->setSmartOverride(id, SmartField::Genre, value);
                            safe->reloadLibrary();
                        });
                    return;
                }
                if (result == 27000 || result == 27001)
                {
                    safe->applyStructureOverride(ids, result == 27000 ? "loop" : "one-shot");
                }
                else if (result == 27002)
                {
                    if (safe->writeRepo == nullptr) return;
                    for (const auto id : ids)
                        safe->writeRepo->clearSmartOverride(id, SmartField::Structure);
                    safe->reloadLibrary();
                    safe->status.setText("Structure override reset for "
                                             + juce::String((int) ids.size()) + " sample(s)",
                                         juce::dontSendNotification);
                }
                else if (result == 9020)
                {
                    for (auto id : ids)
                    {
                        safe->writeRepo->clearSmartOverride(id, SmartField::Type);
                        // Clear the Type example, keep confirmed tags and their row.
                        const auto feedback = safe->writeRepo->feedbackFor(id);
                        if (feedback)
                        {
                            const auto tags = safe->writeRepo->confirmedTagNames(id);
                            if (tags.isEmpty())
                            {
                                safe->writeRepo->removeFeedback(id);
                                AcousticClassifierService::getSharedAdaptiveClassifier().removePrototype(id);
                            }
                            else
                            {
                                safe->writeRepo->recordFeedback(id, {}, tags, feedback->features,
                                                                SampleRepository::FeedbackOrigin::user);
                                AcousticClassifierService::getSharedAdaptiveClassifier()
                                    .updatePrototypeEvidence(id, tags, feedback->fileHash);
                            }
                        }
                        else
                            AcousticClassifierService::getSharedAdaptiveClassifier().removePrototype(id);
                    }
                    safe->triggerAdaptiveLearning(ids);
                    safe->reloadLibrary();
                    safe->status.setText("Reset type override for " + juce::String(ids.size()) + " sample(s)", juce::dontSendNotification);
                }
                else if (result == 9021)
                {
                    safe->promptCustomType([safe, ids, files, standardTypes](juce::String name)
                    {
                        if (safe == nullptr || name.trim().isEmpty() || safe->writeRepo == nullptr) return;
                        name = name.trim();
                        for (const auto& st : standardTypes)
                        {
                            if (st.equalsIgnoreCase(name))
                            {
                                safe->applyTypeOverride(ids, files, st);
                                return;
                            }
                        }
                        safe->writeRepo->addCustomType(name);
                        safe->applyTypeOverride(ids, files, name);
                    });
                }
                else if (result >= 40000)
                {
                    const size_t index = (size_t) (result - 40000);
                    if (index < customList.size())
                        safe->applyTypeOverride(ids, files, customList[index]);
                }
                else if (result >= 30000)
                {
                    const size_t index = (size_t) (result - 30000);
                    if (index < (size_t) standardTypes.size())
                        safe->applyTypeOverride(ids, files, standardTypes[(int) index]);
                }
                else if (result >= 20000)
                {
                    const size_t index = (size_t) (result - 20000);
                    if (index >= recent.size()) return;
                    const auto tag = recent[index];
                    const int added = safe->assignTagAndRemember(ids, tag.id);
                    safe->status.setText(added > 0
                        ? "Tagged " + juce::String(added) + " of " + juce::String(ids.size())
                            + " selected file(s) as " + tag.name
                        : "All selected files already have the tag " + tag.name,
                        juce::dontSendNotification);
                    safe->reloadLibrary();
                }
                else if (result == 9000)
                {
                    juce::Array<juce::File> selected;
                    for (const auto& record : files)
                        if (juce::File(record.filePath).existsAsFile()) selected.add(juce::File(record.filePath));
                    if (selected.isEmpty()) { safe->status.setText("No existing files to copy.",juce::dontSendNotification); return; }
                    const bool native = copyFilesToClipboard(selected);
                    safe->status.setText(native ? "Copied " + juce::String(selected.size()) + " file(s)"
                                                : "Copied " + juce::String(selected.size()) + " path(s)",juce::dontSendNotification);
                }
                else if (result == 9008)
                {
                    safe->startSplit(splitCandidates);
                }
                else if (result == 9010)
                {
                    auto files = extractCandidates.embedded;
                    files.insert(files.end(), extractCandidates.images.begin(), extractCandidates.images.end());
                    safe->startExtract(files, extractCandidates.entries);
                }
                else if (const auto* command = findEditCommand(EditAction::normalizeSelected);
                         command != nullptr && result == command->id)
                {
                    safe->startNormalizeSelected(normalizeRecords);
                }
                else if (result == 9009)
                {
                    int changed = 0;
                    if (allIgnored)
                    {
                        std::vector<juce::String> pathsToUnignore;
                        for (const auto& record : files)
                            if (safe->readRepo->hasExactIgnore(record.filePath))
                                pathsToUnignore.push_back(record.filePath);
                        changed = safe->writeRepo->unignorePaths(pathsToUnignore);
                    }
                    else
                    {
                        std::vector<juce::String> pathsToIgnore;
                        for (const auto& record : files)
                            if (! isPathIgnored(record.filePath, ignoredPaths))
                                pathsToIgnore.push_back(record.filePath);
                        changed = safe->writeRepo->ignorePaths(pathsToIgnore, false);
                    }
                    const auto updatedIgnored = safe->readRepo->ignoredPaths();
                    safe->library.setIgnoredPaths(updatedIgnored);
                    safe->folders.setIgnoredPaths(updatedIgnored, safe->filter.showIgnored);
                    safe->favorites.setIgnoredPaths(updatedIgnored, safe->filter.showIgnored);
                    safe->ensureSelectedFolderVisible();
                    safe->reloadLibrary();
                    safe->status.setText((allIgnored ? "Stopped ignoring " : "Ignoring ")
                        + juce::String(changed) + " file(s)", juce::dontSendNotification);
                }
                else if (result == 9001)
                {
                    safe->writeRepo->setStarred(ids, ! allStarred);
                    if (safe->filter.starredOnly)
                    {
                        safe->reloadLibrary();
                    }
                    else
                    {
                        safe->library.setStarredInPlace(ids, ! allStarred);
                        if (safe->selectedSampleId > 0 && std::find(ids.begin(), ids.end(), safe->selectedSampleId) != ids.end())
                        {
                            if (auto selected = safe->readRepo->findById(safe->selectedSampleId))
                                safe->updateSelectionStatus(*selected);
                        }
                    }
                }
                else if (result == 9002)
                {
                    const juce::File file(leadPath);
                    if (file.existsAsFile()) file.revealToUser();
                    else if (file.getParentDirectory().isDirectory()) file.getParentDirectory().revealToUser();
                    else safe->status.setText("Folder is not available.",juce::dontSendNotification);
                }
                else if (result == 9005)
                {
                    if (safe->smart == nullptr) return;
                    std::vector<int64_t> selectedIds;
                    for (const auto& record : files) selectedIds.push_back(record.id);
                    if (! selectedIds.empty() && safe->smart->progress().running)
                    {
                        int queued = 0;
                        for (auto id : selectedIds) if (safe->smart->requestSample(id)) ++queued;
                        safe->status.setText("Queued " + juce::String(queued)
                            + " sample(s) for smart analysis", juce::dontSendNotification);
                    }
                    else if (safe->smart->startSelected(selectedIds))
                    {
                        safe->smartWasRunning = true;
                        safe->status.setText("Analyzing " + juce::String(selectedIds.size())
                            + " selected sample(s)", juce::dontSendNotification);
                    }
                    else
                        safe->status.setText("Smart analysis could not start", juce::dontSendNotification);
                }
                else if (result == 9006)
                {
                    std::vector<int64_t> selectedIds;
                    for (const auto& record : files) selectedIds.push_back(record.id);
                    safe->startAutoTagSelected(selectedIds);
                }
                else if (result == 9007)
                {
                    safe->resetTagsSelected(ids);
                }
                else if (result == 9004)
                {
                    if (leadHash.isEmpty()) return;
                    safe->filter.duplicateHash = leadHash;
                    safe->filter.hideDuplicates = false;
                    safe->filter.text.clear(); safe->filter.includeTags.clear();
                    safe->filter.excludeTags.clear(); safe->filter.matchAnyTag = false;
                    safe->filter.starredOnly = false; safe->selectedFolder.clear();
                    safe->search.clear(); safe->pendingSearch.clear();
                    safe->folders.clearSelection();
                    safe->pageOffset = 0;
                    safe->reloadLibrary();
                }
                else if (result == 9003)
                {
                    safe->promptTagName("New tag", {}, [safe, ids](juce::String name)
                    {
                        if (safe == nullptr || name.trim().isEmpty() || safe->writeRepo == nullptr) return;
                        try
                        {
                            const auto colour = tagPalette[safe->allTags.size() % std::size(tagPalette)].colour;
                            const auto id = safe->writeRepo->createTag(name, colour);
                            safe->assignTagAndRemember(ids, id);
                            safe->reloadLibrary();
                        }
                        catch (const std::exception& e) { safe->status.setText(juce::String::fromUTF8(e.what()),juce::dontSendNotification); }
                    });
                }
                else if (result >= 10000)
                {
                    const size_t index = (size_t) (result - 10000);
                    if (index >= safe->allTags.size()) return;
                    const auto tag = safe->allTags[index];
                    const auto state = allHave.find(tag.id);
                    const bool assign = state == allHave.end() || ! state->second;
                    if (assign) safe->assignTagAndRemember(ids, tag.id);
                    else
                    {
                        safe->writeRepo->recordTagEvidence(ids, tag.id, false);
                        safe->triggerAdaptiveLearning(ids);
                    }
                    safe->reloadLibrary();
                }
            }
            catch (const std::exception& e) { safe->status.setText(juce::String::fromUTF8(e.what()),juce::dontSendNotification); }
        });
}
void MainComponent::promptTagName(const juce::String& title, const juce::String& initial,
                                  std::function<void(juce::String)> onAccept)
{
    dialogs::showPrompt(*this, title, "Tag name:", initial, std::move(onAccept));
}
void MainComponent::promptCustomType(std::function<void(juce::String)> onAccept)
{
    dialogs::showPrompt(*this, "New custom type", "Type name:", {}, std::move(onAccept));
}
void MainComponent::applyTypeOverride(const std::vector<int64_t>& ids,
                                      const std::vector<SampleRecord>& files,
                                      const juce::String& type)
{
    if (ids.empty() || writeRepo == nullptr) return;
    SmartOverride val;
    val.textValue = type;
    for (auto id : ids)
    {
        writeRepo->setSmartOverride(id, SmartField::Type, val);
    }
    reloadLibrary();
    status.setText("Set type to " + type + " for " + juce::String(ids.size()) + " sample(s)", juce::dontSendNotification);

    triggerAdaptiveLearning(ids);
    juce::ignoreUnused(files);
}
void MainComponent::applyStructureOverride(const std::vector<int64_t>& ids,
                                           const juce::String& value)
{
    if (ids.empty() || writeRepo == nullptr) return;
    SmartOverride overrideValue;
    overrideValue.textValue = value;
    try
    {
        for (const auto id : ids)
            writeRepo->setSmartOverride(id, SmartField::Structure, overrideValue);
    }
    catch (const std::exception& error)
    {
        status.setText(juce::String::fromUTF8(error.what()), juce::dontSendNotification);
        return;
    }
    reloadLibrary();
    status.setText("Structure set to " + value + " for " + juce::String((int) ids.size())
                       + " sample(s)", juce::dontSendNotification);
}
void MainComponent::refreshSmartCollections()
{
    const bool available = readRepo != nullptr && readRepo->hasSavedCollections();
    collectionsLabel.setVisible(available);
    saveCollection.setVisible(available);
    if (! available)
    {
        collections.setEntries({});
        collections.setVisible(false);
        return;
    }
    std::vector<CollectionList::Entry> entries;
    for (const auto& collection : readRepo->smartCollections())
        entries.push_back({ collection.id, collection.name });
    const bool hasEntries = ! entries.empty();
    collections.setEntries(std::move(entries));
    collections.setVisible(hasEntries);
    saveCollection.setEnabled(! filter.isSimilarView());
    resized();
}
void MainComponent::promptSaveSmartCollection()
{
    if (writeRepo == nullptr) return;
    if (filter.isSimilarView())
    {
        status.setText("Leave the similar view before saving a collection",
                       juce::dontSendNotification);
        return;
    }
    if (! writeRepo->hasSavedCollections())
    {
        status.setText("Open the SONICATOR app once so it can create the collection table",
                       juce::dontSendNotification);
        return;
    }
    auto suggested = filter.text.trim();
    if (suggested.isEmpty()) suggested = "Collection";
    if (suggested.length() > 60) suggested = suggested.substring(0, 60);
    auto safe = juce::Component::SafePointer<MainComponent>(this);
    const auto catalogPath = dbPath;
    dialogs::showPrompt(*this, "Save collection", "Collection name", suggested,
        [safe, catalogPath](const juce::String& name)
        {
            if (safe == nullptr || safe->dbPath != catalogPath || safe->writeRepo == nullptr)
                return;
            const auto trimmed = name.trim();
            if (trimmed.isEmpty())
            {
                safe->status.setText("A collection needs a name", juce::dontSendNotification);
                return;
            }
            const auto id = safe->writeRepo->createSavedCollection(
                trimmed, serializeCollectionFilter(safe->filter));
            if (id <= 0)
            {
                safe->status.setText("A collection named \"" + trimmed + "\" already exists",
                                     juce::dontSendNotification);
                return;
            }
            safe->refreshSmartCollections();
            safe->status.setText("Collection \"" + trimmed + "\" saved",
                                 juce::dontSendNotification);
        });
}
void MainComponent::applySmartCollection(int64_t id)
{
    if (readRepo == nullptr) return;
    const auto all = readRepo->smartCollections();
    const auto found = std::find_if(all.begin(), all.end(),
        [id](const SavedCollection& collection) { return collection.id == id; });
    if (found == all.end())
    {
        refreshSmartCollections();
        return;
    }
    LibraryFilter loaded;
    if (! deserializeCollectionFilter(found->filters, loaded))
    {
        status.setText("Collection \"" + found->name + "\" is unreadable",
                       juce::dontSendNotification);
        return;
    }
    // A collection is a query over the whole catalog. The folder, the duplicate group and a
    // similarity result describe one moment; the view preferences stay as the person left them.
    loaded.folder.clear();
    loaded.showIgnored = filter.showIgnored;
    loaded.hideDuplicates = filter.hideDuplicates;
    loaded.duplicateHash.clear();
    loaded.idOrder.clear();
    loaded.similarView = false;
    loaded.similarOrdered = false;
    filter = std::move(loaded);
    selectedFolder.clear();
    folders.clearSelection();
    search.setText(filter.text, false);
    pendingSearch = filter.text;
    lastSearchChange = juce::Time::getMillisecondCounter();
    updateTypeFilterChip();
    updateCategoryFilterChip();
    pageOffset = 0;
    reloadLibrary();
    status.setText("Collection \"" + found->name + "\" applied", juce::dontSendNotification);
}
void MainComponent::showCollectionContextMenu(int64_t id, juce::Point<int> screenPosition)
{
    if (readRepo == nullptr) return;
    const auto all = readRepo->smartCollections();
    const auto found = std::find_if(all.begin(), all.end(),
        [id](const SavedCollection& collection) { return collection.id == id; });
    if (found == all.end()) return;
    juce::PopupMenu menu;
    menu.setLookAndFeel(&look);
    menu.addItem(1, "Rename...");
    menu.addItem(2, "Delete...");
    auto safe = juce::Component::SafePointer<MainComponent>(this);
    const auto catalogPath = dbPath;
    menu.showMenuAsync(
        juce::PopupMenu::Options().withTargetScreenArea({ screenPosition.x, screenPosition.y, 1, 1 }),
        [safe, id, catalogPath](int result)
        {
            if (safe == nullptr || safe->dbPath != catalogPath) return;
            if (result == 1) safe->renameSmartCollectionPrompt(id);
            else if (result == 2) safe->deleteSmartCollectionPrompt(id);
        });
}
void MainComponent::renameSmartCollectionPrompt(int64_t id)
{
    if (readRepo == nullptr || writeRepo == nullptr) return;
    const auto all = readRepo->smartCollections();
    const auto found = std::find_if(all.begin(), all.end(),
        [id](const SavedCollection& collection) { return collection.id == id; });
    if (found == all.end()) return;
    const auto initial = found->name;
    auto safe = juce::Component::SafePointer<MainComponent>(this);
    const auto catalogPath = dbPath;
    dialogs::showPrompt(*this, "Rename collection", "Collection name", initial,
        [safe, id, catalogPath](const juce::String& name)
        {
            if (safe == nullptr || safe->dbPath != catalogPath || safe->writeRepo == nullptr)
                return;
            const auto trimmed = name.trim();
            if (trimmed.isEmpty())
            {
                safe->status.setText("A collection needs a name", juce::dontSendNotification);
                return;
            }
            if (! safe->writeRepo->renameSavedCollection(id, trimmed))
            {
                safe->status.setText("A collection named \"" + trimmed + "\" already exists",
                                     juce::dontSendNotification);
                return;
            }
            safe->refreshSmartCollections();
            safe->status.setText("Collection renamed to \"" + trimmed + "\"",
                                 juce::dontSendNotification);
        });
}
void MainComponent::deleteSmartCollectionPrompt(int64_t id)
{
    if (readRepo == nullptr || writeRepo == nullptr) return;
    const auto all = readRepo->smartCollections();
    const auto found = std::find_if(all.begin(), all.end(),
        [id](const SavedCollection& collection) { return collection.id == id; });
    if (found == all.end()) return;
    const auto name = found->name;
    auto safe = juce::Component::SafePointer<MainComponent>(this);
    const auto catalogPath = dbPath;
    dialogs::showAlert(*this, "Delete collection",
        "Delete \"" + name + "\"? The samples and their metadata stay untouched.",
        { { "Delete", 1 }, { "Cancel", 0 } },
        [safe, id, name, catalogPath](int choice)
        {
            if (safe == nullptr || choice != 1 || safe->dbPath != catalogPath
                || safe->writeRepo == nullptr)
                return;
            if (! safe->writeRepo->deleteSavedCollection(id))
            {
                safe->status.setText("Collection \"" + name + "\" could not be deleted",
                                     juce::dontSendNotification);
                safe->refreshSmartCollections();
                return;
            }
            safe->refreshSmartCollections();
            safe->status.setText("Collection \"" + name + "\" deleted",
                                 juce::dontSendNotification);
        });
}

} // namespace sonicator
