# ReaSonicator: the Sonicator catalog as a docked browser inside REAPER.
#
# A REAPER extension is a plain dynamic library in the user's UserPlugins folder, not a plugin on a
# track: it is loaded into REAPER's own process and docks an ordinary window into REAPER's docker.
# The REAPER SDK is header only (the API is resolved at load time), so only its headers are used.
include(FetchContent)
FetchContent_Declare(reaper_sdk
    GIT_REPOSITORY https://github.com/justinfrankel/reaper-sdk.git
    GIT_TAG 61cc0d4ada1e4d8438186ed8ba5e5f9d72b148b9
    GIT_SHALLOW TRUE
    # The SDK repository is a set of headers and example plug-ins. Pointing the subdirectory at a
    # folder that does not exist keeps FetchContent to the download: never add_subdirectory it.
    SOURCE_SUBDIR cmake-none)
FetchContent_MakeAvailable(reaper_sdk)

add_library(Reasonicator SHARED
    ReaperHost.cpp
    DragOut.cpp
    CatalogSource.cpp
    BrowserWindow.cpp
    BrowserPanel.cpp
    AboutPopup.cpp
    SampleList.cpp
    WaveformStrip.cpp)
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
if(MSVC)
    # REAPER resolves the entry point by its C name, so it must survive any symbol folding.
    target_link_options(Reasonicator PRIVATE /EXPORT:ReaperPluginEntry)
endif()
