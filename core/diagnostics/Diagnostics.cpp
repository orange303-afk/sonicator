#include "core/diagnostics/Diagnostics.h"
#include "core/Version.h"
#if JUCE_WINDOWS
 #include <windows.h>
#elif JUCE_MAC
 #include <fcntl.h>
 #include <limits.h>
 #include <mach-o/dyld.h>
 #include <signal.h>
 #include <sys/ucontext.h>
 #include <unistd.h>
#endif
#include <atomic>
#include <mutex>

namespace sonicator::diagnostics
{
namespace
{
constexpr const char* issueBaseUrl = "https://github.com/orange303-afk/sonicator/issues/new";
constexpr int64_t logLimitBytes = 2 * 1024 * 1024;
constexpr int logKeepCount = 1;
constexpr int bodyCharLimit = 7000;

std::mutex& logMutex()
{
    static std::mutex mutex;
    return mutex;
}

std::unique_ptr<juce::Logger>& installedLogger()
{
    static std::unique_ptr<juce::Logger> logger;
    return logger;
}

std::atomic<bool>& installed()
{
    static std::atomic<bool> flag { false };
    return flag;
}

juce::String timestamp()
{
    return juce::Time::getCurrentTime().formatted ("[%Y-%m-%d %H:%M:%S] ");
}

juce::File rotatedFile (const juce::File& logFile, int index)
{
    return logFile.getSiblingFile (logFile.getFileNameWithoutExtension()
                                   + "." + juce::String (index) + logFile.getFileExtension());
}

void rotateLocked (const juce::File& logFile, int keep)
{
    if (keep <= 0)
    {
        logFile.deleteFile();
        return;
    }
    rotatedFile (logFile, keep).deleteFile();
    for (int index = keep - 1; index >= 1; --index)
    {
        const auto older = rotatedFile (logFile, index);
        if (older.existsAsFile()) older.moveFileTo (rotatedFile (logFile, index + 1));
    }
    if (logFile.existsAsFile()) logFile.moveFileTo (rotatedFile (logFile, 1));
}

/** Appends with a timestamp and rotates before the file grows past its limit. The lock is held for
    the whole write so lines from different threads never interleave. */
class RotatingFileLogger final : public juce::Logger
{
public:
    RotatingFileLogger (juce::File file, int64_t limit, int keep)
        : logFile (std::move (file)), maxBytes (limit), keepCount (keep) {}

