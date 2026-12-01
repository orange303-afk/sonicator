#include "RoundTagMenu.h"
#include "ui/shell/AppFonts.h"
#include "ui/shell/Motion.h"
#include "ui/shell/Theme.h"
#include <algorithm>
#include <cmath>
#include <numeric>

namespace sonicator
{
namespace
{
constexpr float innerRadius = 122.0f;
constexpr float outerRadius = 200.0f;
constexpr float pillHeight = 26.0f;
constexpr float pillRadius = 13.0f;
constexpr float hubSize = 84.0f;
constexpr float edgeMargin = 12.0f;
constexpr float dotSize = 7.0f;
constexpr float dotInset = 10.0f;
constexpr float dotGap = 6.0f;
constexpr float textInset = 9.0f;
constexpr float checkRoom = 10.0f;
constexpr float nearestReach = 90.0f;
constexpr float maxGrowth = 0.26f;
constexpr float pushDistance = 13.0f;
constexpr double growthTimeConstant = 0.18;

const juce::String checkMark = juce::String::charToString((juce::juce_wchar) 0x2713);

float pillWidth(const RoundTagItem& item, const juce::Font& font)
{
    const auto text = item.label + (item.assigned ? " " + checkMark : juce::String());
    return dotInset + dotSize + dotGap
         + (float) juce::GlyphArrangement::getStringWidthInt(font, text) + textInset;
}

float distanceToRect(const juce::Rectangle<float>& r, juce::Point<float> p)
{
    const float dx = juce::jmax(juce::jmax(r.getX() - p.x, 0.0f), p.x - r.getRight());
    const float dy = juce::jmax(juce::jmax(r.getY() - p.y, 0.0f), p.y - r.getBottom());
    return std::sqrt(dx * dx + dy * dy);
}

float easeOutCubic(float t)
{
    const float inv = 1.0f - juce::jlimit(0.0f, 1.0f, t);
    return 1.0f - inv * inv * inv;
}

float smoothFalloff(float t)
{
    t = juce::jlimit(0.0f, 1.0f, t);
    return 1.0f - t * t * (3.0f - 2.0f * t);
}

// The plate under the ring: shaded solid out past the outermost pill, then a soft fade. The
// solid radius is derived from the pills themselves, so a long tag on the outer orbit still sits
// on the shade instead of running off it.
struct RoundTagPlate
{
    float solid = 0.0f;
    float fade = 0.0f;
    float end() const noexcept { return solid + fade; }
    float blend(float distance) const noexcept
    {
        return smoothFalloff((distance - solid * 0.94f) / fade);
    }
};

RoundTagPlate plateFor(const RoundTagGeometry& geometry, float reveal)
{
    float reach = 0.0f;
    for (const auto& pill : geometry.pills)
    {
        if ((float) pill.ring >= reveal) continue;
        const auto r = pill.bounds;
        const juce::Point<float> corners[] { { r.getX(), r.getY() }, { r.getRight(), r.getY() },
                                             { r.getX(), r.getBottom() },
                                             { r.getRight(), r.getBottom() } };
        for (const auto& corner : corners)
            reach = juce::jmax(reach, geometry.centre.getDistanceFrom(corner));
    }
    if (reach <= 0.0f) reach = geometry.baseRadius + 40.0f;
    RoundTagPlate plate;
    // Hover grows a pill and pushes it outward, so the shade covers that room too.
    plate.solid = reach * (1.0f + maxGrowth) + pushDistance + 10.0f;
    plate.fade = juce::jlimit(80.0f, 132.0f, plate.solid * 0.38f);
    return plate;
}

constexpr int blurDivisor = 6;
}

RoundTagGeometry layoutRoundTagMenu(juce::Point<int> anchor,
                                    juce::Rectangle<int> available,
                                    const std::vector<std::vector<RoundTagItem>>& rings,
                                    const juce::Font& font)
{
    RoundTagGeometry geometry;
    geometry.centre = anchor.toFloat();
    geometry.hub = juce::Rectangle<float>(hubSize, hubSize).withCentre(geometry.centre);
    geometry.rings = juce::jmax(1, (int) rings.size());
    geometry.baseRadius = innerRadius;
    geometry.ringGap = outerRadius - innerRadius;

    auto addRing = [&](const std::vector<RoundTagItem>& items, int ringIndex, float radius,
                       float start)
    {
        const int count = (int) items.size();
        if (count <= 0) return;
        const float step = juce::MathConstants<float>::twoPi / (float) count;
        for (int i = 0; i < count; ++i)
        {
            const float angle = start + step * (float) i;
            RoundTagPill pill;
            pill.item = items[(size_t) i];
            pill.angle = angle;
            pill.ring = ringIndex;
            pill.slot = i;
            pill.centre = geometry.centre
                + juce::Point<float> { std::cos(angle), std::sin(angle) } * radius;
            pill.bounds = juce::Rectangle<float>(pillWidth(pill.item, font), pillHeight)
                              .withCentre(pill.centre);
            geometry.pills.push_back(pill);
        }
    };
    for (int ring = 0; ring < geometry.rings; ++ring)
    {
        const auto& items = rings[(size_t) ring];
        if (items.empty()) continue;
        // The first orbit starts at the top; every later one is offset by half a slot so a pill
        // never sits directly behind one on the orbit inside it.
        const float start = ring == 0
            ? -juce::MathConstants<float>::halfPi
            : -juce::MathConstants<float>::halfPi
                + juce::MathConstants<float>::pi / (float) items.size();
        addRing(items, ring, geometry.radiusOf(ring), start);
    }

    // Only the orbits shown at rest decide where the ring sits: a fourth orbit that appears later
    // may spill past the window edge, but the menu must not jump to make room for it.
    auto united = geometry.hub;
    const int restingRings = juce::jmin(2, geometry.rings);
    for (const auto& pill : geometry.pills)
        if (pill.ring < restingRings) united = united.getUnion(pill.bounds);
    // Hover grows the pill and pushes it outward; reserve that room too, or an edge pill still
    // clips after the base rectangle has been clamped.
    float reserveX = 0.0f, reserveY = 0.0f;
    for (const auto& pill : geometry.pills)
    {
        if (pill.ring >= restingRings) continue;
        reserveX = juce::jmax(reserveX, pushDistance + maxGrowth * pill.bounds.getWidth() * 0.5f);
        reserveY = juce::jmax(reserveY, pushDistance + maxGrowth * pill.bounds.getHeight() * 0.5f);
    }
    const auto unitedGrown = united.expanded(reserveX, reserveY);
    const auto area = available.toFloat().reduced(edgeMargin);
    float dx = 0.0f, dy = 0.0f;
    if (unitedGrown.getWidth() <= area.getWidth())
    {
        if (unitedGrown.getX() < area.getX()) dx = area.getX() - unitedGrown.getX();
        if (unitedGrown.getRight() > area.getRight()) dx = area.getRight() - unitedGrown.getRight();
    }
    else
    {
        dx = area.getCentreX() - unitedGrown.getCentreX();
    }
    if (unitedGrown.getHeight() <= area.getHeight())
    {
        if (unitedGrown.getY() < area.getY()) dy = area.getY() - unitedGrown.getY();
        if (unitedGrown.getBottom() > area.getBottom()) dy = area.getBottom() - unitedGrown.getBottom();
    }
    else
    {
        dy = area.getCentreY() - unitedGrown.getCentreY();
    }
    if (dx != 0.0f || dy != 0.0f)
    {
        geometry.centre += { dx, dy };
        geometry.hub = geometry.hub.translated(dx, dy);
        for (auto& pill : geometry.pills)
        {
            pill.centre += { dx, dy };
            pill.bounds = pill.bounds.translated(dx, dy);
        }
    }
    return geometry;
}

RoundTagGeometry layoutRoundTagMenu(juce::Point<int> anchor,
                                    juce::Rectangle<int> available,
                                    const std::vector<RoundTagItem>& inner,
                                    const std::vector<RoundTagItem>& outer,
                                    const juce::Font& font)
{
    std::vector<std::vector<RoundTagItem>> rings { inner };
    if (! outer.empty()) rings.push_back(outer);
    return layoutRoundTagMenu(anchor, available, rings, font);
}

int roundTagNearest(const std::vector<RoundTagPill>& pills, juce::Point<float> mouse, float reach){
    int best = -1;
    float bestDistance = reach;
    for (size_t i = 0; i < pills.size(); ++i)
    {
        const float d = distanceToRect(pills[i].bounds, mouse);
        if (d <= bestDistance)
        {
            bestDistance = d;
            best = (int) i;
        }
    }
    return best;
}

RoundTagMenu::RoundTagMenu()
{
    setOpaque(false);
    setInterceptsMouseClicks(true, true);
    setWantsKeyboardFocus(true);
    setVisible(false);
}

RoundTagMenu::~RoundTagMenu() = default;

void RoundTagMenu::open(RoundTagGeometry nextGeometry, juce::String centreTitle,
                        juce::String centreCaption)
{
    geometry = std::move(nextGeometry);
    title = std::move(centreTitle);
    caption = std::move(centreCaption);
    openedGeometry = geometry;
    openedTitle = title;
    openedCaption = caption;
    allItems.clear();
    for (const auto& pill : geometry.pills)
    {
        const bool seen = std::any_of(allItems.begin(), allItems.end(),
            [&pill](const RoundTagItem& item)
            { return item.tagId == pill.item.tagId && item.action == pill.item.action; });
        if (! seen) allItems.push_back(pill.item);
    }
    query.clear();
    growth.assign(geometry.pills.size(), 0.0f);
    target.assign(geometry.pills.size(), 0.0f);
    mouse = { -1.0e6f, -1.0e6f };
    previousFocus = juce::Component::getCurrentlyFocusedComponent();
    openFlag = true;
    closing = false;
    openProgress = motion::reduced || animationMs <= 0 ? 1.0f : 0.0f;
    openStarted = juce::Time::getMillisecondCounterHiRes();
    lastTick = 0.0;
    reveal = (float) juce::jmin(2, juce::jmax(1, geometry.rings));
    // Reduced motion has no blur to snapshot and nothing to animate, so neither runs.
    if (! motion::reduced) captureBackdrop();
    setVisible(true);
    toFront(false);
    if (isShowing()) grabKeyboardFocus();
    if (! motion::reduced) startTimerHz(60);
    repaint();
}

void RoundTagMenu::close()
{
    if (! openFlag) return;
    if (motion::reduced || animationMs <= 0)
    {
        hideNow();
        return;
    }
    closing = true;
    closeStarted = juce::Time::getMillisecondCounterHiRes();
    startTimerHz(60);
}

void RoundTagMenu::dismiss()
{
    if (! openFlag) return;
    close();
    if (onDismissed) onDismissed();
}

void RoundTagMenu::hideNow()
{
    openFlag = false;
    closing = false;
    openProgress = 0.0f;
    stopTimer();
    setVisible(false);
    // The plates are only valid for the geometry they were taken for; the next open takes new ones.
    plates.clear();
    plateArea = {};
    // Keyboard focus goes back where it came from, so tagging then arrowing to the next row works.
    if (auto* previous = previousFocus.getComponent())
        if (previous->isShowing()) previous->grabKeyboardFocus();
    previousFocus = nullptr;
}

void RoundTagMenu::setFilterText(const juce::String& text)
{
    if (! openFlag) return;
    if (text == query) return;
    query = text;
    applyFilter();
}

std::vector<int64_t> RoundTagMenu::visibleTagIds() const
{
    std::vector<int64_t> ids;
    ids.reserve(geometry.pills.size());
    for (const auto& pill : geometry.pills)
        if (! pill.item.action) ids.push_back(pill.item.tagId);
    return ids;
}

void RoundTagMenu::applyFilter()
{
    if (query.isEmpty())
    {
        geometry = openedGeometry;
        title = openedTitle;
        caption = openedCaption;
        reveal = (float) juce::jmin(2, juce::jmax(1, geometry.rings));
        plates.clear();
        if (! motion::reduced) captureBackdrop();
    }
    else
    {
        std::vector<RoundTagItem> matches;
        for (const auto& item : allItems)
            if (! item.action && item.label.startsWithIgnoreCase(query))
                matches.push_back(item);
        // The pointer is where the user is looking; the ring gathers around it. Typing often comes
        // before any mouse move over the overlay, so the real pointer is asked for as well; the
        // original anchor is the last resort.
        const auto bounds = getLocalBounds();
        auto anchor = openedGeometry.centre;
        if (bounds.toFloat().contains(mouse)) anchor = mouse;
        else
        {
            const auto pointer = getLocalPoint(nullptr, juce::Desktop::getMousePosition()).toFloat();
            if (bounds.toFloat().contains(pointer)) anchor = pointer;
        }
        geometry = layoutRoundTagMenu(anchor.roundToInt(), bounds,
                                      std::vector<std::vector<RoundTagItem>> { matches },
                                      fonts::font(10.5f, fonts::Weight::medium));
        title = query;
        caption = matches.empty()
            ? juce::String("no tag")
            : juce::String((int) matches.size()) + (matches.size() == 1 ? " tag" : " tags");
        // A plate is a snapshot of the window under the ring; the ring moves with every keystroke,
        // so the flat shade carries the contrast while filtering instead of re-blurring each time.
        plates.clear();
        reveal = 1.0f;
    }
    growth.assign(geometry.pills.size(), 0.0f);
    target.assign(geometry.pills.size(), 0.0f);
    openProgress = 1.0f;
    lastTick = 0.0;
    if (! motion::reduced) startTimerHz(60);
    updateTargets();
    repaint();
}

void RoundTagMenu::pick(int index)
{
    if (index < 0 || index >= (int) geometry.pills.size()) return;
    const auto item = geometry.pills[(size_t) index].item;
    close();
    if (item.action)
    {
        if (onAllTagsPicked) onAllTagsPicked();
    }
    else if (onTagPicked)
    {
        onTagPicked(item.tagId);
    }
}

void RoundTagMenu::captureBackdrop()
{
    plates.clear();
    plateArea = {};
    auto* parent = getParentComponent();
    if (parent == nullptr) return;
    const int lastRing = juce::jmax(1, geometry.rings);
    const int firstRing = juce::jmin(2, lastRing);
    const auto biggest = plateFor(geometry, (float) lastRing);
    const float radius = biggest.end() + 8.0f;
    auto area = juce::Rectangle<float>(radius * 2.0f, radius * 2.0f)
                    .withCentre(geometry.centre)
                    .getIntersection(getLocalBounds().toFloat());
    if (area.getWidth() < 16.0f || area.getHeight() < 16.0f) return;

    // The snapshot must not contain the menu itself, so it is hidden for the one call. Nothing
    // paints between these lines, so the window never flickers.
    const bool wasVisible = isVisible();
    setVisible(false);
    auto shot = parent->createComponentSnapshot(
        area.translated((float) getX(), (float) getY()).getSmallestIntegerContainer(),
        false, 1.0f);
    setVisible(wasVisible);
    if (! shot.isValid()) return;

    // Downscale by true block averaging: JUCE's image scaler point-samples a big reduction, so a
    // stripe pattern would survive it. Averaging each source block here is the blur itself.
    const int smallWidth = juce::jmax(1, shot.getWidth() / blurDivisor);
    const int smallHeight = juce::jmax(1, shot.getHeight() / blurDivisor);
    juce::Image small(juce::Image::ARGB, smallWidth, smallHeight, true);
    // The plate is a glass surface of its own, not a darker copy of what is under it: a tint
    // toward the background disappears on the tag map, whose canvas is exactly that colour.
    const juce::Colour glass = theme::isDark ? theme::raised : theme::selection;
    const float glassWeight = 0.55f;
    const float glassRed = glass.getFloatRed();
    const float glassGreen = glass.getFloatGreen();
    const float glassBlue = glass.getFloatBlue();
    const float tint[] { glassBlue, glassGreen, glassRed }; // image bytes are B, G, R, A
    {
        juce::Image::BitmapData source(shot, juce::Image::BitmapData::readOnly);
        juce::Image::BitmapData target(small, juce::Image::BitmapData::readWrite);
        for (int y = 0; y < smallHeight; ++y)
        {
            const int sourceY0 = y * shot.getHeight() / smallHeight;
            const int sourceY1 = juce::jmax(sourceY0 + 1,
                                            (y + 1) * shot.getHeight() / smallHeight);
            for (int x = 0; x < smallWidth; ++x)
            {
                const int sourceX0 = x * shot.getWidth() / smallWidth;
                const int sourceX1 = juce::jmax(sourceX0 + 1,
                                                (x + 1) * shot.getWidth() / smallWidth);
                float sum[4] { 0.0f, 0.0f, 0.0f, 0.0f };
                int samples = 0;
                for (int sy = juce::jmin(sourceY0, shot.getHeight() - 1);
                     sy < juce::jmin(sourceY1, shot.getHeight()); ++sy)
                    for (int sx = juce::jmin(sourceX0, shot.getWidth() - 1);
                         sx < juce::jmin(sourceX1, shot.getWidth()); ++sx)
                    {
                        const auto* pixel = source.getPixelPointer(sx, sy);
                        for (int channel = 0; channel < 4; ++channel)
                            sum[channel] += (float) pixel[channel];
                        ++samples;
                    }
                if (samples <= 0) samples = 1;
                auto* pixel = target.getPixelPointer(x, y);
                const float alpha = sum[3] / (255.0f * (float) samples);
                for (int channel = 0; channel < 3; ++channel)
                {
                    const float value = sum[channel] / (255.0f * (float) samples);
                    const float tinted = value * (1.0f - glassWeight)
                        + tint[channel] * alpha * glassWeight;
                    pixel[channel] = (juce::uint8) juce::jlimit(
                        0, 255, juce::roundToInt(tinted * 255.0f));
                }
                pixel[3] = 255;
            }
        }
    }

    // One plate per orbit count, all over the same area. Growing the shading with the revealed
    // orbits is then a cross-fade between two images: scaling a single plate would drag the edge
    // that the window clipped back into view.
    const auto plateSize = juce::Rectangle<int>(juce::jmax(1, (int) area.getWidth()),
                                                juce::jmax(1, (int) area.getHeight()));
    for (int rings = firstRing; rings <= lastRing; ++rings)
    {
        const auto plate = plateFor(geometry, (float) rings);
        juce::Image masked = small.createCopy();
        {
            juce::Image::BitmapData pixels(masked, juce::Image::BitmapData::readWrite);
            for (int y = 0; y < smallHeight; ++y)
            {
                const float localY = area.getY()
                    + ((float) y + 0.5f) * area.getHeight() / (float) smallHeight;
                for (int x = 0; x < smallWidth; ++x)
                {
                    const float localX = area.getX()
                        + ((float) x + 0.5f) * area.getWidth() / (float) smallWidth;
                    const float mask = plate.blend(
                        geometry.centre.getDistanceFrom({ localX, localY }));
                    if (mask <= 0.0f)
                    {
                        pixels.setPixelColour(x, y, juce::Colours::transparentBlack);
                        continue;
                    }
                    if (mask >= 1.0f) continue;
                    // Premultiplied bytes: scaling every channel with the mask keeps the colour
                    // and the edge consistent.
                    auto* pixel = pixels.getPixelPointer(x, y);
                    for (int channel = 0; channel < 4; ++channel)
                        pixel[channel] = (juce::uint8) juce::jlimit(
                            0, 255, juce::roundToInt((float) pixel[channel] * mask));
                }
            }
        }
        juce::Image full(juce::Image::ARGB, plateSize.getWidth(), plateSize.getHeight(), true);
        {
            juce::Graphics fullGraphics(full);
            fullGraphics.setImageResamplingQuality(juce::Graphics::mediumResamplingQuality);
            fullGraphics.drawImage(masked, full.getBounds().toFloat());
        }
        plates.emplace_back(rings, std::move(full));
    }
    plateArea = area;
}

juce::Rectangle<float> RoundTagMenu::renderedBounds(int index) const
{
    const auto& pill = geometry.pills[(size_t) index];
    const float k = juce::jlimit(0.0f, 1.0f, growth[(size_t) index] / maxGrowth);
    const float push = pushDistance * k;
    auto r = pill.bounds.withCentre(
        pill.bounds.getCentre()
        + juce::Point<float> { std::cos(pill.angle), std::sin(pill.angle) } * push);
    const float scale = 1.0f + growth[(size_t) index];
    return r.withSizeKeepingCentre(r.getWidth() * scale, r.getHeight() * scale);
}

void RoundTagMenu::updateTargets()
{
    for (size_t i = 0; i < geometry.pills.size(); ++i)
    {
        const auto& pill = geometry.pills[i];
        // Reduced motion keeps every pill at rest: a hover still picks, it just does not grow.
        // A pill on an orbit that has not been revealed neither grows nor takes the hit test.
        if (motion::reduced || ringOpacity(pill.ring) < 0.35f)
        {
            target[i] = 0.0f;
            continue;
        }
        const float distance = distanceToRect(pill.bounds, mouse);
        const float t = juce::jlimit(0.0f, 1.0f, 1.0f - distance / nearestReach);
        target[i] = (t * t * (3.0f - 2.0f * t)) * maxGrowth;
    }
}

float RoundTagMenu::ringOpacity(int ring) const noexcept
{
    return juce::jlimit(0.0f, 1.0f, reveal - (float) ring);
}

float RoundTagMenu::revealTarget() const
{
    const float maxRings = (float) juce::jmax(1, geometry.rings);
    const float resting = juce::jmin(2.0f, maxRings);
    if (maxRings <= resting) return maxRings;
    if (! getLocalBounds().toFloat().contains(mouse)) return resting;
    const float step = juce::jmax(1.0f, geometry.ringGap);
    // Orbit k is complete under the pointer when it sits on orbit k-1: the next ring arrives as
    // the pointer travels toward the outermost one on show, so pills never appear under a pointer
    // that has not asked for them.
    const float distance = geometry.centre.getDistanceFrom(mouse);
    return juce::jlimit(resting, maxRings,
                        resting + (distance - geometry.baseRadius) / step);
}

void RoundTagMenu::timerCallback()
{
    const double now = juce::Time::getMillisecondCounterHiRes();
    const double dt = lastTick > 0.0
        ? juce::jlimit(0.001, 0.05, (now - lastTick) / 1000.0) : 0.016;
    lastTick = now;

    if (closing)
    {
        openProgress = (float) juce::jlimit(0.0, 1.0,
            1.0 - (now - closeStarted) / 90.0);
        if (openProgress <= 0.0f)
        {
            hideNow();
        }
    }
    else if (openProgress < 1.0f)
    {
        openProgress = animationMs <= 0 ? 1.0f
            : (float) juce::jlimit(0.0, 1.0, (now - openStarted) / (double) animationMs);
    }

    const float alpha = 1.0f - std::exp((float) (-dt / growthTimeConstant));
    const float wanted = revealTarget();
    reveal = motion::reduced ? wanted : reveal + (wanted - reveal) * alpha;
    updateTargets();
    for (size_t i = 0; i < growth.size(); ++i)
        growth[i] += (target[i] - growth[i]) * alpha;
    repaint();
}

void RoundTagMenu::paint(juce::Graphics& g)
{
    // A filtered menu can have no matching pill; the hub still shows the typed text and the veil
    // still dims the window, so the user sees why nothing is listed.
    if (openProgress <= 0.0f) return;
    const float visual = juce::jlimit(0.0f, 1.0f, openProgress);
    const float eased = easeOutCubic(visual);
    const int lastRing = juce::jmax(1, geometry.rings);
    const int firstRing = juce::jmin(2, lastRing);
    // The shading follows the orbits: the plate for the orbits on screen, cross-faded into the
    // next one, so the zone grows as the pointer travels outward.
    const float shown = juce::jlimit((float) firstRing, (float) lastRing, reveal);
    const int shownRings = juce::jlimit(firstRing, lastRing, (int) std::floor(shown));
    const float nextPlate = juce::jlimit(0.0f, 1.0f, shown - (float) shownRings);
    const auto plate = plateFor(geometry, shown);
    const auto transform = juce::AffineTransform::translation(-geometry.centre.x, -geometry.centre.y)
                               .scaled(0.86f + 0.14f * eased)
                               .translated(geometry.centre.x, geometry.centre.y);

    auto plateForRings = [this](int rings) -> const juce::Image*
    {
        for (const auto& entry : plates)
            if (entry.first == rings) return &entry.second;
        return nullptr;
    };

    {
        juce::Graphics::ScopedSaveState saved(g);
        g.setOpacity(eased);
        g.addTransform(transform);

        // Frosted glass: the blurred window sits under the ring and fades out before the plate
        // ends, so the outer pills never sit on bare interface and the plate has no visible edge.
        if (const auto* current = plateForRings(shownRings))
        {
            g.drawImageAt(*current, juce::roundToInt(plateArea.getX()),
                          juce::roundToInt(plateArea.getY()));
            if (nextPlate > 0.001f && shownRings < lastRing)
                if (const auto* next = plateForRings(shownRings + 1))
                {
                    g.setOpacity(eased * nextPlate);
                    g.drawImageAt(*next, juce::roundToInt(plateArea.getX()),
                                  juce::roundToInt(plateArea.getY()));
                    g.setOpacity(eased);
                }
        }
        else
        {
            // No snapshot, or reduced motion: flat rings of the same glass instead of a blur.
            const auto glass = theme::isDark ? theme::raised : theme::selection;
            for (int ring = 6; ring >= 1; --ring)
            {
                const float radius = plate.solid * (0.34f + 0.11f * (float) ring) + plate.fade * 0.35f;
                g.setColour(glass.withAlpha(theme::isDark ? 0.055f : 0.05f));
                g.fillEllipse(juce::Rectangle<float>(radius * 2.0f, radius * 2.0f)
                                  .withCentre(geometry.centre));
            }
        }
    }

    {
        // The veil covers the whole window for the entire appearance, so it must not share the
        // ring's scale: inside the transform it would leave a band at the window edges. It comes
        // after the plate, because a fill across the whole clip leaves JUCE's software renderer
        // nothing to composite the following image into. Black rather than the window colour, so
        // the tag map - whose canvas is that exact colour - dims as well.
        juce::Graphics::ScopedSaveState saved(g);
        g.setColour(juce::Colours::black.withAlpha(
            (theme::isDark ? 0.16f : 0.10f) * eased));
        g.fillRect(getLocalBounds().toFloat());
    }

    g.beginTransparencyLayer(eased);
    g.addTransform(transform);

    std::vector<int> order((size_t) geometry.pills.size());
    std::iota(order.begin(), order.end(), 0);
    std::sort(order.begin(), order.end(),
              [this](int a, int b) { return growth[(size_t) a] < growth[(size_t) b]; });

    auto drawPill = [this, &g](int index)
    {
        const auto& pill = geometry.pills[(size_t) index];
        const float k = juce::jlimit(0.0f, 1.0f, growth[(size_t) index] / maxGrowth);
        const auto r = renderedBounds(index);
        const float scale = 1.0f + growth[(size_t) index];

        g.setColour(theme::panel.brighter(0.10f * k));
        g.fillRoundedRectangle(r, pillRadius * scale);

        const auto border = pill.item.action
            ? theme::muted.withAlpha(0.35f + 0.45f * k)
            : pill.item.colour.withAlpha(0.45f + 0.50f * k);
        juce::Path outline;
        outline.addRoundedRectangle(r, pillRadius * scale);
        if (pill.item.action)
        {
            juce::Path dashed;
            const float pattern[] = { 4.0f, 3.0f };
            juce::PathStrokeType(1.0f).createDashedStroke(dashed, outline, pattern, 2);
            g.setColour(border);
            g.fillPath(dashed);
        }
        else
        {
            g.setColour(border);
            g.strokePath(outline, juce::PathStrokeType(1.0f));
        }

        const float dotRadius = (dotSize * 0.5f) * scale;
        const float dotX = r.getX() + (dotInset * scale) + dotRadius;
        g.setColour(pill.item.action ? theme::muted
                                     : pill.item.colour.brighter(0.15f));
        g.fillEllipse(dotX - dotRadius, r.getCentreY() - dotRadius,
                      dotRadius * 2.0f, dotRadius * 2.0f);

        g.setColour(pill.item.action ? theme::muted : theme::text);
        g.setFont(fonts::font(10.5f * scale, fonts::Weight::medium));
        const auto label = pill.item.label
            + (pill.item.assigned && ! pill.item.action ? " " + checkMark : juce::String());
        auto textArea = r;
        textArea.removeFromLeft((dotInset + dotSize + dotGap) * scale);
        textArea.removeFromRight(4.0f * scale);
        g.drawText(label, textArea, juce::Justification::centredLeft, false);
    };

    // Each orbit fades as a whole, so an arriving ring is drawn in its own layer: setOpacity only
    // changes the fill type that is current at the time, and every setColour after it would reset
    // the fade.
    for (int ring = 0; ring < geometry.rings; ++ring)
    {
        const float ringAlpha = ringOpacity(ring);
        if (ringAlpha <= 0.001f) continue;
        g.beginTransparencyLayer(ringAlpha);
        for (const int index : order)
            if (geometry.pills[(size_t) index].ring == ring) drawPill(index);
        g.endTransparencyLayer();
    }

    g.setColour(theme::panel.withAlpha(0.94f));
    g.fillEllipse(geometry.hub);
    g.setColour(theme::line);
    g.drawEllipse(geometry.hub, 1.0f);
    auto titleArea = geometry.hub.withSizeKeepingCentre(geometry.hub.getWidth(), 18.0f)
                                        .translated(0.0f, -8.0f);
    auto captionArea = geometry.hub.withSizeKeepingCentre(geometry.hub.getWidth(), 12.0f)
                                          .translated(0.0f, 9.0f);
    g.setColour(theme::text);
    g.setFont(fonts::font(12.5f, fonts::Weight::semiBold));
    g.drawText(title, titleArea, juce::Justification::centred, false);
    g.setColour(theme::muted);
    g.setFont(fonts::font(8.5f).withExtraKerningFactor(0.12f));
    g.drawText(caption, captionArea, juce::Justification::centred, false);

    g.endTransparencyLayer();
}

void RoundTagMenu::mouseMove(const juce::MouseEvent& event)
{
    mouse = event.position;
}

void RoundTagMenu::mouseDown(const juce::MouseEvent& event)
{
    if (! openFlag || closing) return;
    if (event.mods.isPopupMenu())
    {
        dismiss();
        return;
    }
    // Paint draws the most grown pill last, so the hit test must use the same order.
    std::vector<int> order((size_t) geometry.pills.size());
    std::iota(order.begin(), order.end(), 0);
    std::sort(order.begin(), order.end(),
              [this](int a, int b) { return growth[(size_t) a] < growth[(size_t) b]; });
    int picked = -1;
    for (const int index : order)
    {
        if (ringOpacity(geometry.pills[(size_t) index].ring) < 0.4f) continue;
        if (renderedBounds(index).contains(event.position)) picked = index;
    }
    if (picked < 0)
    {
        dismiss();
        return;
    }
    pick(picked);
}

bool RoundTagMenu::keyPressed(const juce::KeyPress& key)
{
    if (key == juce::KeyPress(juce::KeyPress::escapeKey))
    {
        // The first Escape takes the typed text back; a second one leaves the menu.
        if (query.isNotEmpty()) setFilterText({});
        else dismiss();
        return true;
    }
    if (key == juce::KeyPress(juce::KeyPress::backspaceKey))
    {
        if (query.isEmpty()) return false;
        setFilterText(query.dropLastCharacters(1));
        return true;
    }
    if (key == juce::KeyPress(juce::KeyPress::returnKey))
    {
        if (geometry.pills.empty()) return true;
        // The pill under the pointer when there is one, otherwise the first match: with a filtered
        // ring that is the pill at the right of the pointer.
        int index = -1;
        for (int i = 0; i < (int) geometry.pills.size(); ++i)
            if (renderedBounds(i).contains(mouse)) { index = i; break; }
        pick(index < 0 ? 0 : index);
        return true;
    }
    const auto modifiers = key.getModifiers();
    if (modifiers.isCommandDown() || modifiers.isCtrlDown() || modifiers.isAltDown()) return false;
    const auto character = key.getTextCharacter();
    if (character >= 32 && character != 127)
    {
        setFilterText(query + juce::String::charToString(character));
        return true;
    }
    return false;
}
} // namespace sonicator
