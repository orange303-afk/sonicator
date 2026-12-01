#include <catch2/catch_test_macros.hpp>
#include <catch2/catch_approx.hpp>
#include "ui/library/RoundTagMenu.h"
#include "ui/shell/Motion.h"

using namespace sonicator;
using Catch::Approx;

namespace
{
std::vector<RoundTagItem> makeItems(int count, const juce::String& prefix)
{
    std::vector<RoundTagItem> out;
    for (int i = 0; i < count; ++i)
    {
        RoundTagItem item;
        item.tagId = i + 1;
        item.label = prefix + juce::String(i);
        item.colour = juce::Colours::orange;
        out.push_back(item);
    }
    return out;
}

juce::Font testFont() { return juce::Font(juce::FontOptions(10.5f)); }
}

TEST_CASE("Round tag layout uses two orbits", "[tags][round]")
{
    const auto geometry = layoutRoundTagMenu({ 400, 400 }, { 0, 0, 800, 800 },
                                             makeItems(8, "In"), makeItems(8, "Out"), testFont());
    REQUIRE(geometry.pills.size() == 16);
    REQUIRE(geometry.pills[0].centre.getDistanceFrom(geometry.centre) == Approx(122.0f).margin(1.5f));
    REQUIRE(geometry.pills[8].centre.getDistanceFrom(geometry.centre) == Approx(200.0f).margin(1.5f));
    REQUIRE(geometry.pills[0].angle == Approx(-juce::MathConstants<float>::halfPi).margin(0.001f));
    // The outer orbit starts half a step after the inner one.
    REQUIRE(geometry.pills[8].angle
            == Approx(-juce::MathConstants<float>::halfPi + juce::MathConstants<float>::pi / 8.0f)
                   .margin(0.001f));
}

TEST_CASE("Round tag layout keeps every pill inside the window", "[tags][round]")
{
    const auto geometry = layoutRoundTagMenu({ 10, 10 }, { 0, 0, 800, 800 },
                                             makeItems(8, "In"), makeItems(7, "Out"), testFont());
    const auto safe = juce::Rectangle<int>(0, 0, 800, 800).reduced(12).toFloat();
    for (const auto& pill : geometry.pills)
        REQUIRE(safe.contains(pill.bounds));
    REQUIRE(safe.contains(geometry.hub));
}

TEST_CASE("Round tag layout distributes short lists evenly", "[tags][round]")
{
    const auto geometry = layoutRoundTagMenu({ 400, 400 }, { 0, 0, 900, 900 },
                                             makeItems(3, "In"), makeItems(1, "Out"), testFont());
    REQUIRE(geometry.pills.size() == 4);
    REQUIRE(geometry.pills[1].angle == Approx(-juce::MathConstants<float>::halfPi
                                              + juce::MathConstants<float>::twoPi / 3.0f).margin(0.001f));
    // One outer pill sits opposite the first inner one, not on top of it.
    REQUIRE(geometry.pills[3].angle == Approx(juce::MathConstants<float>::halfPi).margin(0.001f));
}

TEST_CASE("Round tag nearest ignores the centre and far reach", "[tags][round]")
{
    const auto geometry = layoutRoundTagMenu({ 400, 400 }, { 0, 0, 900, 900 },
                                             makeItems(8, "In"), makeItems(8, "Out"), testFont());
    REQUIRE(roundTagNearest(geometry.pills, geometry.pills[0].centre) == 0);
    REQUIRE(roundTagNearest(geometry.pills, geometry.centre) == -1);
    REQUIRE(roundTagNearest(geometry.pills, { -500.0f, -500.0f }) == -1);
}

TEST_CASE("Round tag layout leaves room for hover growth at the editor edge", "[tags][round]")
{
    const auto geometry = layoutRoundTagMenu({ 0, 0 }, { 0, 0, 880, 580 },
                                             makeItems(8, "In"), makeItems(7, "Out"), testFont());
    const auto area = juce::Rectangle<float>(0.0f, 0.0f, 880.0f, 580.0f);
    for (const auto& pill : geometry.pills)
    {
        auto grown = pill.bounds.withSizeKeepingCentre(pill.bounds.getWidth() * 1.26f,
                                                       pill.bounds.getHeight() * 1.26f);
        grown.translate(std::cos(pill.angle) * 13.0f, std::sin(pill.angle) * 13.0f);
        REQUIRE(area.contains(grown));
    }
}

namespace
{
juce::MouseEvent mouseClick(RoundTagMenu& menu, juce::Point<float> position,
                            juce::ModifierKeys mods = {})
{
    const auto now = juce::Time::getCurrentTime();
    return juce::MouseEvent(juce::Desktop::getInstance().getMainMouseSource(), position, mods,
                            1.0f, 0, 0, 0, 0, &menu, &menu, now, position, now, 1, false);
}
}

