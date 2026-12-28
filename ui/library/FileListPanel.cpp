#include "FileListPanel.h"
#include "ui/shell/DesignTokens.h"
#include "core/export/DragMetadata.h"
#include "ui/shell/Theme.h"
#include <algorithm>
#include <cmath>
#include <cstdlib>
namespace sonicator {
juce::String formatLengthText(const double seconds)
{
    if (! (seconds > 0) || ! std::isfinite(seconds)) return "--";
    // 59.999 rounds to 60.00, which reads as a minute that is still in seconds; hand that edge to
    // the clock form instead of printing "60.00 s".
    if (seconds < 59.995) return juce::String(seconds, 2) + " s";
    const auto total = (int64_t) std::llround(seconds);
    const auto hours = total / 3600, minutes = (total / 60) % 60, rest = total % 60;
    juce::String out;
    if (hours > 0) out << juce::String(hours).paddedLeft('0', 2) << ":";
    out << juce::String(minutes).paddedLeft('0', 2) << ":" << juce::String(rest).paddedLeft('0', 2);
    return out;
}
juce::String formatFileSizeText(const int64_t bytes)
{
    if (bytes < 0) return "--";
    if (bytes < 1024) return juce::String((int) bytes) + " B";
    static const char* const units[] { "KB", "MB", "GB", "TB" };
    double value = (double) bytes / 1024.0;
    int unit = 0;
    while (value >= 1024.0 && unit < 3) { value /= 1024.0; ++unit; }
    // One decimal below 100 reads "9.8 MB" and "12.3 MB" at the same width. A round number and
    // anything past 100 drop it: the decimal would only cost width. (JUCE takes 0 decimal places
    // as "keep everything", so the whole case is rounded here rather than formatted there.)
    if (value < 100.0 && std::abs(value - std::round(value)) > 0.049)
        return juce::String(value, 1) + " " + units[unit];
    return juce::String((int64_t) std::llround(value)) + " " + units[unit];
}
juce::String formatDateText(const int64_t millisecondsSinceEpoch)
{
    if (millisecondsSinceEpoch <= 0) return "--";
    return juce::Time(millisecondsSinceEpoch).formatted("%Y-%m-%d");
}
juce::String sampleStatusText(const SampleRecord& r, bool ignored)
{
    if (r.missing) return "Missing";
    if (r.compatibility == AssetCompatibility::unsupported) return "Unsupported";
    if (r.compatibility == AssetCompatibility::invalid) return "Invalid";
    if (r.error.isNotEmpty()) return "Decode error";
    if (r.version == pendingAnalysisVersion && !ignored) return "Pending";
    return ignored ? "Ignored" : "Analyzed";
}
namespace {
void drawStar(juce::Graphics& g, juce::Rectangle<float> r, bool filled)
{
    juce::Path path;
    const auto centre = r.getCentre();
    const float outer = juce::jmin(r.getWidth(), r.getHeight()) / 2.0f;
    const float inner = outer * 0.45f;
    for (int i = 0; i < 10; ++i)
    {
        const float angle = -juce::MathConstants<float>::halfPi
            + i * juce::MathConstants<float>::pi / 5.0f;
        const float radius = (i % 2 == 0) ? outer : inner;
        const juce::Point<float> point(centre.x + std::cos(angle) * radius,
                                       centre.y + std::sin(angle) * radius);
        if (i == 0) path.startNewSubPath(point); else path.lineTo(point);
    }
    path.closeSubPath();
    if (filled) g.fillPath(path);
    else g.strokePath(path, juce::PathStrokeType(1.0f));
}
void drawProhibitionSign(juce::Graphics& g, juce::Rectangle<float> r)
{
    const auto outer = juce::jmin(r.getWidth(), r.getHeight()) * 0.5f - 0.8f;
    const auto circle = juce::Rectangle<float>(outer * 2.0f, outer * 2.0f).withCentre(r.getCentre());
    g.drawEllipse(circle, 1.3f);
    auto bar = circle.reduced(outer * 0.42f);
    g.drawLine(bar.getX(), bar.getY(), bar.getRight(), bar.getBottom(), 1.3f);
}
}
namespace {
juce::String formatBpm(double bpm)
{
    return std::abs(bpm - std::round(bpm)) < 0.05 ? juce::String((int) std::round(bpm))
                                                  : juce::String(bpm, 1);
}
juce::String withSmartMarkers(juce::String value, const SmartDisplay& d, int column)
{
    const bool edited = column == 10 ? d.typeOverride != OverrideState::None
                      : column == 11 ? d.bpmOverride != OverrideState::None
                      : column == 12 ? d.keyOverride != OverrideState::None
                                     : d.genreOverride != OverrideState::None;
    const auto state = column == 10 ? d.typeState : column == 11 ? d.bpmState
                     : column == 12 ? d.keyState : d.genreState;
    if (edited) value += " *";
    if (state == SmartState::Conflicting) value += " !";
    else if (state == SmartState::Ambiguous) value += " ?";
    if (d.pipelineState == SmartPipelineState::Stale) value += " ~";
    return value;
}
juce::String smartCellText(const SmartDisplay& d, int column)
{
    juce::String value;
    const bool notAnalyzed = d.pipelineState == SmartPipelineState::NotAnalyzed;
    if (column == 10)
    {
        if (d.typeOverride == OverrideState::NotApplicable) return "n/a";
        if (d.typeOverride == OverrideState::Unknown) return "edited unknown";
        if (d.type.isNotEmpty())
            value = d.type.substring(0, 1).toUpperCase() + d.type.substring(1);
        else if (d.typeState == SmartState::Unsupported || d.typeState == SmartState::NotApplicable)
            return "n/a";
        else if (d.typeState == SmartState::Error) return "!";
        else value = notAnalyzed ? "--" : "?";
    }
    else if (column == 11)
    {
        if (d.bpmOverride == OverrideState::NotApplicable) return "n/a";
        if (d.bpmOverride == OverrideState::Unknown) return "edited unknown";
        if (d.hasBpm) value = formatBpm(d.bpm);
        else if (d.bpmState == SmartState::NotApplicable || d.bpmState == SmartState::Unsupported)
            return "n/a";
        else if (d.bpmState == SmartState::Error) return "!";
        else value = notAnalyzed ? "--" : "?";
    }
    else if (column == 12)
    {
        if (d.keyOverride == OverrideState::NotApplicable) return "n/a";
        if (d.keyOverride == OverrideState::Unknown) return "edited unknown";
        if (d.key.isNotEmpty()) value = d.key;
        else if (d.keyState == SmartState::NotApplicable || d.keyState == SmartState::Unsupported)
            return "n/a";
        else if (d.keyState == SmartState::Error) return "!";
        else value = notAnalyzed ? "--" : "?";
    }
    else
    {
        if (d.genreOverride == OverrideState::NotApplicable) return "n/a";
        if (d.genreOverride == OverrideState::Unknown) return "edited unknown";
        if (d.genre.isNotEmpty()) value = d.genre;
        else if (d.genreState == SmartState::Error) return "!";
        // Empty is the honest answer when nothing named the genre; "--" only before a pass.
        else value = notAnalyzed ? "--" : "-";
    }
    return withSmartMarkers(value, d, column);
}
} // namespace
FileListPanel::FileListPanel()
{
    addAndMakeVisible(table); table.setRowHeight(studio::tableRowHeight);
    refreshTheme();
    table.setMultipleSelectionEnabled(true);
    table.addMouseListener(&rowDragListener, true);
    auto& h = table.getHeader();
    h.addColumn("",8,30,24,40);
    h.addColumn("SAMPLE",1,210,110,1200);
    h.addColumn("TYPE",10,80,50,170);
    h.addColumn("BPM",11,54,40,110);
    h.addColumn("KEY",12,74,50,160);
    h.addColumn("GENRE",13,84,60,180);
    // Sound Design: the UCS category a person assigned. Hidden until the module is switched on.
    h.addColumn("CATEGORY",16,118,64,220);
    h.setColumnVisible(16, false);
    h.addColumn("FORMAT",2,66,48,120);
    h.addColumn("LENGTH",3,78,56,140);
    // The file itself: how big it is and when it was created on disk.
    h.addColumn("SIZE",14,80,60,120);
    h.addColumn("CREATED",15,94,78,150);
    h.addColumn("RATE",4,78,56,140);
    h.addColumn("CH",5,56,40,80);
    h.addColumn("TAGS",7,130,70,350);
    h.addColumn("DUPLICATES",9,84,64,130);
    h.addColumn("STATUS",6,110,70,350);
    // Twelve columns do not fit a narrow library pane; shrink them to the available width
    // instead of clipping the right-hand columns.
    h.setStretchToFitActive(true);
    h.setSortColumnId(1,true);
}
void FileListPanel::resized()
{
    table.setBounds(getLocalBounds());
    // TableListBox fits the columns before the list knows its final width, so the list can report an
    // overflow for one layout step and flash a horizontal scrollbar while a divider drags the pane.
    // Fitting again against the settled width leaves a bar only when the columns truly cannot fit.
    table.getHeader().resizeAllColumnsToFit(table.getVisibleContentWidth());
    table.setMinimumContentWidth(table.getHeader().getTotalWidth());
}

void FileListPanel::lookAndFeelChanged() { refreshTheme(); }
void FileListPanel::refreshTheme()
{
    table.setColour(juce::ListBox::backgroundColourId,theme::table);
    table.setColour(juce::ListBox::outlineColourId,juce::Colours::transparentBlack);
    table.setColour(juce::ListBox::textColourId,theme::text);
    table.repaint();
}
void FileListPanel::selectRows(const std::vector<int>& rows)
{
    table.deselectAllRows();
    for (auto row : rows) if (row >= 0 && row < getNumRows()) table.selectRow(row, true, false);
}
bool FileListPanel::selectSampleById(int64_t sampleId)
{
    for (int row = 0; row < getNumRows(); ++row)
    {
        if (idAt(row) != sampleId) continue;
        const juce::ScopedValueSetter<bool> restoring(restoringSelection, true);
        table.deselectAllRows();
        table.selectRow(row, true, false);
        table.scrollToEnsureRowIsOnscreen(row);
        return true;
    }
    return false;
}
int64_t FileListPanel::idAt(int row) const
{
    const int total = virtualMode ? (int) virtualIds.size() : (int) visible.size();
    if (row < 0 || row >= total) return 0;
    return virtualMode ? virtualIds[(size_t) row] : visible[(size_t) row].id;
}
FileListPanel::ScrollPosition FileListPanel::captureScrollPosition() const
{
    const auto area = table.getViewport()->getViewArea();
    const int rowHeight = table.getRowHeight();
    const int rowCount = virtualMode ? (int) virtualIds.size() : (int) visible.size();
    ScrollPosition position { area.getPosition(), {} };
    for (int row = area.getY() / rowHeight; row < rowCount && row * rowHeight < area.getBottom(); ++row)
        position.visibleIds.push_back(idAt(row));
    return position;
}
void FileListPanel::restoreScrollPosition(const ScrollPosition& position)
{
    auto pixels = position.pixels;
    const int rowHeight = table.getRowHeight();
    const int rowCount = getNumRows();
    // Keep the first surviving visible row at the top, even if rows above it were removed.
    // JUCE clamps the original pixel position when there is no surviving visible row.
    for (auto id : position.visibleIds)
    {
        int row = 0;
        while (row < rowCount && idAt(row) != id) ++row;
        if (row == rowCount) continue;
        pixels.y = row * rowHeight + pixels.y % rowHeight;
        break;
    }
    table.getViewport()->setViewPosition(pixels);
}
const SampleRecord* FileListPanel::recordAt(int row)
{
    if (row < 0 || row >= getNumRows()) return nullptr;
    if (! virtualMode) return &visible[(size_t) row];
    const auto found = virtualRows.find(row);
    if (found != virtualRows.end()) return &found->second;
    loadVirtualBlock(row);
    const auto loaded = virtualRows.find(row);
    return loaded != virtualRows.end() ? &loaded->second : nullptr;
}
std::vector<SampleRecord> FileListPanel::getSelectedSamples()
{
    std::vector<SampleRecord> out;
    const auto rows = table.getSelectedRows();
    for (int i = 0; i < rows.size(); ++i)
        if (const auto* record = recordAt(rows[i])) out.push_back(*record);
    return out;
}
juce::StringArray FileListPanel::dragPaths()
{
    juce::StringArray candidates;
    for (const auto& record : getSelectedSamples())
    {
        candidates.add(record.filePath);
        const auto partner = stereoPartners.find(record.id);
        if (partner != stereoPartners.end()) candidates.addIfNotAlreadyThere(partner->second);
    }
    return ExternalFileDrag::existingPaths(candidates);
}
int FileListPanel::prepareRowDrag(int row, bool addToSelection)
{
    if (row < 0 || row >= getNumRows()) return row;
    if (! table.isRowSelected(row)) table.selectRow(row, true, ! addToSelection);
    return row;
}
void FileListPanel::notifyStarClick(int row)
{
    if (const auto* record = recordAt(row))
        if (onStarClicked) onStarClicked(*record);
}

bool FileListPanel::isScrollBarPoint(juce::Point<int> pos) const
{
    auto* viewport = table.getViewport();
    if (viewport == nullptr) return false;
    // The scrollbar lanes sit outside the visible content: vertical to the right of the content
    // width, horizontal below the content height. ListBox::getRowContainingPosition ignores x
    // beyond the row, so without this check a press on the scrollbar selects the row underneath it.
    const int contentRight = viewport->getX() + viewport->getMaximumVisibleWidth();
    const int contentBottom = viewport->getY() + viewport->getMaximumVisibleHeight();
    return pos.x >= contentRight || pos.y >= contentBottom;
}
void FileListPanel::handlePress(const juce::MouseEvent& e)
{
    const auto pos = e.getEventRelativeTo(&table).getPosition();
    // The header owns its own gesture: a press there is a sort or a column resize, never the start
    // of a row drag. Without this, dragging a column divider armed the selected row and a release
    // over the window ran the external-file drop, which starts Find similar.
    if (pos.y < table.getHeader().getHeight())
    {
        dragArmed = false;
        dragStarted = false;
        pressedRow = -1;
        return;
    }
    // A press on the scrollbar belongs to the scrollbar: keep the selection and do not arm a drag.
    if (isScrollBarPoint(pos))
    {
        dragArmed = false;
        dragStarted = false;
        pressedRow = -1;
        return;
    }
    // The star column is a control, not a drag handle: a left click toggles the favorite.
    if (! e.mods.isPopupMenu() && ! e.mods.isAltDown() && ! e.mods.isCommandDown())
    {
        const int starRow = table.getRowContainingPosition(pos.x, pos.y);
        if (starRow >= 0 && table.getHeader().getColumnIdAtX(pos.x) == 8)
        {
            dragArmed = false;
            notifyStarClick(starRow);
            return;
        }
    }
    if (e.mods.isAltDown() && onTagAltClicked != nullptr)
    {
        const int row = table.getRowContainingPosition(pos.x, pos.y);
        const int column = table.getHeader().getColumnIdAtX(pos.x);
        if (row >= 0 && column == 7)
        {
            if (const auto* record = recordAt(row))
            {
                const auto found = rowTags.find(record->id);
                if (found != rowTags.end())
                {
                    const auto cell = table.getCellPosition(row, 7, true);
                    for (const auto& hit : tagHits(found->second, cell.getWidth()))
                        if (hit.bounds.translated(cell.getX(), cell.getY()).contains(pos))
                        {
                            dragArmed = false;
                            onTagAltClicked(record->id, hit.tagId);
                            return;
                        }
                }
            }
        }
    }
    dragOrigin = pos;
    dragStarted = false;
    pressedRow = table.getRowContainingPosition(pos.x, pos.y);
    dragArmed = pressedRow >= 0;
    if (dragArmed) prepareRowDrag(pressedRow, e.mods.isCommandDown() || e.mods.isShiftDown());
}
void FileListPanel::handleDrag(const juce::MouseEvent& e)
{
    if (! dragArmed || dragStarted) return;
    const auto pos = e.getEventRelativeTo(&table).getPosition();
    if (! ExternalFileDrag::exceedsThreshold(pos.x - dragOrigin.x, pos.y - dragOrigin.y)) return;
    dragStarted = true;
    dragArmed = false;
    if (onMatchedDrag && onMatchedDrag (getSelectedSamples(), &table)) return;
    const auto paths = dragPaths();
    if (paths.isEmpty())
    {
        if (onDragMessage) onDragMessage("Selected files are missing or unavailable");
        return;
    }
    // Known tempo/root travel with the file: WAV is copied and spliced, other readable formats are
    // encoded to WAV in the cache. EBL rows skip this and are converted below.
    juce::StringArray problems;
    std::map<juce::String, DragMetadata> metadataByPath;
    for (const auto& record : getSelectedSamples())
    {
        const auto display = smartDisplays.find(record.id);
        if (display == smartDisplays.end()) continue;
        const auto metadata = dragMetadataForDisplay(display->second);
        if (! hasDragMetadata(metadata)) continue;
        metadataByPath[record.filePath] = metadata;
        const auto partner = stereoPartners.find(record.id);
        if (partner != stereoPartners.end()) metadataByPath[partner->second] = metadata;
    }
    juce::StringArray prepared;
    for (const auto& path : paths)
    {
        const auto metadata = metadataByPath.find(path);
        const juce::File source(path);
        if (metadata == metadataByPath.end() || ! canMaterialiseWithMetadata(source))
        {
            prepared.add(path);
            continue;
        }
        juce::String error;
        const auto copy = materialiseWithMetadata(source, metadata->second,
                                                  ExternalFileDrag::dragCacheFolder(), error);
        if (copy == juce::File())
        {
            // A failed metadata copy must not drop the file from the drag.
            problems.add(source.getFileName() + ": " + error);
            prepared.add(path);
        }
        else
            prepared.add(copy.getFullPathName());
    }
    const auto files = ExternalFileDrag::materialiseForDrag(prepared, ExternalFileDrag::dragCacheFolder(),
                                                            problems);
    if (! problems.isEmpty() && onDragMessage) onDragMessage(problems.joinIntoString("; "));
    if (files.isEmpty()) return;
    ExternalFileDrag::start(files, &table, externalDrag);
}
void FileListPanel::handleRelease()
{
    dragArmed = false;
    dragStarted = false;
    pressedRow = -1;
}
void FileListPanel::loadVirtualBlock(int row)
{
    if (! rowLoader || virtualIds.empty()) return;
    const int total = (int) virtualIds.size();
    int start = juce::jmax(0, row - 100);
    int end = juce::jmin(total, start + 400);
    if (end - start < 400) start = juce::jmax(0, end - 400);
    std::vector<int64_t> ids(virtualIds.begin() + start, virtualIds.begin() + end);
    LoadedRows loaded;
    try { loaded = rowLoader(ids); }
    catch (...) { return; }
    std::map<int64_t, SampleRecord> byId;
    for (auto& record : loaded.records) byId[record.id] = std::move(record);
    for (int i = start; i < end; ++i)
    {
        const auto found = byId.find(virtualIds[(size_t) i]);
        if (found != byId.end()) virtualRows[i] = found->second;
    }
    for (auto& [id, tags] : loaded.tags) rowTags[id] = std::move(tags);
    for (auto& [id, count] : loaded.duplicates) duplicateCounts[id] = count;
    for (auto& [id, display] : loaded.smart) smartDisplays[id] = std::move(display);
    for (auto& [id, partner] : loaded.stereoPairs) stereoPartners[id] = std::move(partner);
    for (auto& [id, label] : loaded.ucs) ucsLabels[id] = std::move(label);
    evictVirtualRows(row);
}
void FileListPanel::evictVirtualRows(int centreRow)
{
    if (virtualRows.size() <= 4000) return;
    for (auto it = virtualRows.begin(); it != virtualRows.end();)
    {
        if (std::abs(it->first - centreRow) > 2000)
        {
            rowTags.erase(it->second.id);
            duplicateCounts.erase(it->second.id);
            it = virtualRows.erase(it);
        }
        else ++it;
    }
    for (auto it = smartDisplays.begin(); it != smartDisplays.end();)
        if (virtualRows.find(it->first) == virtualRows.end()) it = smartDisplays.erase(it);
        else ++it;
    for (auto it = stereoPartners.begin(); it != stereoPartners.end();)
        if (virtualRows.find(it->first) == virtualRows.end()) it = stereoPartners.erase(it);
        else ++it;
    for (auto it = ucsLabels.begin(); it != ucsLabels.end();)
        if (virtualRows.find(it->first) == virtualRows.end()) it = ucsLabels.erase(it);
        else ++it;
}
void FileListPanel::setVirtualSamples(std::vector<int64_t> orderedIds, RowLoader loader)
{
    std::vector<int64_t> selectedIds;
    int64_t leadId = 0;
    const auto selectedRows = table.getSelectedRows();
    for (int i = 0; i < selectedRows.size(); ++i) selectedIds.push_back(idAt(selectedRows[i]));
    const int leadRow = table.getLastRowSelected();
    if (leadRow >= 0 && leadRow < getNumRows()) leadId = idAt(leadRow);
    const juce::ScopedValueSetter<bool> restoring(restoringSelection, true);
    virtualMode = true;
    ownerOrdered = true;
    virtualIds = std::move(orderedIds);
    virtualRows.clear();
    all.clear(); visible.clear(); search.clear();
    rowTags.clear(); duplicateCounts.clear(); smartDisplays.clear(); stereoPartners.clear();
    ucsLabels.clear();
    rowLoader = std::move(loader);
    table.deselectAllRows();
    table.updateContent();
    int restoredLead = -1;
    for (int row = 0; row < (int) virtualIds.size(); ++row)
    {
        const auto id = virtualIds[(size_t) row];
        if (std::find(selectedIds.begin(), selectedIds.end(), id) == selectedIds.end()) continue;
        table.selectRow(row, true, false);
        if (id == leadId) restoredLead = row;
    }
    if (restoredLead >= 0)
    {
        table.selectRow(restoredLead, true, false);
        table.scrollToEnsureRowIsOnscreen(restoredLead);
    }
    else table.scrollToEnsureRowIsOnscreen(0);
    repaint();
}
void FileListPanel::setSamples(std::vector<SampleRecord> records, bool alreadyOrdered)
{
    std::vector<int64_t> selectedIds;
    int64_t leadId = 0;
    const auto selectedRows = table.getSelectedRows();
    for (int i = 0; i < selectedRows.size(); ++i) selectedIds.push_back(idAt(selectedRows[i]));
    const int leadRow = table.getLastRowSelected();
    if (leadRow >= 0 && leadRow < getNumRows()) leadId = idAt(leadRow);
    const juce::ScopedValueSetter<bool> restoring(restoringSelection, true);
    virtualMode = false; virtualIds.clear(); virtualRows.clear(); rowLoader = nullptr;
    ownerOrdered = alreadyOrdered;
    rowTags.clear(); duplicateCounts.clear(); smartDisplays.clear(); stereoPartners.clear();
    ucsLabels.clear();
    all = std::move(records); rebuild();
    if (selectedIds.empty()) return;
    int restoredLead = -1;
    for (int row = 0; row < getNumRows(); ++row)
    {
        const auto id = idAt(row);
        if (std::find(selectedIds.begin(), selectedIds.end(), id) == selectedIds.end()) continue;
        table.selectRow(row, true, false);
        if (id == leadId) restoredLead = row;
    }
    if (restoredLead >= 0) table.selectRow(restoredLead, true, false);
}
void FileListPanel::setRowTags(std::map<int64_t, std::vector<Tag>> tags)
{
    rowTags = std::move(tags);
    table.repaint();
}
void FileListPanel::setDuplicateCounts(std::map<int64_t, int> counts)
{
    duplicateCounts = std::move(counts);
    table.repaint();
}
void FileListPanel::setSmartDisplays(std::map<int64_t, SmartDisplay> displays)
{
    smartDisplays = std::move(displays);
    table.repaint();
}
void FileListPanel::setStereoPairs(std::map<int64_t, juce::String> partnerPaths)
{
    stereoPartners = std::move(partnerPaths);
    table.repaint();
}
void FileListPanel::setUcsCategoryLabels(std::map<int64_t, juce::String> labels)
{
    ucsLabels = std::move(labels);
    table.repaint();
}
void FileListPanel::setCategoryColumnVisible(bool visible)
{
    table.getHeader().setColumnVisible(16, visible);
    // A hidden column still costs width in a stretch-to-fit header until it is laid out again.
    resized();
}
void FileListPanel::setIgnoredPaths(std::vector<IgnoredPath> paths)
{
    ignoredPaths = std::move(paths);
    table.repaint();
}
void FileListPanel::setStarredInPlace(const std::vector<int64_t>& ids, bool starred)
{
    const std::set<int64_t> idSet(ids.begin(), ids.end());
    for (auto& r : all) if (idSet.count(r.id)) r.starred = starred;
    for (auto& r : visible) if (idSet.count(r.id)) r.starred = starred;
    for (auto& [row, r] : virtualRows) if (idSet.count(r.id)) r.starred = starred;
    table.repaint();
}
void FileListPanel::setSearchText(const juce::String& text)
{
    if (virtualMode) return; // whole-catalog search is executed in SQL by the owner
    search = text.trim(); rebuild();
}
void FileListPanel::rebuild()
{
    visible.clear();
    for (auto& r : all) if (search.isEmpty() || r.fileName.containsIgnoreCase(search)) visible.push_back(r);
    // A page that came from the catalog query keeps the catalog's order. Sorting it again here
    // would order only the rows of this page, and for Type/BPM/Key/Genre there is no local key at
    // all, which is how an ascending BPM page could read 95, 100, 90.
    if (! ownerOrdered) sortVisible(sortColumn, ascending);
    table.deselectAllRows(); table.updateContent(); repaint();
}
void FileListPanel::sortOrderChanged(int column, bool forwards)
{
    if (column == 7 || column == 8 || column == 9)
    {
        // Tags are shown for context but are not a sort key; keep the header arrow on the real one.
        const juce::ScopedValueSetter<bool> restoring(restoringSelection, true);
        table.getHeader().setSortColumnId(sortColumn, ascending);
        return;
    }
    sortColumn = column; ascending = forwards;
    // An owner-ordered page is re-queried; its new order arrives with the next setSamples call.
    if (! ownerOrdered) sortVisible(column, forwards);
    table.updateContent(); table.repaint();
    // Rebuilding a page re-applies its order locally; only a real header click reaches the owner.
    if (! restoringSelection && onSortChanged != nullptr) onSortChanged(column, forwards);
}
void FileListPanel::sortVisible(int column, bool forwards)
{
    // Type, BPM, Key and Genre are resolved by the catalog query, which knows the manual overrides
    // and the "unknown last" rule; a page has no local key for them.
    if (column >= 10) return;
    std::stable_sort(visible.begin(),visible.end(),[column,forwards](const auto& a,const auto& b)
    {
        int order = 0;
        if (column == 3) order = (a.duration > b.duration) - (a.duration < b.duration);
        else if (column == 4) order = (a.sampleRate > b.sampleRate) - (a.sampleRate < b.sampleRate);
        else if (column == 5) order = a.numChannels - b.numChannels;
        else if (column == 2) order = a.format.compareIgnoreCase(b.format);
        else if (column == 6) order = a.error.compareIgnoreCase(b.error);
        else order = a.fileName.compareIgnoreCase(b.fileName);
        if (order == 0) return a.id < b.id;
        return forwards ? order < 0 : order > 0;
    });
}
void FileListPanel::paintRowBackground(juce::Graphics& g,int row,int width,int height,bool selected)
{
    g.fillAll(selected ? theme::selection : (row % 2 ? theme::rowAlternate : theme::table));
    const auto* record = recordAt(row);
    if (record != nullptr && isPathIgnored(record->filePath, ignoredPaths))
    {
        g.setColour(theme::background.withAlpha(selected ? 0.15f : 0.45f));
        g.fillAll();
    }
    g.setColour(theme::line.withAlpha(0.25f)); g.drawHorizontalLine(height-1,0,(float) width);
    if (selected)
    {
        // The selection is the accent's job: a 2 px stripe on the left edge, so a selected row is
        // readable even where the row fill is covered by tags or a star.
        g.setColour(theme::accent);
        g.fillRect(juce::Rectangle<int>(0, 0, 2, height));
    }
}
std::vector<FileListPanel::TagHit> FileListPanel::tagHits(const std::vector<Tag>& tags, int width) const
{
    std::vector<TagHit> hits;
    int x = 8;
    for (const auto& tag : tags)
    {
        if (x >= width - 12) break;
        const int textWidth = juce::GlyphArrangement::getStringWidthInt(fonts::font(11), tag.name);
        const int textArea = juce::jmax(0, width - x - 6);
        const int drawn = juce::jmin(textWidth, textArea);
        hits.push_back({ { x, 0, 10 + drawn, 22 }, tag.name, tag.id });
        x += juce::jmin(textWidth + 10, juce::jmax(0, width - x));
    }
    return hits;
}

void FileListPanel::paintCell(juce::Graphics& g,int row,int col,int w,int h,bool)
{
    const auto* record = recordAt(row);
    if (record == nullptr) return;
    const auto& r = *record;
    const bool ignored = isPathIgnored(r.filePath, ignoredPaths);
    if (col == 8)
    {
        const auto area = juce::Rectangle<float>(0, 0, (float) w, (float) h).withSizeKeepingCentre(14.0f, 14.0f);
        if (isIncompatible(r.compatibility))
        {
            // The same 14x14 cell as the star: a required star keeps its stored value and returns
            // as soon as the asset becomes compatible or the verdict is reset.
            g.setColour(juce::Colour(0xffe05a5a));
            drawProhibitionSign(g, area);
            return;
        }
        g.setColour(r.starred ? theme::text : theme::muted.withAlpha(0.55f));
        drawStar(g, area, r.starred);
        return;
    }
    if (col == 9)
    {
        if (stereoPartners.count(r.id) != 0)
        {
            g.setColour(theme::muted); g.setFont(fonts::font(12));
            g.drawText("L+R", 8, 0, w - 12, h, juce::Justification::centredLeft, true);
            return;
        }
        const auto found = duplicateCounts.find(r.id);
        if (found == duplicateCounts.end() || found->second < 2)
        {
            g.setColour(theme::muted.withAlpha(0.4f)); g.setFont(fonts::font(12));
            g.drawText("--",8,0,w-12,h,juce::Justification::centredLeft,true);
        }
        else
        {
            g.setColour(theme::muted); g.setFont(fonts::font(12));
            g.drawText(juce::String(juce::CharPointer_UTF8("\xc3\x97")) + juce::String(found->second),
                       8,0,w-12,h,juce::Justification::centredLeft,true);
        }
        return;
    }
    if (col == 10 || col == 11 || col == 12 || col == 13)
    {
        const auto found = smartDisplays.find(r.id);
        const auto value = found == smartDisplays.end() ? juce::String("--")
                                                        : smartCellText(found->second, col);
        g.setColour(value == "--" ? theme::muted.withAlpha(0.5f) : theme::muted);
        g.setFont(fonts::font(12));
        g.drawText(value, 8, 0, w - 12, h, juce::Justification::centredLeft, true);
        return;
    }
    if (col == 16)
    {
        const auto found = ucsLabels.find(r.id);
        const bool known = found != ucsLabels.end() && found->second.isNotEmpty();
        g.setColour(known ? theme::muted : theme::muted.withAlpha(0.4f));
        g.setFont(fonts::font(12));
        g.drawText(known ? found->second : juce::String("--"), 8, 0, w - 12, h,
                   juce::Justification::centredLeft, true);
        return;
    }
    if (col == 7)
    {
        const auto found = rowTags.find(r.id);
        if (found == rowTags.end() || found->second.empty())
        {
            g.setColour(theme::muted.withAlpha(0.5f)); g.setFont(fonts::font(12));
            g.drawText("--",10,0,w-16,h,juce::Justification::centredLeft,true);
            return;
        }
        g.setFont(fonts::font(11));
        const auto hits = tagHits(found->second, w);
        for (const auto& hit : hits)
        {
            auto tag = found->second.front();
            for (const auto& candidate : found->second)
                if (candidate.id == hit.tagId) { tag = candidate; break; }
            const auto colour = juce::Colour(tag.colour);
            g.setColour(colour);
            g.fillEllipse((float) hit.bounds.getX(), h / 2.0f - 3.0f, 6.0f, 6.0f);
            g.setColour(theme::tagText(colour));
            g.drawText(tag.name, hit.bounds.getX() + 10, 0, juce::jmax(0, hit.bounds.getWidth() - 10), h,
                       juce::Justification::centredLeft, true);
        }
        return;
    }
    juce::String value;
    switch (col)
    {
        case 1: value = r.fileName; break;
        case 2: value = r.format; break;
        case 3: value = r.version == pendingAnalysisVersion ? "--" : formatLengthText(r.duration); break;
        case 4: value = r.sampleRate > 0 ? juce::String(r.sampleRate/1000,1) + " kHz" : "--"; break;
        case 5: value = stereoPartners.count(r.id) != 0 ? "L+R"
            : (r.numChannels > 0 ? juce::String(r.numChannels) : "--"); break;
        case 6: value = sampleStatusText(r, ignored); break;
        case 14: value = formatFileSizeText(r.fileSize); break;
        case 15: value = formatDateText(r.dateCreated); break;
    }
    g.setColour(isIncompatible(r.compatibility) || r.error.isNotEmpty()
        ? (theme::isDark ? juce::Colour(0xffff8b8b) : juce::Colour(0xffb3261e))
        : (ignored ? theme::muted : (col == 1 ? theme::text : theme::muted))); g.setFont(fonts::font(13));
    g.drawText(value,10,0,w-16,h,juce::Justification::centredLeft,true);
}
void FileListPanel::cellClicked(int row, int, const juce::MouseEvent& event)
{
    if (! event.mods.isPopupMenu() || row < 0 || row >= getNumRows() || ! onContextMenu) return;
    if (! table.isRowSelected(row)) table.selectRow(row, true);
    const auto selection = getSelectedSamples();
    const auto* lead = recordAt(row);
    if (lead != nullptr && ! selection.empty()) onContextMenu(selection, *lead, event.getScreenPosition());
}
void FileListPanel::cellDoubleClicked(int row,int,const juce::MouseEvent&)
{
    if (const auto* record = recordAt(row))
        if (onOpen) onOpen(*record);
}
void FileListPanel::returnKeyPressed(int row)
{
    if (const auto* record = recordAt(row))
        if (onOpen) onOpen(*record);
}
void FileListPanel::selectedRowsChanged(int row)
{
    if (restoringSelection) return;
    if (row >= 0 && row < getNumRows() && onSelected)
        if (const auto* record = recordAt(row)) onSelected(*record);
    if (onSelectionChanged) onSelectionChanged();
}
} // namespace sonicator
