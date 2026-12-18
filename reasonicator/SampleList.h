#pragma once
// The compact row list of the docked browser. It is deliberately its own component rather than a
// second FileListPanel: the library table carries fourteen columns for a full window, and a 300 px
// docker needs one line per sample with a star, a type, a tempo and a key beside the name.
#include "core/database/SampleRecord.h"
#include "core/smart/SmartTypes.h"
#include <juce_gui_basics/juce_gui_basics.h>
#include <functional>
#include <map>
#include <set>
#include <vector>

namespace sonicator::rea
{
class SampleList final : public juce::Component
{
public:
    SampleList();
    ~SampleList() override;

    void setRows(std::vector<SampleRecord> rows, std::map<int64_t, SmartDisplay> smart);
    // The next page of the same result, appended without touching the selection or the scroll.
    void appendRows(std::vector<SampleRecord> rows, std::map<int64_t, SmartDisplay> smart);
    // The catalog answered: rows changed in place without moving the list.
    void setStarredInPlace(const std::vector<int64_t>& ids, bool starred);
    void clear();
    void setMetadataVisible(bool);
    bool isMetadataVisible() const { return metadataVisible; }

    std::vector<SampleRecord> selectionInOrder() const;
    const SampleRecord* cursorSample() const;
    bool isStarred(int64_t id) const { return starred.count(id) > 0; }
    int rowCount() const { return (int) samples.size(); }

    std::function<void(const SampleRecord*)> onCursorChanged;
    std::function<void(const std::vector<int64_t>&, bool)> onStarToggled;
    // Return and Space audition; a double click imports only the clicked row.
    std::function<void()> onAudition;
    std::function<void(const SampleRecord&)> onInsert;
    // Called when the list scrolls near its end, so the owner can ask for the next page.
    std::function<void()> onNearEnd;
    // The gesture is handed to the owner, which owns the fallback when REAPER refuses the drag.
    std::function<void(const juce::StringArray&)> onDragStarted;
    // Multi-file drags show a live badge and present a placement dialog on drop into REAPER.
    std::function<void(const juce::StringArray&, juce::Point<int>)> onMultiDragFinished;
    std::function<void(int, juce::Point<int>)> onMultiDragMove;
    std::function<void(const std::vector<SampleRecord>&, juce::Point<int>)> onContextMenu;

    void focusList() { grabKeyboardFocus(); }
    void paint(juce::Graphics&) override;
    void resized() override;

private:
    // Two small adapters: the canvas paints the owner's rows, and the viewport reports scrolling so
    // the next page can be requested before the list runs out.
    struct Canvas final : juce::Component
    {
        explicit Canvas(SampleList& o) : owner(o) {}
        void paint(juce::Graphics& g) override { owner.paintRows(g); }
        SampleList& owner;
    };
    struct ListViewport final : juce::Viewport
    {
        void visibleAreaChanged(const juce::Rectangle<int>&) override
        {
            if (onScroll) onScroll();
        }
        std::function<void()> onScroll;
    };

    void paintRows(juce::Graphics&);
    void mouseDown(const juce::MouseEvent&) override;
    void mouseDrag(const juce::MouseEvent&) override;
    void mouseUp(const juce::MouseEvent&) override;
    void mouseDoubleClick(const juce::MouseEvent&) override;
    bool keyPressed(const juce::KeyPress&) override;
    void selectRow(int row, bool additive, bool range);
    void moveCursor(int delta, bool extend);
    void notifyCursor();
    void layoutCanvas();
    int rowHeight() const { return metadataVisible ? 44 : 28; }
    int rowAt(int y) const;
    bool starHit(int row, int x) const;

    ListViewport viewport;
    Canvas canvas { *this };
    std::vector<SampleRecord> samples;
    std::map<int64_t, SmartDisplay> smart;
    std::set<int64_t> starred, selected;
    int cursorRow = -1;
    int anchorRow = -1;
    int pendingCollapseRow = -1;
    // Where the press started, so a drag is not armed for a plain click in the list.
    juce::Point<int> pressPoint;
    bool dragArmed = false, dragging = false, multiDragging = false;
    juce::StringArray multiDragPaths;
    bool nearEndReported = false;
    bool metadataVisible = true;
};
} // namespace sonicator::rea