TEST_CASE("Round tag menu applies one pick and closes", "[tags][round]")
{
    RoundTagMenu menu;
    menu.setAnimationDuration(0);
    int picks = 0;
    menu.onTagPicked = [&picks](int64_t) { ++picks; };
    const auto geometry = layoutRoundTagMenu({ 400, 400 }, { 0, 0, 900, 900 },
                                             makeItems(8, "In"), makeItems(7, "Out"), testFont());
    menu.open(geometry, "3 files", "TAGS");
    const auto target = geometry.pills[1].centre;
    menu.mouseDown(mouseClick(menu, target));
    menu.mouseDown(mouseClick(menu, target));
    REQUIRE(picks == 1);
    REQUIRE_FALSE(menu.isOpen());
}

TEST_CASE("Round tag menu dismisses on a right click instead of picking", "[tags][round]")
{
    RoundTagMenu menu;
    menu.setAnimationDuration(0);
    int picks = 0, dismissals = 0;
    menu.onTagPicked = [&picks](int64_t) { ++picks; };
    menu.onDismissed = [&dismissals] { ++dismissals; };
    const auto geometry = layoutRoundTagMenu({ 400, 400 }, { 0, 0, 900, 900 },
                                             makeItems(8, "In"), makeItems(7, "Out"), testFont());
    menu.open(geometry, "3 files", "TAGS");
    menu.mouseDown(mouseClick(menu, geometry.pills[1].centre,
                              juce::ModifierKeys::rightButtonModifier));
    REQUIRE(picks == 0);
    REQUIRE(dismissals == 1);
}

TEST_CASE("Round tag menu paints its frosted plate over a parent", "[tags][round]")
{
    // A fine pattern behind the ring stands in for table rows: a blurred plate must flatten it,
    // while the outer pills stay on a shaded surface instead of the bare interface.
    class Struck final : public juce::Component
    {
    public:
        void paint(juce::Graphics& g) override
        {
            g.fillAll(juce::Colours::black);
            g.setColour(juce::Colours::white);
            for (int y = 0; y < getHeight(); y += 4) g.fillRect(0, y, getWidth(), 1);
        }
    };
    Struck host;
    host.setSize(900, 900);
    RoundTagMenu menu;
    host.addAndMakeVisible(menu);
    menu.setBounds(host.getLocalBounds());
    menu.setAnimationDuration(0);
    const auto geometry = layoutRoundTagMenu({ 450, 450 }, { 0, 0, 900, 900 },
                                             makeItems(8, "In"), makeItems(7, "Out"), testFont());
    menu.open(geometry, "3 files", "TAGS");
    const auto image = host.createComponentSnapshot(host.getLocalBounds());
    REQUIRE(image.isValid());

    auto contrast = [&image](int x, int y)
    {
        int low = 255, high = 0;
        for (int i = 0; i < 20; ++i)
        {
            const auto value = (int) image.getPixelAt(x, y + i).getRed();
            low = juce::jmin(low, value);
            high = juce::jmax(high, value);
        }
        return high - low;
    };
    // Beside the hub, between the orbits: the plate has averaged the pattern away.
    REQUIRE(contrast(450, 530) < 40);
    // A corner well outside the plate keeps the pattern, only dimmed by the veil.
    REQUIRE(contrast(40, 840) > 150);
}

namespace
{
// Keeps the process-wide motion preference as the test found it.
struct MotionGuard
{
    MotionGuard() : previous(motion::reduced) { motion::apply(true); }
    ~MotionGuard() { motion::apply(previous); }
    bool previous;
};
}

TEST_CASE("Reduced motion opens in place without the blurred plate", "[tags][round]")
{
    class Struck final : public juce::Component
    {
    public:
        void paint(juce::Graphics& g) override
        {
            g.fillAll(juce::Colours::black);
            g.setColour(juce::Colours::white);
            for (int y = 0; y < getHeight(); y += 4) g.fillRect(0, y, getWidth(), 1);
        }
    };
    MotionGuard guard;
    Struck host;
    host.setSize(900, 900);
    RoundTagMenu menu;
    host.addAndMakeVisible(menu);
    menu.setBounds(host.getLocalBounds());
    // A duration is set on purpose: reduced motion must ignore it.
    menu.setAnimationDuration(400);
    const auto geometry = layoutRoundTagMenu({ 450, 450 }, { 0, 0, 900, 900 },
                                             makeItems(8, "In"), makeItems(7, "Out"), testFont());
    menu.open(geometry, "3 files", "TAGS");
    REQUIRE(menu.isOpen());
    const auto image = host.createComponentSnapshot(host.getLocalBounds());
    REQUIRE(image.isValid());
    auto contrast = [&image](int x, int y)
    {
        int low = 255, high = 0;
        for (int i = 0; i < 20; ++i)
        {
            const auto value = (int) image.getPixelAt(x, y + i).getRed();
            low = juce::jmin(low, value);
            high = juce::jmax(high, value);
        }
        return high - low;
    };
    // The pattern behind the ring is intact: there is no blur to average it away, only the
    // flat glass rings and the veil over it.
    REQUIRE(contrast(450, 530) > 120);
    // Picking still works, and closing does not wait for a transition.
    menu.mouseDown(mouseClick(menu, geometry.pills[1].centre));
    REQUIRE_FALSE(menu.isOpen());
}