    void logMessage (const juce::String& message) override
    {
        const std::lock_guard<std::mutex> guard (logMutex());
        try
        {
            logFile.getParentDirectory().createDirectory();
            if (logFile.existsAsFile() && logFile.getSize() >= maxBytes)
                rotateLocked (logFile, keepCount);
            logFile.appendText (timestamp() + message + "\n", false, false, "\n");
        }
        catch (...) {}
    }

private:
    juce::File logFile;
    int64_t maxBytes;
    int keepCount;
};

#if JUCE_MAC
// Resolve the marker and executable base while the allocator and Foundation are available.
// A signal can interrupt either of them, including on the CoreAudio thread.
char markerPath[PATH_MAX] {};
uintptr_t imageBase = 0;
std::atomic_flag writingMarker = ATOMIC_FLAG_INIT;

void macCrashHandler(int number, siginfo_t*, void* context) noexcept
{
    if (!writingMarker.test_and_set(std::memory_order_relaxed))
    {
        char message[192];
        size_t used = 0;
        const auto append = [&](const char* text)
        {
            while (*text && used < sizeof(message)) message[used++] = *text++;
        };
        const auto decimal = [&](uintptr_t value)
        {
            char digits[24];
            size_t n = 0;
            do
            {
                digits[n++] = (char) ('0' + value % 10);
                value /= 10;
            } while (value);
            while (n && used < sizeof(message)) message[used++] = digits[--n];
        };
        append("signal ");
        decimal((uintptr_t) number);
        append("\nversion " SONICATOR_VERSION "\nat native macOS fault\n");
        const auto* state = static_cast<const ucontext_t*>(context);
        if (state && state->uc_mcontext)
        {
           #if defined(__aarch64__)
            const auto pc = (uintptr_t) __darwin_arm_thread_state64_get_pc(state->uc_mcontext->__ss);
           #else
            const auto pc = (uintptr_t) state->uc_mcontext->__ss.__rip;
           #endif
            if (pc >= imageBase)
            {
                append("offset ");
                decimal(pc - imageBase);
                append("\n");
            }
        }
        const int fd = ::open(markerPath, O_WRONLY | O_CREAT | O_TRUNC | O_NOFOLLOW | O_NONBLOCK, 0600);
        if (fd >= 0)
        {
            (void) ::write(fd, message, used);
            ::close(fd);
        }
    }
    // Deliver the original signal with its default disposition for macOS crash reporting.
    ::signal(number, SIG_DFL);
    ::raise(number);
}

void installMacCrashHandler()
{
    const auto marker = defaultCrashMarker();
    if (!marker.getParentDirectory().createDirectory()) return;
    const auto path = marker.getFullPathName();
    if (path.getNumBytesAsUTF8() >= sizeof(markerPath)) return;
    path.copyToUTF8(markerPath, sizeof(markerPath));
    imageBase = reinterpret_cast<uintptr_t>(_dyld_get_image_header(0));
    struct sigaction action {};
    action.sa_sigaction = macCrashHandler;
    action.sa_flags = SA_SIGINFO;
    sigemptyset(&action.sa_mask);
    for (const int number : { SIGFPE, SIGILL, SIGSEGV, SIGBUS, SIGABRT, SIGSYS })
        ::sigaction(number, &action, nullptr);
}
#else
/** Runs inside a dying process: no locks, no logging, only a small marker file. JUCE terminates the
    process after this returns, so the file just has to reach the filesystem. */
void crashHandler (void* context)
{
    try
    {
       #if JUCE_WINDOWS
        const auto* ep = static_cast<EXCEPTION_POINTERS*>(context);
        const auto* record = ep ? ep->ExceptionRecord : nullptr;
        const auto signalNumber = record ? (juce::int64) record->ExceptionCode : 0;
       #else
        const auto signalNumber = (juce::int64) (juce::pointer_sized_int) context;
       #endif
        const auto marker = defaultCrashMarker();
        marker.getParentDirectory().createDirectory();
        juce::String text;
        text << "signal " << signalNumber << "\n"
             << "version " << version() << "\n"
             << "at " << juce::Time::getCurrentTime().toString (true, true) << "\n"
             << juce::SystemStats::getStackBacktrace() << "\n";
       #if JUCE_WINDOWS
        MEMORY_BASIC_INFORMATION memory {};
        if (record && VirtualQuery(record->ExceptionAddress, &memory, sizeof(memory)) && memory.Type == MEM_IMAGE)
            text << "offset " << (juce::int64) ((uintptr_t)record->ExceptionAddress - (uintptr_t)memory.AllocationBase) << "\n";
       #endif
        marker.replaceWithText (text, false, false, "\n");
    }
    catch (...) {}
}
#endif
} // namespace

juce::File defaultLogFile()
{
   #if JUCE_MAC || JUCE_IOS
    return juce::File::getSpecialLocation (juce::File::userHomeDirectory)
               .getChildFile ("Library/Logs/Sonicator/sonicator.log");
   #else
    return juce::File::getSpecialLocation (juce::File::userApplicationDataDirectory)
               .getChildFile ("Sonicator/logs/sonicator.log");
   #endif
}

juce::File defaultCrashMarker()
{
    return defaultLogFile().getSiblingFile ("crash.txt");
}

SessionMonitor::SessionMonitor(const juce::File& logFile)
    : log(logFile), marker(logFile.getSiblingFile("session-running.txt"))
{
}

std::optional<InterruptedSession> SessionMonitor::begin(const juce::String& appVersion)
{
    if (owner != nullptr) return std::nullopt;
    auto lock = std::make_unique<juce::InterProcessLock>(
        "Sonicator.diagnostics." + juce::String::toHexString(marker.getFullPathName().hashCode64()));
    if (!lock->enter(0)) return std::nullopt;

    std::optional<InterruptedSession> previous;
    if (marker.existsAsFile() && marker.getSize() <= 128)
    {
        const auto contents = marker.loadFileAsString().trim();
        constexpr auto prefix = "SONICATOR-RUNNING-1\n";
        if (contents.startsWith(prefix))
        {
            const auto priorVersion = contents.fromFirstOccurrenceOf(prefix, false, false).trim();
            previous = InterruptedSession { priorVersion, readTail(log, 60, 6000) };
        }
    }
    // Hold the lock through destruction even if writing the marker fails. Another live
    // standalone window must not interpret a marker owned by this process as an interruption.
    owner = std::move(lock);
    if (marker.getParentDirectory().createDirectory().wasOk())
        ownsMarker = marker.replaceWithText("SONICATOR-RUNNING-1\n" + appVersion, false, false, "\n");
    return previous;
}

void SessionMonitor::finishNormally()
{
    if (owner == nullptr) return;
    if (ownsMarker) marker.deleteFile();
    ownsMarker = false;
    owner.reset();
}

juce::String interruptedSessionIssueUrl(const juce::String& version, const juce::String& reviewedLog)
{
    const auto header = "### Environment\n- Sonicator " + version.substring(0, 40)
        + "\n- " + juce::SystemStats::getOperatingSystemName()
        + "\n\n### What happened\nThe previous standalone session ended unexpectedly.\n\n"
          "Describe the action just before the interruption and whether the app stopped responding.\n\n";
    const auto url = juce::URL(issueBaseUrl)
        .withParameter("template", templateName(ReportKind::bug))
        .withParameter("title", "Sonicator session ended unexpectedly");
    const auto buildUrl = [&](int maxLogChars)
    {
        auto body = header;
        if (reviewedLog.isNotEmpty())
        {
            const auto excerpt = reviewedLog.getLastCharacters(maxLogChars);
            body << "### Log from the interrupted session\n\n";
            if (excerpt.length() < reviewedLog.length()) body << "(Showing the end of the log.)\n\n";
            if (excerpt.isNotEmpty())
                body << "    " << excerpt.replace("\n", "\n    ") << "\n";
        }
        return url.withParameter("body", body).toString(true);
    };
    int low = 0, high = juce::jmin(6000, reviewedLog.length());
    while (low < high)
    {
        const int mid = (low + high + 1) / 2;
        if (buildUrl(mid).length() <= 7500) low = mid;
        else high = mid - 1;
    }
    return buildUrl(low);
}

void install()
{
    if (installed().exchange (true)) return;
    auto& logger = installedLogger();
    logger = std::make_unique<RotatingFileLogger> (defaultLogFile(), logLimitBytes, logKeepCount);
    juce::Logger::setCurrentLogger (logger.get());
   #if JUCE_MAC
    installMacCrashHandler();
   #else
    juce::SystemStats::setApplicationCrashHandler (crashHandler);
   #endif
}

void uninstall()
{
    if (! installed().exchange (false)) return;
    juce::Logger::setCurrentLogger (nullptr);
    installedLogger().reset();
    // JUCE offers no way to remove the crash handler; the process is shutting down anyway.
}

void rotateIfNeeded (const juce::File& logFile, int64_t maxBytes, int keep)
{
    const std::lock_guard<std::mutex> guard (logMutex());
    if (logFile.existsAsFile() && logFile.getSize() >= maxBytes) rotateLocked (logFile, keep);
}

juce::String redact (juce::String text, const juce::File& catalogFile)
{
    // The catalog is usually inside the home directory, so it has to be replaced first.
    const auto catalog = catalogFile.getFullPathName();
    if (catalog.isNotEmpty()) text = text.replace (catalog, "<catalog>");
    const auto home = juce::File::getSpecialLocation (juce::File::userHomeDirectory).getFullPathName();
    if (home.isNotEmpty()) text = text.replace (home, "~");
    const auto account = juce::SystemStats::getLogonName();
    if (account.length() > 2) text = text.replace (account, "<user>");
    return text;
}

juce::String readTail (const juce::File& logFile, int maxLines, int maxChars)
{
    if (! logFile.existsAsFile()) return {};
    juce::StringArray lines;
    lines.addLines (logFile.loadFileAsString());
    while (lines.size() > juce::jmax (0, maxLines)) lines.remove (0);
    auto text = lines.joinIntoString ("\n");
    if (maxChars >= 0 && text.length() > maxChars) text = text.substring (text.length() - maxChars);
    return text;
}

juce::String logTail (const juce::File& logFile, const juce::File& catalogFile, int maxLines, int maxChars)
{
    return redact (readTail (logFile, maxLines, maxChars), catalogFile);
}

juce::String pendingCrash (const juce::File& marker, const juce::File& catalogFile)
{
    if (! marker.existsAsFile()) return {};
    return redact (marker.loadFileAsString(), catalogFile).trim();
}

void clearPendingCrash (const juce::File& marker)
{
    marker.deleteFile();
}

juce::String templateName (ReportKind kind)
{
    switch (kind)
    {
        case ReportKind::bug:           return "bug_report.md";
        case ReportKind::feature:       return "feature_request.md";
        case ReportKind::formatSupport: return "format_support.md";
    }
    return "bug_report.md";
}

juce::String defaultTitle (ReportKind kind)
{
    switch (kind)
    {
        case ReportKind::bug:           return "Bug report";
        case ReportKind::feature:       return "Feature request";
        case ReportKind::formatSupport: return "Format or bank support";
    }
    return "Bug report";
}

juce::String crashSummary(const juce::String& marker)
{
    const auto lines = juce::StringArray::fromLines(marker.trim());
    if (lines.size() < 3 || !lines[0].startsWith("signal ") || !lines[1].startsWith("version ")) return {};
    const auto code = lines[0].substring(7);
    const auto build = lines[1].substring(8);
    if (code.isEmpty() || code.length() > 10 || !code.containsOnly("0123456789")
        || build.isEmpty() || build.length() > 24 || !build.containsOnly("0123456789.")) return {};
    juce::String frames;
    for (int i = 3; i < lines.size(); ++i)
    {
        auto frame = lines[i].trim();
        if (frame.startsWith("offset ")) { frames = frame; break; }
        // Strip absolute addresses, which change across launches.
        if (frame.contains("0x"))
        {
            auto address = frame.fromFirstOccurrenceOf("0x", false, false);
            frame = frame.upToFirstOccurrenceOf("0x", false, false)
                  + address.trimCharactersAtStart("0123456789abcdefABCDEF");
        }
        frames << frame << "\n";
    }
    auto* data = new juce::DynamicObject();
    juce::var body(data);
    data->setProperty("version", build);
    data->setProperty("code", code);
   #if JUCE_WINDOWS
    data->setProperty("os", "Windows");
   #elif JUCE_MAC
    data->setProperty("os", "macOS");
   #else
    data->setProperty("os", "Linux");
   #endif
    data->setProperty("fingerprint", juce::String::toHexString((juce::int64)frames.hashCode64()).paddedLeft('0', 16));
    return juce::JSON::toString(body, true);
}

void sendPendingCrash()
{
    const auto file = defaultCrashMarker();
    if (!file.existsAsFile() || file.getSize() > 128 * 1024) return;
    const auto marker = file.loadFileAsString();
    const auto payload = crashSummary(marker);
    if (payload.isEmpty()) return;
    int status = 0;
    const auto options = juce::URL::InputStreamOptions(juce::URL::ParameterHandling::inPostData)
        .withConnectionTimeoutMs(5000).withNumRedirectsToFollow(0).withStatusCode(&status)
        .withExtraHeaders("Content-Type: application/json\r\n");
    const auto response = juce::URL("https://sonicator-crashes.orange303.workers.dev/v1/crash")
        .withPOSTData(payload).createInputStream(options);
    if (response && status == 204 && file.loadFileAsString() == marker)
        clearPendingCrash(file);
}

juce::String reportBody (ReportKind kind, const ReportContext& context,
                         const juce::File& logFile, const juce::File& marker)
{
    juce::String body;
    body << "### Environment\n"
         << "- Sonicator " << (context.appVersion.isNotEmpty() ? context.appVersion : "unknown") << "\n"
         << "- " << juce::SystemStats::getOperatingSystemName();
   #if JUCE_ARM
    body << " (arm64)";
   #elif JUCE_INTEL
    body << " (x86_64)";
   #endif
    body << "\n"
         << "- Catalog: " << (context.catalogFile.getFullPathName().isNotEmpty() ? "<catalog>" : "none open")
         << "\n\n";

    switch (kind)
    {
        case ReportKind::bug:
            body << "### What happened\n\n\n"
                 << "### What you expected\n\n\n"
                 << "### Steps to reproduce\n1. \n2. \n3. \n\n";
            break;
        case ReportKind::feature:
            body << "### What would you like to do\n\n\n"
                 << "### Why it matters to you\n\n";
            break;
        case ReportKind::formatSupport:
            body << "### Format and extension\n\n\n"
                 << "### What produces these files\n\n\n"
                 << "### Sample file\n"
                 << "Drag the smallest sample into this issue. Do not attach commercial content you "
                 << "are not allowed to share; a short single-note export is enough.\n\n";
            break;
    }

    const auto log = logTail (logFile, context.catalogFile);
    if (log.isNotEmpty())
        body << "### Log\n```text\n" << log << "\n```\n\n";

    const auto crash = pendingCrash (marker, context.catalogFile);
    if (crash.isNotEmpty())
        body << "### Crash from the previous session\n```text\n" << crash << "\n```\n";

    if (body.length() > bodyCharLimit)
        body = body.substring (0, bodyCharLimit)
             + "\n\n(Report truncated. The full log file is at "
             + redact (logFile.getFullPathName(), context.catalogFile) + ".)\n";
    return body;
}

juce::String issueUrl (ReportKind kind, const ReportContext& context,
                       const juce::File& logFile, const juce::File& marker)
{
    auto url = juce::URL (issueBaseUrl)
                   .withParameter ("template", templateName (kind))
                   .withParameter ("title", defaultTitle (kind))
                   .withParameter ("body", reportBody (kind, context, logFile, marker));
    return url.toString (true);
}
} // namespace sonicator::diagnostics
