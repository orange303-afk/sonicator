#pragma once
#include "core/indexing/IndexingService.h"
#include "core/smart/SmartAnalysisService.h"
#include "core/spectral/SpectralAnalysisService.h"
#include <juce_gui_basics/juce_gui_basics.h>
#include <cmath>

namespace sonicator::scanstatus
{
using juce::String;
using Spectra = SpectralAnalysisService::Progress;

inline double ratio(double done, double total)
{
    return total > 0 ? juce::jlimit(0.0, 1.0, done / total) : -1.0;
}

inline double fraction(const IndexingProgress& p)
{
    if (p.stage == IndexingStage::Checking) return ratio((double)p.checked, p.total);
    if (p.stage == IndexingStage::Analyzing) return ratio(p.processed - p.skipped, p.total - p.skipped);
    return -1;
}

inline double fraction(const SmartProgress& s)
{
    if (s.stage == SmartStage::Scanning) return -1;
    if (s.stage == SmartStage::Verifying) return ratio(s.verified, s.verificationTotal);
    return ratio(s.processed + s.reused - s.phaseBaseline, s.total - s.phaseBaseline);
}

inline double fraction(const Spectra& s) { return ratio(s.done, s.total); }

inline String duration(double seconds)
{
    const auto t = (int) juce::jmax(0.0, seconds);
    const auto two = [](int v) { return String(v).paddedLeft('0', 2); };
    return (t >= 3600 ? String(t / 3600) + ":" : String()) + two(t / 60 % 60) + ":" + two(t % 60);
}

struct Line
{
    String title, timing, counts, detail, current;
    String text() const { return title + timing + counts; }
};

inline void show(juce::Label& label, const Line& line)
{
    const auto full = line.text();
    auto visible = full;
    const auto fits = [&](const String& s)
    {
        return juce::GlyphArrangement::getStringWidth(label.getFont(), s) <= label.getWidth() - 12;
    };
    if (!fits(visible))
    {
        visible = full.replace("   ", " ");
        if (!fits(visible)) visible = line.title + line.timing;
        if (!fits(visible)) visible = line.title;
    }
    if (line.current.isNotEmpty())
    {
        const auto withFile = visible + "   |   " + line.current;
        if (fits(withFile)) visible = withFile;
    }
    label.setText(visible, juce::dontSendNotification);
    label.setTooltip(full + (line.detail.isEmpty() ? String() : "\n" + line.detail));
}

inline String count(juce::int64 done, int total)
{
    return String(done) + (total > 0 ? "/" + String(total) : String());
}

// Discovery has no fixed denominator.
// Wait for a useful sample before estimating the current phase's remaining time.
inline String timing(double elapsed, double phase, double done, int total, bool paused)
{
    String text = "   |   " + duration(elapsed);
    if (!paused && done > 0 && phase >= 1.0)
    {
        const double rate = done / phase;
        text << "   " << (rate < 0.1 ? String("<0.1") : String(rate, rate < 100 ? 1 : 0)) << " files/s";
        if (total > done && done >= 3 && phase >= 2.0)
        {
            const auto remaining = std::ceil((total - done) / rate);
            text << "   ETA " << (remaining >= 86400 ? String("24h+") : duration(remaining));
        }
    }
    return text;
}

inline String changes(const IndexingProgress& p)
{
    return "   |   " + String(p.newFiles) + " new   " + String(p.changedFiles) + " changed   "
        + String(p.skipped) + " skipped";
}

inline String errors(int n) { return "   " + String(n) + (n == 1 ? " error" : " errors"); }

inline Line index(const IndexingProgress& p)
{
    Line line;
    const auto elapsed = p.clock.elapsed();
    const auto paused = p.paused ? String("Paused   |   ") : String();
    if (p.running && p.stage == IndexingStage::Discovering)
    {
        line.title = paused + "Scanning   " + String((juce::int64)p.filesFound) + " files found";
        line.timing = timing(elapsed, elapsed, (double)p.filesFound, 0, p.paused);
        line.counts = "   |   " + String((juce::int64)p.foldersVisited) + " folders visited";
    }
    else
    {
        const bool checking = p.running && p.stage == IndexingStage::Checking;
        const bool analyzing = p.running && p.stage == IndexingStage::Analyzing;
        const auto done = checking ? (int)p.checked : p.processed;
        const auto skip = analyzing ? p.skipped : 0;
        line.title = paused + (checking ? "Checking" : analyzing ? "Indexing" : p.running ? p.message
            : p.fatalError ? "Indexing failed" : p.cancelled ? "Indexing cancelled" : "Indexed");
        line.title << "   " << count(done - skip, p.total - skip);
        line.timing = timing(elapsed, p.running ? p.clock.phaseSeconds() : elapsed,
                             done - skip, checking || analyzing ? p.total - skip : 0, p.paused);
        line.counts = changes(p) + errors(p.failed + p.discFailed);
        line.detail << p.message << "   " << p.analyzed << " analyzed   " << p.duplicates << " duplicates";
        if (p.discImages || p.discEntries || p.discSkipped || p.discFailed)
            line.detail << "\nDisc images " << p.discImages << "   entries " << p.discEntries
                        << "   cached " << p.discSkipped << "   failed " << p.discFailed;
        if (p.discMessage.isNotEmpty()) line.detail << "\n" << p.discMessage;
    }
    if (p.running && p.current.isNotEmpty())
    {
        line.current = p.stage == IndexingStage::Discovering ? juce::File(p.current).getFileName() : p.current;
        line.detail << "\n" << p.current;
    }
    return line;
}

inline Line metadata(const SmartProgress& s)
{
    const auto elapsed = s.clock.elapsed();
    const bool verifying = s.stage == SmartStage::Verifying;
    const bool finding = s.stage == SmartStage::Scanning;
    const auto done = verifying ? s.verified : s.processed + s.reused - (s.running ? s.phaseBaseline : 0);
    const auto total = verifying ? s.verificationTotal : s.total - (s.running ? s.phaseBaseline : 0);
    Line line;
    if (s.paused) line.title << "Paused   |   ";
    line.title << (verifying ? "Verifying" : s.stage == SmartStage::Scanning ? "Finding metadata"
        : s.stage == SmartStage::Failed ? "Metadata failed" : s.cancelled ? "Metadata cancelled"
        : s.running ? "Smart analysis" : "Metadata complete")
        << (finding ? String() : "   " + count(done, total));
    line.timing = timing(elapsed, s.running ? s.clock.phaseSeconds() : elapsed,
                         finding ? 0 : done, s.running ? total : 0, s.paused);
    line.counts << "   |   " << s.processed - s.failed << " analyzed   " << s.reused << " reused"
                << errors(s.failed + s.verificationFailed);
    line.detail << s.message << "   " << s.verified << " verified   " << s.stale << " stale";
    line.current = s.current;
    if (s.current.isNotEmpty()) line.detail << "\n" << s.current;
    if (s.lastError.isNotEmpty()) line.detail << "\n" << s.lastError;
    return line;
}

inline Line summary(const IndexingProgress& p, const SmartProgress& s, bool failed, bool cancelled,
                    const String& folder)
{
    const int failures = p.failed + p.discFailed + s.failed + s.verificationFailed;
    Line line;
    line.title = folder.isEmpty() ? "Scan: " : "Full scan: ";
    line.title << (failed ? "Failed" : cancelled ? "Cancelled" : failures ? "Completed with errors" : "Completed")
               << "   " << count(p.processed, p.total);
    const auto elapsed = p.clock.elapsed() + s.clock.elapsed();
    line.timing = "   |   " + duration(elapsed);
    line.counts = changes(p) + "   |   " + String(s.processed - s.failed) + " analyzed   "
        + String(s.reused) + " reused" + errors(failures);
    const auto idx = index(p);
    const auto meta = metadata(s);
    line.detail = (folder.isEmpty() ? String() : folder + "\n") + idx.text() + "\n" + idx.detail;
    if (s.stage != SmartStage::Idle) line.detail << "\n" << meta.text() << "\n" << meta.detail;
    return line;
}

inline Line spectra(const Spectra& p)
{
    Line line;
    line.title = "Spectral analysis: ";
    line.title << (p.fatalError ? "Failed " : p.cancelled ? "Cancelled " : !p.running && p.failed ? "Completed with errors " : !p.running ? "Completed "
        : p.total == 0 ? "Preparing files" : "");
    if (p.total || !p.running) line.title << count(p.done, p.total);
    const auto elapsed = p.clock.elapsed();
    line.timing = timing(elapsed, elapsed, p.done, p.running ? p.total : 0, false);
    line.counts << "   |   " << juce::jmax(0, p.done - p.skipped - p.failed) << " built   "
                << p.skipped << " cached" << errors(p.failed);
    line.current = line.detail = p.current;
    return line;
}
}