TEST_CASE("Orbits step outward by the ring gap", "[tags][round]")
{
    std::vector<std::vector<RoundTagItem>> rings { makeItems(8, "In"), makeItems(7, "Mid"),
                                                   makeItems(8, "Far") };
    const auto geometry = layoutRoundTagMenu({ 450, 450 }, { 0, 0, 900, 900 }, rings, testFont());
    REQUIRE(geometry.rings == 3);
    for (const auto& pill : geometry.pills)
        REQUIRE(geometry.centre.getDistanceFrom(pill.centre)
                == Approx(geometry.radiusOf(pill.ring)).margin(0.5f));
    REQUIRE(geometry.radiusOf(0) == Approx(122.0f));
    REQUIRE(geometry.radiusOf(1) == Approx(200.0f));
    REQUIRE(geometry.radiusOf(2) == Approx(278.0f));
}

TEST_CASE("A further orbit appears only as the pointer travels outward", "[tags][round]")
{
    juce::Component host;
    host.setSize(900, 900);
    RoundTagMenu menu;
    host.addAndMakeVisible(menu);
    menu.setBounds(host.getLocalBounds());
    menu.setAnimationDuration(0);
    std::vector<std::vector<RoundTagItem>> rings { makeItems(8, "In"), makeItems(7, "Mid"),
                                                   makeItems(8, "Far") };
    const auto geometry = layoutRoundTagMenu({ 450, 450 }, { 0, 0, 900, 900 }, rings, testFont());
    int picks = 0;
    menu.onTagPicked = [&picks](int64_t) { ++picks; };
    // The farthest pill is on the third orbit, which is not on screen at rest.
    int farIndex = 0;
    for (size_t i = 0; i < geometry.pills.size(); ++i)
        if (geometry.pills[i].ring == 2) { farIndex = (int) i; break; }
    const auto far = geometry.pills[(size_t) farIndex].centre;

    menu.open(geometry, "3 files", "TAGS");
    REQUIRE(menu.ringOpacity(2) == Approx(0.0f));
    menu.mouseDown(mouseClick(menu, far));
    REQUIRE(picks == 0);   // an invisible orbit dismisses instead of picking

    menu.open(geometry, "3 files", "TAGS");
    menu.mouseMove(mouseClick(menu, { 450.0f, 450.0f + 205.0f }));
    // The reveal approaches its target exponentially and the timer's step is capped, so how long
    // it takes depends on how busy the runner is: wait for the state, not for a wall-clock time.
    const auto deadline = juce::Time::getMillisecondCounter() + 3000;
    while (menu.ringOpacity(2) <= 0.8f && juce::Time::getMillisecondCounter() < deadline)
        juce::MessageManager::getInstance()->runDispatchLoopUntil(20);
    REQUIRE(menu.ringOpacity(2) > 0.8f);
    menu.mouseDown(mouseClick(menu, far));
    REQUIRE(picks == 1);
}

TEST_CASE("Typing in the round tag menu narrows it to labels that start with the text",
          "[tags][round]")
{
    RoundTagMenu menu;
    menu.setSize(800, 800);
    std::vector<RoundTagItem> items;
    const char* names[] { "Kick", "Kick 909", "Snare", "Keys", "Pad" };
    for (int i = 0; i < 5; ++i)
    {
        RoundTagItem item;
        item.tagId = i + 1;
        item.label = names[i];
        item.colour = juce::Colours::orange;
        items.push_back(item);
    }
    menu.open(layoutRoundTagMenu({ 400, 400 }, menu.getLocalBounds(),
                                 std::vector<std::vector<RoundTagItem>> { items }, testFont()),
              "Tags", "5 tags");
    REQUIRE(menu.visibleTagIds().size() == 5);

    menu.setFilterText("ki");
    CHECK(menu.visibleTagIds().size() == 2); // Kick, Kick 909

    menu.setFilterText("kick 9");
    const auto matches = menu.visibleTagIds();
    REQUIRE(matches.size() == 1);
    CHECK(matches.front() == 2);

    int64_t picked = 0;
    menu.onTagPicked = [&picked](int64_t id) { picked = id; };
    CHECK(menu.keyPressed(juce::KeyPress(juce::KeyPress::returnKey)));
    CHECK(picked == 2);

    // Backspace edits the text, and clearing it restores the whole menu.
    menu.setFilterText("s");
    CHECK(menu.filterText() == "s");
    CHECK(menu.keyPressed(juce::KeyPress(juce::KeyPress::backspaceKey)));
    CHECK(menu.filterText().isEmpty());
    CHECK(menu.visibleTagIds().size() == 5);

    // A prefix with no tag empties the ring without closing the menu.
    menu.setFilterText("zz");
    CHECK(menu.visibleTagIds().empty());
    CHECK(menu.isOpen());
    CHECK(menu.keyPressed(juce::KeyPress(juce::KeyPress::escapeKey)));
    CHECK(menu.visibleTagIds().size() == 5);
    CHECK(menu.isOpen());
}
