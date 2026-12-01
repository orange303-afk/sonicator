#pragma once
#include <juce_gui_basics/juce_gui_basics.h>
#include <functional>
#include <vector>

namespace sonicator
{
// One pill in the round tag menu. tagId == 0 with action == true is the "All tags…" entry.
struct RoundTagItem
{
    int64_t tagId = 0;
    juce::String label;
    juce::Colour colour;
    bool assigned = false;
    bool action = false;
};

struct RoundTagPill
{
    RoundTagItem item;
    juce::Rectangle<float> bounds; // un-transformed pill rectangle
    juce::Point<float> centre;
    float angle = 0.0f;            // radians from the ring centre, 0 = right
    int ring = 0, slot = 0;
};

struct RoundTagGeometry
{
    juce::Point<float> centre;
    juce::Rectangle<float> hub;
    std::vector<RoundTagPill> pills;
    int rings = 1;                 // how many orbits the layout holds
    float baseRadius = 122.0f;     // radius of orbit 0
    float ringGap = 78.0f;         // distance between orbits
    float radiusOf(int ring) const noexcept { return baseRadius + ringGap * (float) ring; }
};

// Orbits are 78 px apart: radius 122, 200, 278 and so on. A short list is spread evenly instead
// of leaving a gap. The ring is shifted so every pill stays inside `available` with a 12 px
// margin; when it cannot fit, it is centred. The menu reveals orbit 0 and 1 at rest and the rest
// as the pointer travels outward.
RoundTagGeometry layoutRoundTagMenu(juce::Point<int> anchor,
                                    juce::Rectangle<int> available,
                                    const std::vector<std::vector<RoundTagItem>>& rings,
                                    const juce::Font& font);

// The two-orbit menu every earlier caller uses; forwards to the form above.
RoundTagGeometry layoutRoundTagMenu(juce::Point<int> anchor,
                                    juce::Rectangle<int> available,
                                    const std::vector<RoundTagItem>& inner,
                                    const std::vector<RoundTagItem>& outer,
                                    const juce::Font& font);

// Index of the pill whose rectangle is nearest the point, or -1 when the nearest is farther
// than `reach`. Reach 0 means "only inside a pill".
int roundTagNearest(const std::vector<RoundTagPill>& pills, juce::Point<float> mouse,
                    float reach = 90.0f);

// Transparent full-window overlay. It appears around a point, grows the pill the cursor is
// approaching, and reports one pick. The owner adds it as a child and sizes it to the window.
class RoundTagMenu final : public juce::Component, private juce::Timer
{
public:
    RoundTagMenu();
    ~RoundTagMenu() override;

    void open(RoundTagGeometry geometry, juce::String centreTitle, juce::String centreCaption);
    void close();
    bool isOpen() const noexcept { return openFlag; }

    // Typing while the menu is open narrows it: only tags whose label starts with the text stay,
    // as pills gathered around the pointer. Enter picks the closest pill (or the first match), a
    // click picks as usual, Escape clears the text before it closes the menu, Backspace edits it.
    void setFilterText(const juce::String& text);
    juce::String filterText() const { return query; }
    // Tag ids the menu currently shows, in ring order. Used by the tests.
    std::vector<int64_t> visibleTagIds() const;

    // 0 disables the appearance transition for tests and manual plates.
    void setAnimationDuration(int milliseconds) { animationMs = juce::jmax(0, milliseconds); }

    std::function<void(int64_t tagId)> onTagPicked;
    std::function<void()> onAllTagsPicked;
    std::function<void()> onDismissed;

    // How much of an orbit is shown, 0..1. Used by tests; the menu keeps this itself.
    float ringOpacity(int ring) const noexcept;

    void paint(juce::Graphics&) override;
    void mouseMove(const juce::MouseEvent&) override;
    void mouseDown(const juce::MouseEvent&) override;
    bool keyPressed(const juce::KeyPress&) override;

private:
    void timerCallback() override;
    void dismiss();
    void hideNow();
    void updateTargets();
    // Rebuilds the geometry for the current filter text: the whole menu when it is empty, the
    // matches as one ring around the pointer otherwise.
    void applyFilter();
    void pick(int index);
    juce::Rectangle<float> renderedBounds(int index) const;
    // How many orbits the pointer has asked for, as a continuous value: 2 at rest, 3 once the
    // pointer reaches the outer orbit, and so on.
    float revealTarget() const;
    // Snapshots the window under the ring once, at open time, for the frosted plate. A missing
    // parent (tests, plates) simply means no blur: the flat shade carries the contrast.
    void captureBackdrop();

    RoundTagGeometry geometry;
    // What open() was given, so clearing the filter restores the full menu exactly as it was.
    RoundTagGeometry openedGeometry;
    std::vector<RoundTagItem> allItems;
    juce::String query, openedTitle, openedCaption;
    juce::String title, caption;
    std::vector<float> growth, target;
    // Orbits shown, continuous: 2 at rest. `reveal` follows `revealTarget` with the same easing
    // the pills use, so an orbit fades in rather than popping.
    float reveal = 2.0f;
    // The frosted plate pre-rendered once per orbit count, all over the same area, so growing it
    // is a cross-fade between two images rather than a scaled draw that would drag a clipped edge
    // into the window.
    std::vector<std::pair<int, juce::Image>> plates;
    juce::Rectangle<float> plateArea;
    juce::Point<float> mouse { -1.0e6f, -1.0e6f };
    juce::Component::SafePointer<juce::Component> previousFocus;
    double openStarted = 0.0, closeStarted = 0.0, lastTick = 0.0;
    float openProgress = 0.0f;
    int animationMs = 260;
    bool openFlag = false, closing = false;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR(RoundTagMenu)
};
} // namespace sonicator
