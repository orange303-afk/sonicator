#include "SampleList.h"
#include "ui/shell/Theme.h"

namespace sonicator::rea
{
namespace
{
constexpr int starLane = 30;
constexpr int textInset = 10;

juce::String shortMeta(const SmartDisplay* display, const SampleRecord& sample)
{
    juce::StringArray parts;
    if (display != nullptr && display->type.isNotEmpty()) parts.add(display->type);
    if (display != nullptr && display->hasBpm) parts.add(juce::String(display->bpm, 0) + " BPM");
    if (display != nullptr && display->key.isNotEmpty()) parts.add(display->key);
    if (parts.isEmpty()) parts.add(sample.format.toUpperCase());
    return parts.joinIntoString("  ·  ");
}
} // namespace

SampleList::SampleList()
{
    setOpaque(true);
    setWantsKeyboardFocus(true);
    addAndMakeVisible(viewport);
    viewport.setViewedComponent(&canvas, false);
    viewport.setScrollBarsShown(true, false);
    viewport.setScrollBarThickness(10);
    viewport.onScroll = [this]
    {
        if (! onNearEnd) return;
        const int bottom = viewport.getViewPositionY() + viewport.getMaximumVisibleHeight();
        const bool nearEndNow = bottom >= canvas.getHeight() - rowHeight() * 3;
        if (nearEndNow && ! nearEndReported) { nearEndReported = true; onNearEnd(); }
        else if (! nearEndNow) nearEndReported = false;
    };
    canvas.addMouseListener(this, false);
}

SampleList::~SampleList()
{
    canvas.removeMouseListener(this);
    viewport.setViewedComponent(nullptr, false);
}

void SampleList::setRows(std::vector<SampleRecord> rows, std::map<int64_t, SmartDisplay> displays)
{
    const auto cursorId = cursorRow >= 0 && cursorRow < (int) samples.size()
                              ? samples[(size_t) cursorRow].id : 0;
    samples = std::move(rows);
    smart = std::move(displays);
    starred.clear();
    for (const auto& sample : samples)
        if (sample.starred) starred.insert(sample.id);

    // Keep the same sample under the cursor when a refresh returns it again.
    cursorRow = -1;
    selected.clear();
    for (int i = 0; i < (int) samples.size(); ++i)
        if (cursorId != 0 && samples[(size_t) i].id == cursorId)
        {
            cursorRow = i;
            selected.insert(cursorId);
            break;
        }
    anchorRow = cursorRow;
    pendingCollapseRow = -1;
    nearEndReported = false;
    layoutCanvas();
    canvas.repaint();
    notifyCursor();
}

void SampleList::appendRows(std::vector<SampleRecord> rows, std::map<int64_t, SmartDisplay> displays)
{
    const int firstNew = (int) samples.size();
    for (auto& sample : rows)
    {
        if (sample.starred) starred.insert(sample.id);
        samples.push_back(std::move(sample));
    }
    for (auto& entry : displays) smart[entry.first] = std::move(entry.second);
    nearEndReported = false;
    layoutCanvas();
    canvas.repaint(juce::Rectangle<int>(0, firstNew * rowHeight(), canvas.getWidth(),
                                        (int) rows.size() * rowHeight()));
}

void SampleList::setStarredInPlace(const std::vector<int64_t>& ids, bool starredState){
    for (const auto id : ids)
    {
        if (starredState) starred.insert(id);
        else starred.erase(id);
        for (auto& sample : samples)
            if (sample.id == id) sample.starred = starredState;
    }
    canvas.repaint();
}

void SampleList::clear()
{
    samples.clear();
    smart.clear();
    starred.clear();
    selected.clear();
    cursorRow = anchorRow = pendingCollapseRow = -1;
    layoutCanvas();
    canvas.repaint();
    notifyCursor();
}

const SampleRecord* SampleList::cursorSample() const
{
    if (cursorRow < 0 || cursorRow >= (int) samples.size()) return nullptr;
    return &samples[(size_t) cursorRow];
}

std::vector<SampleRecord> SampleList::selectionInOrder() const
{
    std::vector<SampleRecord> rows;
    for (int i = 0; i < (int) samples.size(); ++i)
        if (selected.count(samples[(size_t) i].id) > 0) rows.push_back(samples[(size_t) i]);
    if (rows.empty())
        if (const auto* cursor = cursorSample()) rows.push_back(*cursor);
    return rows;
}

void SampleList::setMetadataVisible(bool visible)
{
    if (metadataVisible == visible) return;
    const double topRow = (double) viewport.getViewPositionY() / rowHeight();
    metadataVisible = visible;
    layoutCanvas();
    viewport.setViewPosition(0, juce::roundToInt(topRow * rowHeight()));
    canvas.repaint();
}

void SampleList::layoutCanvas()
{
    const int width = juce::jmax(60, viewport.getMaximumVisibleWidth());
    canvas.setSize(width, juce::jmax(viewport.getHeight(), (int) samples.size() * rowHeight()));
}

void SampleList::resized()
{
    viewport.setBounds(getLocalBounds());
    layoutCanvas();
}

void SampleList::paint(juce::Graphics& g) { g.fillAll(theme::table); }

void SampleList::paintRows(juce::Graphics& g)
{
    const auto width = canvas.getWidth();
    const auto height = rowHeight();
    g.fillAll(theme::table);
    for (int i = 0; i < (int) samples.size(); ++i)
    {
        const auto& sample = samples[(size_t) i];
        auto row = juce::Rectangle<int>(0, i * height, width, height);
        const bool isSelected = selected.count(sample.id) > 0;
        const bool isCursor = i == cursorRow;

        g.setColour(isSelected ? theme::selection.withAlpha(0.55f)
                               : (isCursor ? theme::hover.withAlpha(0.35f)
                                           : (i % 2 == 1 ? theme::rowAlternate : theme::table)));
        g.fillRect(row);
        if (isCursor && hasKeyboardFocus(true))
        {
            g.setColour(theme::accent.withAlpha(0.5f));
            g.fillRect(row.withWidth(2));
        }

        const auto starArea = row.removeFromRight(starLane);
        const auto content = row.reduced(textInset, 4);
        // No file-system call here: paint runs for every visible row on every repaint, and a stat
        // per row per frame would put the catalog's disk on REAPER's message thread. The catalog
        // already records a missing file, and the app's rescan keeps that flag current.
        const bool missing = sample.missing;

        g.setColour(missing ? theme::disabled(theme::text) : theme::text);
        g.setFont(fonts::font(12.5f, fonts::Weight::medium));
        g.drawFittedText(sample.fileName, metadataVisible ? content.withHeight(19) : content,
                         juce::Justification::centredLeft, 1);

        if (metadataVisible)
        {
            const auto display = smart.find(sample.id);
            g.setColour(theme::muted);
            g.setFont(fonts::font(10.5f));
            const auto meta = missing ? juce::String("missing on disk")
                                      : shortMeta(display == smart.end() ? nullptr : &display->second, sample);
            g.drawFittedText(meta, content.withTrimmedTop(20).withHeight(15),
                             juce::Justification::centredLeft, 1);
        }

        const bool starredHere = starred.count(sample.id) > 0;
        g.setColour(starredHere ? theme::accent : theme::muted.withAlpha(0.45f));
        g.setFont(fonts::font(14.0f));
        g.drawText(juce::String::charToString(starredHere ? 0x2605 : 0x2606), starArea,
                   juce::Justification::centred, false);

        g.setColour(theme::line.withAlpha(0.25f));
        g.drawHorizontalLine(row.getBottom() - 1, (float) textInset, (float) width - textInset);
    }
    if (samples.empty())
    {
        g.setColour(theme::muted);
        g.setFont(fonts::font(12.0f));
        g.drawFittedText("Nothing matches", canvas.getLocalBounds().withHeight(60),
                         juce::Justification::centredTop, 2);
    }
}

int SampleList::rowAt(int y) const
{
    const int row = y / rowHeight();
    return row >= 0 && row < (int) samples.size() ? row : -1;
}

bool SampleList::starHit(int row, int x) const
{
    return row >= 0 && x >= canvas.getWidth() - starLane;
}

void SampleList::selectRow(int row, bool additive, bool range)
{
    if (row < 0 || row >= (int) samples.size()) return;
    const auto id = samples[(size_t) row].id;
    if (range && anchorRow >= 0)
    {
        const int from = juce::jmin(anchorRow, row), to = juce::jmax(anchorRow, row);
        for (int i = from; i <= to; ++i) selected.insert(samples[(size_t) i].id);
    }
    else if (additive)
    {
        if (selected.count(id) > 0) selected.erase(id);
        else selected.insert(id);
        anchorRow = row;
    }
    else
    {
        selected.clear();
        selected.insert(id);
        anchorRow = row;
    }
    cursorRow = row;
    canvas.repaint();
    notifyCursor();
}

void SampleList::moveCursor(int delta, bool extend)
{
    if (samples.empty()) return;
    const int next = juce::jlimit(0, (int) samples.size() - 1,
                                  (cursorRow < 0 ? 0 : cursorRow + delta));
    selectRow(next, false, extend);
    // Keep the moved cursor visible inside the viewport.
    const int top = viewport.getViewPositionY();
    const int height = viewport.getMaximumVisibleHeight();
    const int rowTop = next * rowHeight();
    if (rowTop < top) viewport.setViewPosition(0, rowTop);
    else if (rowTop + rowHeight() > top + height)
        viewport.setViewPosition(0, rowTop + rowHeight() - height);
}

void SampleList::notifyCursor()
{
    if (onCursorChanged) onCursorChanged(cursorSample());
}

void SampleList::mouseDown(const juce::MouseEvent& event)
{
    grabKeyboardFocus();
    const int row = rowAt(event.y);
    if (event.mods.isPopupMenu())
    {
        dragArmed = false;
        dragging = false;
        pendingCollapseRow = -1;
        if (row < 0)
        {
            selected.clear();
            cursorRow = anchorRow = -1;
            canvas.repaint();
            notifyCursor();
            return;
        }
        if (selected.count(samples[(size_t) row].id) == 0)
        {
            selectRow(row, false, false);
        }
        else
        {
            cursorRow = row;
            canvas.repaint();
            notifyCursor();
        }
        if (onContextMenu) onContextMenu(selectionInOrder(), event.getScreenPosition());
        return;
    }
    if (row < 0)
    {
        pendingCollapseRow = -1;
        selected.clear();
        cursorRow = anchorRow = -1;
        canvas.repaint();
        notifyCursor();
        return;
    }
    if (starHit(row, event.x))
    {
        pendingCollapseRow = -1;
        const auto id = samples[(size_t) row].id;
        if (onStarToggled) onStarToggled({ id }, starred.count(id) == 0);
        return;
    }
    pressPoint = event.getPosition();
    dragArmed = true;
    dragging = false;
    const bool additive = event.mods.isCommandDown() || event.mods.isCtrlDown();
    const bool range = event.mods.isShiftDown();
    if (! additive && ! range && selected.size() > 1
        && selected.count(samples[(size_t) row].id) > 0)
    {
        pendingCollapseRow = row;
        cursorRow = row;
        canvas.repaint();
        notifyCursor();
        return;
    }
    pendingCollapseRow = -1;
    selectRow(row, additive, range);
}

void SampleList::mouseDrag(const juce::MouseEvent& event)
{
    if (multiDragging)
    {
        if (onMultiDragMove) onMultiDragMove(multiDragPaths.size(), event.getScreenPosition());
        return;
    }
    if (! dragArmed) return;
    if (! dragging && event.getPosition().getDistanceFrom(pressPoint) < 6) return;
    dragging = true;
    dragArmed = false;
    pendingCollapseRow = -1;
    juce::StringArray paths;
    for (const auto& sample : selectionInOrder())
        if (! sample.isDiscEntry() && juce::File(sample.filePath).existsAsFile())
            paths.add(sample.filePath);
    if (paths.size() > 1)
    {
        multiDragging = true;
        multiDragPaths = std::move(paths);
        canvas.setMouseCursor(juce::MouseCursor::DraggingHandCursor);
        if (onMultiDragMove) onMultiDragMove(multiDragPaths.size(), event.getScreenPosition());
        return;
    }
    if (! paths.isEmpty() && onDragStarted) onDragStarted(paths);
}

void SampleList::mouseUp(const juce::MouseEvent& event)
{
    if (multiDragging)
    {
        multiDragging = false;
        canvas.setMouseCursor(juce::MouseCursor::NormalCursor);
        if (onMultiDragMove) onMultiDragMove(0, {});
        auto paths = std::exchange(multiDragPaths, {});
        dragArmed = false;
        dragging = false;
        pendingCollapseRow = -1;
        if (onMultiDragFinished && ! paths.isEmpty())
            onMultiDragFinished(paths, event.getScreenPosition());
        return;
    }
    if (! dragging && pendingCollapseRow >= 0)
        selectRow(pendingCollapseRow, false, false);
    pendingCollapseRow = -1;
    dragArmed = false;
    dragging = false;
}

void SampleList::mouseDoubleClick(const juce::MouseEvent& event)
{
    const int row = rowAt(event.y);
    if (row < 0 || starHit(row, event.x) || ! event.mods.isLeftButtonDown()) return;
    if (onInsert) onInsert(samples[(size_t) row]);
}

bool SampleList::keyPressed(const juce::KeyPress& key)
{
    if (key.getKeyCode() == juce::KeyPress::upKey) { moveCursor(-1, key.getModifiers().isShiftDown()); return true; }
    if (key.getKeyCode() == juce::KeyPress::downKey) { moveCursor(1, key.getModifiers().isShiftDown()); return true; }
    if (key == juce::KeyPress::pageUpKey) { moveCursor(-8, false); return true; }
    if (key == juce::KeyPress::pageDownKey) { moveCursor(8, false); return true; }
    if (key == juce::KeyPress::returnKey || key.getKeyCode() == juce::KeyPress::spaceKey)
    {
        if (onAudition) onAudition();
        return true;
    }
    return false;
}
} // namespace sonicator::rea
