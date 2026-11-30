#include "KeyBpmBlock.h"
#include "ui/shell/Theme.h"

namespace sonicator
{
namespace
{
// The correction chips ride the large value line, so they stay shorter than any other control.
constexpr int chipHeight = 22;
constexpr int chipGap = 4;
constexpr int valueGap = 8;
constexpr int tapGap = 6;

// Smart metadata marks "nothing to say yet" with the same markers as the table.
bool isKnownValue(const juce::String& text)
{
    return text.isNotEmpty() && text != "--" && text != "?" && text != "??"
        && text != "n/a" && text != "-";
}
} // namespace

KeyBpmBlock::KeyBpmBlock()
{
    setComponentID("analysisKeyBpm");
    doubleBpm.setComponentID("analysisBpmDouble");
    halveBpm.setComponentID("analysisBpmHalve");
    tapButton.setComponentID("analysisBpmTap");
    doubleBpm.setTooltip("Double the tempo and store it as the manual BPM");
    halveBpm.setTooltip("Halve the tempo and store it as the manual BPM");
    tapButton.setTooltip("Tap the tempo: click in time with the track");
    doubleBpm.onClick = [this] { if (onScaleBpm) onScaleBpm(2.0); };
    halveBpm.onClick = [this] { if (onScaleBpm) onScaleBpm(0.5); };
    tapButton.onClick = [this] { tap(); };
    // The labels are short; the chips keep their pill but not their ordinary side padding.
    studio::setCompactChip(doubleBpm, true);
    studio::setCompactChip(halveBpm, true);
    studio::setCompactChip(tapButton, true);
    // The inline tempo field only exists while a double-click is being edited.
    bpmEditor.setComponentID("analysisBpmEditor");
    bpmEditor.setFont(studio::heroValueFont());
    bpmEditor.setJustification(juce::Justification::centredLeft);
    bpmEditor.setInputRestrictions(7, "0123456789.,");
    bpmEditor.setIndents(6, 4);
    bpmEditor.setColour(juce::TextEditor::textColourId, theme::text);
    bpmEditor.onReturnKey = [this] { commitBpmEdit(); };
    bpmEditor.onEscapeKey = [this] { cancelBpmEdit(); };
    // Clicking away cancels: the field belongs to the tempo that is showing, and a click that
    // moves the selection must never carry the typed number over to another sample.
    bpmEditor.onFocusLost = [this] { cancelBpmEdit(); };
    addChildComponent(doubleBpm);
    addChildComponent(halveBpm);
    addChildComponent(tapButton);
    addChildComponent(bpmEditor);
}

void KeyBpmBlock::setValues(const juce::String& key, const juce::String& bpm,
                            bool canDouble, bool canHalve)
{
    keyValue = key;
    bpmValue = bpm;
    // A selected file always has a hero: a key or a tempo when it has one, "--" and "n/a" when it
    // does not, so the tempo field is always there to type into. Only "nothing selected" clears it,
    // and that passes both values empty.
    const auto knownBpm = isKnownValue(bpmValue);
    const auto show = keyValue.isNotEmpty() || bpmValue.isNotEmpty();
    setVisible(show);
    // The corrections belong to a tempo: without one there is nothing to correct. Tapping is the
    // exception, since it is how a file without a measured tempo gains one. The correction chips
    // also step aside while the inline field is open, so it can use the whole tempo column.
    doubleBpm.setVisible(knownBpm && ! editingBpm);
    halveBpm.setVisible(knownBpm && ! editingBpm);
    tapButton.setVisible(show);
    doubleBpm.setEnabled(canDouble);
    halveBpm.setEnabled(canHalve);
    if (! show)   // nothing left to correct or tap
    {
        stopTimer();
        tapping = false;
        frozenTapX = -1;
        frozenTapWidth = 0;
        tapButton.setToggleState(false, juce::dontSendNotification);
        cancelBpmEdit();
    }
    setTitle("Key " + (keyValue.isEmpty() ? juce::String("unknown") : keyValue)
             + ", BPM " + (bpmValue.isEmpty() ? juce::String("unknown") : bpmValue));
    resized();   // the chips follow the width of the number
    repaint();
}

int KeyBpmBlock::preferredHeight()
{
    return juce::roundToInt(studio::heroValueFont().getHeight()) + 2
         + juce::roundToInt(studio::captionFont().getHeight()) + tapGap + chipHeight;
}

void KeyBpmBlock::resized()
{
    auto chipWidth = [](const juce::String& text)
    {
        // Matches the compact chip's 6 px side padding, so a two-character label stays legible.
        return juce::jmax(22, juce::GlyphArrangement::getStringWidthInt(studio::controlFont(), text) + 12);
    };
    int wide = chipWidth(doubleBpm.getButtonText());
    int narrow = chipWidth(halveBpm.getButtonText());
    // The two corrections never leave the tempo's column, so a narrow Analysis panel squeezes
    // them instead of pushing one over the number or off the block.
    const int cellX = getWidth() / 2;
    const int available = juce::jmax(12, getWidth() - cellX - valueGap);
    if (wide + chipGap + narrow > available)
        wide = narrow = juce::jmax(12, (available - chipGap) / 2);

    const int heroHeight = juce::roundToInt(studio::heroValueFont().getHeight());
    const int top = juce::jmax(0, (heroHeight - chipHeight) / 2);
    const int numberWidth = juce::GlyphArrangement::getStringWidthInt(studio::heroValueFont(), bpmValue);
    int x = cellX + numberWidth + valueGap;
    x = juce::jmin(x, juce::jmax(cellX + valueGap, getWidth() - (wide + chipGap + narrow)));
    doubleBpm.setBounds(x, top, wide, chipHeight);
    halveBpm.setBounds(doubleBpm.getRight() + chipGap, top, narrow, chipHeight);
    if (editingBpm)
    {
        auto area = bpmValueArea();
        bpmEditor.setBounds(area.withWidth(juce::jmin(area.getWidth(), 110)));
    }

    // The tap button sits under the pair, aligned with it, and spans the whole pair rather than
    // only one chip so the click target does not drift between the two.
    const int tapY = heroHeight + 2 + juce::roundToInt(studio::captionFont().getHeight()) + tapGap;
    if (tapping && frozenTapWidth > 0)
    {
        tapButton.setBounds(frozenTapX, tapY, frozenTapWidth, chipHeight);
        return;
    }
    const int tapWidth = juce::jmax(wide + chipGap + narrow,
                                    chipWidth(tapButton.getButtonText()));
    const int startX = doubleBpm.isVisible() ? doubleBpm.getX() : cellX + valueGap;
    const int tapX = juce::jmax(0, juce::jmin(startX, getWidth() - tapWidth));
    tapButton.setBounds(tapX, tapY, tapWidth, chipHeight);
}

juce::Rectangle<int> KeyBpmBlock::bpmValueArea() const
{
    const int half = getWidth() / 2;
    const int valueHeight = juce::roundToInt(studio::heroValueFont().getHeight());
    auto area = juce::Rectangle<int>(half, 0, getWidth() - half, valueHeight);
    // While the inline field is open the chips are hidden and the field takes their space.
    if (! editingBpm && doubleBpm.isVisible())
        area.setRight(juce::jmax(area.getX() + 1, doubleBpm.getX() - valueGap));
    return area;
}

void KeyBpmBlock::editBpm()
{
    if (! isVisible() || editingBpm) return;
    editingBpm = true;
    doubleBpm.setVisible(false);
    halveBpm.setVisible(false);
    bpmEditor.setText(isKnownValue(bpmValue) ? bpmValue : juce::String(), false);
    auto area = bpmValueArea();
    bpmEditor.setBounds(area.withWidth(juce::jmin(area.getWidth(), 130)));
    bpmEditor.setVisible(true);
    bpmEditor.toFront(false);
    bpmEditor.grabKeyboardFocus();
    bpmEditor.selectAll();
}

void KeyBpmBlock::commitBpmEdit()
{
    if (! editingBpm) return;
    editingBpm = false;
    bpmEditor.setVisible(false);
    const auto knownBpm = isKnownValue(bpmValue);
    doubleBpm.setVisible(knownBpm);
    halveBpm.setVisible(knownBpm);
    auto text = bpmEditor.getText().trim().replaceCharacter(',', '.');
    // One number, one separator: "1.2.3" is a typo, not a tempo. A value outside the manual range
    // is dropped rather than clamped, so the number never changes to something nobody typed.
    const bool shaped = text.isNotEmpty() && text != "."
        && text.containsOnly("0123456789.")
        && text.indexOfChar('.') == text.lastIndexOfChar('.');
    const double value = text.getDoubleValue();
    if (shaped && value >= manualBpmMin && value <= manualBpmMax && onSetBpm)
        onSetBpm(value);
    resized();   // the chips return to the width of the number
    repaint();
}

void KeyBpmBlock::cancelBpmEdit()
{
    if (! editingBpm) return;
    editingBpm = false;
    bpmEditor.setVisible(false);
    const auto knownBpm = isKnownValue(bpmValue);
    doubleBpm.setVisible(knownBpm);
    halveBpm.setVisible(knownBpm);
    resized();
    repaint();
}

void KeyBpmBlock::mouseDoubleClick(const juce::MouseEvent& event)
{
    // The number is the field: a double-click there types an exact tempo.
    if (bpmValueArea().contains(event.getPosition())) editBpm();
}

void KeyBpmBlock::tap()
{
    const auto now = (int64_t) juce::Time::getMillisecondCounterHiRes();
    if (! tapping)
    {
        taps.reset();
        tapping = true;
        frozenTapX = tapButton.getX();
        frozenTapWidth = tapButton.getWidth();
        // The chip stays lit for the whole sequence, so the taps read as one gesture.
        tapButton.setToggleState(true, juce::dontSendNotification);
    }
    lastTapMs = now;
    startTimer((int) TapTempo::resetAfterMs);
    taps.tap(now);
    if (taps.hasValue() && onTapTempo) onTapTempo(taps.bpm());
}

void KeyBpmBlock::timerCallback()
{
    stopTimer();
    if (! tapping) return;
    tapping = false;
    frozenTapX = -1;
    frozenTapWidth = 0;
    tapButton.setToggleState(false, juce::dontSendNotification);
    resized();
}

void KeyBpmBlock::paint(juce::Graphics& g)
{
    auto area = getLocalBounds();
    const int valueHeight = juce::roundToInt(studio::heroValueFont().getHeight());
    const int half = area.getWidth() / 2;
    auto keyCell = area.removeFromLeft(half).removeFromTop(valueHeight);
    auto bpmCell = area.removeFromTop(valueHeight);
    // The number stops short of the chips: a wide value shrinks, it never paints under them.
    if (doubleBpm.isVisible())
        bpmCell.setRight(juce::jmax(bpmCell.getX() + 1, doubleBpm.getX() - valueGap));

    auto drawValue = [&g](juce::Rectangle<int> cell, const juce::String& value)
    {
        // A placeholder is not a value: "--" and "n/a" stay quiet, so the eye reads them as
        // "nothing measured yet" rather than as a number.
        g.setColour(isKnownValue(value) ? theme::text : theme::muted);
        g.setFont(studio::heroValueFont());
        g.drawFittedText(value.isEmpty() ? juce::String("--") : value,
                         cell, juce::Justification::centredLeft, 1);
    };
    auto drawCaption = [&g](juce::Rectangle<int> cell, const juce::String& caption)
    {
        g.setColour(theme::muted);
        g.setFont(studio::captionFont());
        g.drawFittedText(caption, cell, juce::Justification::topLeft, 1);
    };

    drawValue(keyCell, keyValue);
    drawValue(bpmCell, bpmValue);
    auto captions = getLocalBounds();
    captions.removeFromTop(valueHeight);
    drawCaption(captions.removeFromLeft(half), "Key");
    drawCaption(captions, "BPM");
}
} // namespace sonicator
