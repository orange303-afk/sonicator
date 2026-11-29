#include "WaveformStrip.h"
#include "core/audio/SonicatorFormats.h"
#include "ui/shell/Theme.h"

namespace sonicator::rea
{
WaveformStrip::WaveformStrip() : juce::Thread("ReaSonicator waveform")
{
    setOpaque(true);
    startThread();
}

WaveformStrip::~WaveformStrip()
{
    signalThreadShouldExit();
    notify();
    stopThread(-1);
    cancelPendingUpdate();
}

void WaveformStrip::clear()
{
    setFile({});
}

void WaveformStrip::setFile(const juce::String& path)
{
    {
        const juce::ScopedLock guard(lock);
        if (path == requested) return;
        requested = path;
        ++generation;
        completed.reset();
        hasRequest = path.isNotEmpty();
        loading = hasRequest;
    }
    peaks = {};
    view = {};
    playhead.reset();
    auditionStart.reset();
    gesture = Gesture::none;
    setSelection({});
    repaint();
    notify();
}

WaveformStrip::Peaks WaveformStrip::readPeaks(const juce::File& file, int requestGeneration)
{
    if (! file.existsAsFile()) return { {}, 0.0, "File not found" };

    juce::AudioFormatManager formats;
    registerSonicatorFormats(formats);
    std::unique_ptr<juce::AudioFormatReader> reader(formats.createReaderFor(file));
    if (reader == nullptr || ! std::isfinite(reader->sampleRate) || reader->sampleRate <= 0.0
        || reader->lengthInSamples <= 0 || reader->numChannels == 0)
        return { {}, 0.0, "Cannot decode this audio file" };

    const auto frames = reader->lengthInSamples;
    const int bins = (int) juce::jmin<juce::int64>(32768, frames);
    const int channels = (int) juce::jmin(2u, reader->numChannels);
    juce::AudioBuffer<float> buffer(channels, 8192);
    Peaks result;
    result.lengthSeconds = (double) frames / reader->sampleRate;
    result.levels.reserve((size_t) bins);
    juce::int64 frame = 0;
    juce::int64 bufferStart = 0;
    int buffered = 0;
    for (int bin = 0; bin < bins; ++bin)
    {
        const auto end = frames / bins * (bin + 1) + frames % bins * (bin + 1) / bins;
        float low = 0.0f, high = 0.0f;
        while (frame < end)
        {
            if (threadShouldExit() || generation.load() != requestGeneration) return {};
            if (frame == bufferStart + buffered)
            {
                bufferStart = frame;
                buffered = (int) juce::jmin<juce::int64>(buffer.getNumSamples(), frames - frame);
                if (! reader->read(buffer.getArrayOfWritePointers(), channels, frame, buffered))
                    return { {}, 0.0, "Cannot read this audio file" };
            }
            const auto offset = (int) (frame - bufferStart);
            const int count = (int) juce::jmin<juce::int64>(buffered - offset, end - frame);
            for (int channel = 0; channel < channels; ++channel)
            {
                const auto range = buffer.findMinMax(channel, offset, count);
                low = juce::jmin(low, range.getStart());
                high = juce::jmax(high, range.getEnd());
            }
            frame += count;
        }
        result.levels.emplace_back(low, high);
    }
    return result;
}

void WaveformStrip::run()
{
    while (! threadShouldExit())
    {
        juce::String path;
        int requestGeneration = 0;
        {
            const juce::ScopedLock guard(lock);
            if (hasRequest)
            {
                path = requested;
                requestGeneration = generation.load();
                hasRequest = false;
            }
        }
        if (path.isEmpty())
        {
            wait(-1);
            continue;
        }

        auto loaded = readPeaks(juce::File(path), requestGeneration);
        const juce::ScopedLock guard(lock);
        if (threadShouldExit() || requestGeneration != generation.load()) continue;
        completed = std::move(loaded);
        triggerAsyncUpdate();
    }
}

void WaveformStrip::handleAsyncUpdate()
{
    const juce::ScopedLock guard(lock);
    if (! completed) return;
    peaks = std::move(*completed);
    view = waveview::whole(peaks.lengthSeconds);
    completed.reset();
    loading = false;
    repaint();
}

double WaveformStrip::timeAt(float x) const
{
    return waveview::timeAtX(x, getWidth(), view);
}

void WaveformStrip::setPlayhead(std::optional<double> position)
{
    if (playhead == position) return;
    const auto invalidateLine = [this](std::optional<double> time)
    {
        if (! time || ! view.valid() || *time < view.start || *time > view.end) return;
        const int x = juce::roundToInt(waveview::xAtTime(*time, getWidth(), view));
        repaint(x - 2, 0, 5, getHeight());
    };
    invalidateLine(playhead);
    playhead = position;
    invalidateLine(playhead);
}

void WaveformStrip::setSelection(selection::Range range)
{
    if (selected.start == range.start && selected.end == range.end) return;
    selected = range;
    repaint();
    if (onSelectionChanged) onSelectionChanged(selected);
}

void WaveformStrip::mouseDown(const juce::MouseEvent& event)
{
    if (! event.mods.isLeftButtonDown() || peaks.levels.empty()) return;
    anchorTime = timeAt(event.position.x);
    startRange = selected;
    auditionStart.reset();
    gesture = Gesture::select;
    if (selection::contains(selected, anchorTime))
        gesture = event.mods.isShiftDown() ? Gesture::moveSelection : Gesture::dragSelection;
    if (gesture == Gesture::select) setSelection({});
}

void WaveformStrip::mouseDrag(const juce::MouseEvent& event)
{
    if (! selection::exceedsDragThreshold(event.getDistanceFromDragStartX(),
                                          event.getDistanceFromDragStartY())) return;
    if (gesture == Gesture::select || gesture == Gesture::moveSelection)
    {
        // Publish only on release: a held selection gesture need not export every intermediate range.
        const auto position = timeAt(event.position.x);
        if (gesture == Gesture::moveSelection)
        {
            const auto length = startRange.length();
            const auto start = juce::jlimit(0.0, juce::jmax(0.0, peaks.lengthSeconds - length),
                                           startRange.start + position - anchorTime);
            selected = { start, start + length };
        }
        else
        {
            selected = selection::orderedRange(anchorTime, position, peaks.lengthSeconds);
        }
        if (selected.valid() && selected.start != auditionStart && onAuditionStartChanged)
        {
            auditionStart = selected.start;
            onAuditionStartChanged(selected.start);
        }
        repaint();
    }
    else if (gesture == Gesture::dragSelection)
    {
        gesture = Gesture::none;
        if (onDragSelection) onDragSelection();
    }
}

void WaveformStrip::mouseUp(const juce::MouseEvent&)
{
    const bool moved = gesture == Gesture::moveSelection && selected.start != startRange.start;
    if ((gesture == Gesture::select || moved) && selected.valid() && onSelectionChanged)
        onSelectionChanged(selected);
    else if (gesture == Gesture::dragSelection)
        setSelection({});
    gesture = Gesture::none;
}

void WaveformStrip::mouseWheelMove(const juce::MouseEvent& event, const juce::MouseWheelDetails& wheel)
{
    if (! view.valid() || wheel.deltaY == 0.0f || gesture != Gesture::none) return;
    const auto factor = std::exp(juce::jlimit(-2.0, 2.0, (double) wheel.deltaY) * 2.0);
    const auto minimum = peaks.lengthSeconds * juce::jmin(1.0,
        juce::jmax(24.0, (double) getWidth() / 2.0) / (double) peaks.levels.size());
    view = waveview::zoomAround(view, timeAt(event.position.x), factor, peaks.lengthSeconds, minimum);
    repaint();
}

void WaveformStrip::paint(juce::Graphics& g)
{
    g.fillAll(theme::panel);
    const auto area = getLocalBounds().reduced((int) selection::inset, 6);
    if (area.isEmpty()) return;

    if (peaks.levels.empty())
    {
        g.setColour(theme::muted);
        g.setFont(fonts::font(11.0f));
        g.drawFittedText(loading ? "Loading waveform..." : peaks.error.isNotEmpty()
                             ? peaks.error : juce::String("No sample selected"),
                         area, juce::Justification::centred, 2);
        return;
    }

    if (selected.valid())
    {
        const auto left = waveview::xAtTime(selected.start, getWidth(), view);
        const auto right = waveview::xAtTime(selected.end, getWidth(), view);
        g.setColour(theme::accent.withAlpha(0.24f));
        g.fillRect(juce::Rectangle<float>(left, (float) area.getY(), right - left, (float) area.getHeight()));
    }

    const auto centre = (float) area.getCentreY();
    const auto scale = (float) area.getHeight() * 0.46f;
    const auto binsPerSecond = (double) peaks.levels.size() / peaks.lengthSeconds;
    const auto binsPerPixel = view.length() * binsPerSecond / (double) area.getWidth();
    const auto firstBin = view.start * binsPerSecond;
    g.setColour(theme::accent);
    const auto clip = g.getClipBounds().getIntersection(area).translated(-area.getX(), 0);
    for (int x = clip.getX(); x < clip.getRight(); ++x)
    {
        const auto first = juce::jlimit(0, (int) peaks.levels.size() - 1,
                                       (int) (firstBin + x * binsPerPixel));
        const auto end = juce::jlimit(first + 1, (int) peaks.levels.size(),
                                      (int) std::ceil(firstBin + (x + 1) * binsPerPixel));
        auto level = peaks.levels[(size_t) first];
        for (int bin = first + 1; bin < end; ++bin)
            level = level.getUnionWith(peaks.levels[(size_t) bin]);
        const auto top = centre - juce::jlimit(0.0f, 1.0f, level.getEnd()) * scale;
        const auto bottom = centre - juce::jlimit(-1.0f, 0.0f, level.getStart()) * scale;
        g.drawVerticalLine(area.getX() + x, top, juce::jmax(top + 1.0f, bottom));
    }
    if (playhead && *playhead >= view.start && *playhead <= view.end)
    {
        const auto x = juce::jlimit(area.getX(), area.getRight() - 1,
                                    juce::roundToInt(waveview::xAtTime(*playhead, getWidth(), view)));
        g.setColour(theme::text);
        g.drawVerticalLine(x, (float) area.getY(), (float) area.getBottom());
    }
}
} // namespace sonicator::rea
