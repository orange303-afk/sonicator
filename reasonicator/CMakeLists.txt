# ReaSonicator: the Sonicator catalog as a docked browser inside REAPER.
#
# A REAPER extension is a plain dynamic library in the user's UserPlugins folder, not a plugin on a
# track: it is loaded into REAPER's own process and docks an ordinary window into REAPER's docker.
# The REAPER SDK is header only (the API is resolved at load time), so only its headers are used.
include(FetchContent)
FetchContent_Declare(reaper_sdk
    GIT_REPOSITORY https://github.com/justinfrankel/reaper-sdk.git
    GIT_TAG 61cc0d4ada1e4d8438186ed8ba5e5f9d72b148b9
    # Full clone: both pinned deps use raw commit SHAs, which shallow clones cannot reliably
    # check out once upstream HEAD advances.
    # The SDK repository is a set of headers and example plug-ins. Pointing the subdirectory at a
    # folder that does not exist keeps FetchContent to the download: never add_subdirectory it.
    SOURCE_SUBDIR cmake-none)
FetchContent_MakeAvailable(reaper_sdk)

# REAPER's SDK includes <WDL/swell/swell.h> on anything but Windows, resolved relative to its own
# headers. WDL is fetched and linked there so `sdk/../WDL/swell/swell.h` is a real file.
if(APPLE)
    FetchContent_Declare(wdl
        GIT_REPOSITORY https://github.com/justinfrankel/WDL.git
        GIT_TAG 7e9c721bfc2a0bd0a439f9dac60bdd2c66612b41
        # Full clone: shallow clones fail to check out pinned SHAs once upstream HEAD advances.
        SOURCE_SUBDIR cmake-none)
    FetchContent_MakeAvailable(wdl)
    set(wdl_link "${reaper_sdk_SOURCE_DIR}/WDL")
    if(NOT EXISTS "${wdl_link}")
        file(CREATE_LINK "${wdl_SOURCE_DIR}/WDL" "${wdl_link}" SYMBOLIC)
    endif()
endif()

add_library(Reasonicator SHARED
    ReaperHost.cpp
    DragOut.cpp
    CatalogSource.cpp
    BrowserWindow.cpp
    BrowserPanel.cpp
    AboutPopup.cpp
    SampleList.cpp
    WaveformStrip.cpp)
if(APPLE)
    # The only Objective-C++ file: hiding the frame macOS leaves behind after docking a view.
    target_sources(Reasonicator PRIVATE MacDock.mm)
endif()
target_include_directories(Reasonicator PRIVATE
    "${CMAKE_CURRENT_SOURCE_DIR}"
    "${CMAKE_CURRENT_SOURCE_DIR}/.."
    "${reaper_sdk_SOURCE_DIR}/sdk")
target_link_libraries(Reasonicator PRIVATE SonicatorUI)
set_target_properties(Reasonicator PROPERTIES
    PREFIX ""
    OUTPUT_NAME "reaper_reasonicator"
    # A static JUCE and SonicatorUI built into a shared library need their own code relocatable.
    POSITION_INDEPENDENT_CODE ON
    CXX_VISIBILITY_PRESET hidden
    VISIBILITY_INLINES_HIDDEN ON)
target_compile_definitions(Reasonicator PRIVATE
    JUCE_WEB_BROWSER=0 JUCE_USE_CURL=0 JUCE_USE_MP3AUDIOFORMAT=1
    JUCE_DISPLAY_SPLASH_SCREEN=0 JUCE_REPORT_APP_USAGE=0
    JUCE_STANDALONE_APPLICATION=0)
if(APPLE)
    # The module may pull the ONNX runtime through the shared core. It must resolve against its own
    # folder, never against the machine that built it: REAPER loads the file from UserPlugins, where
    # the runtime is installed beside it. BUILD_WITH_INSTALL_RPATH stops CMake writing the build-tree
    # rpath that once shipped as /Users/runner/work/...
    set_target_properties(Reasonicator PROPERTIES
        INSTALL_RPATH "@loader_path"
        BUILD_WITH_INSTALL_RPATH TRUE)
    target_link_options(Reasonicator PRIVATE "-Wl,-rpath,@loader_path")
endif()
if(MSVC)
    # REAPER resolves the entry point by its C name, so it must survive any symbol folding.
    target_link_options(Reasonicator PRIVATE /EXPORT:ReaperPluginEntry)
endif()
