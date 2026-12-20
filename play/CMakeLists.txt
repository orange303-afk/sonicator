# SONICATOR Play — expressive VST3/AU sampler instrument around Sonicator's read-only catalog.
# Built only with -DSONICATOR_BUILD_PLAY=ON.
set(play_target SonicatorPlay)
set(play_formats VST3)
if(APPLE)
    list(APPEND play_formats AU)
endif()

set(play_sources
    "${CMAKE_CURRENT_SOURCE_DIR}/dsp/PlayAssetLoader.cpp"
    "${CMAKE_CURRENT_SOURCE_DIR}/dsp/PlayEngine.cpp"
    "${CMAKE_CURRENT_SOURCE_DIR}/state/PlayState.cpp"
    "${CMAKE_CURRENT_SOURCE_DIR}/state/PlayPresetStore.cpp"
    "${CMAKE_CURRENT_SOURCE_DIR}/ui/PlayKnob.cpp"
    "${CMAKE_CURRENT_SOURCE_DIR}/ui/PlaySegmentedBar.cpp"
    "${CMAKE_CURRENT_SOURCE_DIR}/ui/PlayPopover.cpp"
    "${CMAKE_CURRENT_SOURCE_DIR}/ui/PlayEqPopover.cpp"
    "${CMAKE_CURRENT_SOURCE_DIR}/ui/PlayModPopover.cpp"
    "${CMAKE_CURRENT_SOURCE_DIR}/ui/PlayLfoPopover.cpp"
    "${CMAKE_CURRENT_SOURCE_DIR}/ui/PlayWaveformStage.cpp"
    "${CMAKE_CURRENT_SOURCE_DIR}/ui/PlayContextPanel.cpp"
    "${CMAKE_CURRENT_SOURCE_DIR}/ui/PlayBrowserPanel.cpp"
    "${CMAKE_CURRENT_SOURCE_DIR}/PlayProcessor.cpp"
    "${CMAKE_CURRENT_SOURCE_DIR}/PlayEditor.cpp")

juce_add_plugin(${play_target}
    PRODUCT_NAME "SONICATOR Play"
    PLUGIN_NAME "SONICATOR Play"
    COMPANY_NAME "Ilya Orange"
    BUNDLE_ID "com.sonicator.play"
    PLUGIN_MANUFACTURER_CODE Orng
    PLUGIN_CODE Snpl
    FORMATS ${play_formats}
    IS_SYNTH TRUE
    NEEDS_MIDI_INPUT TRUE
    EDITOR_WANTS_KEYBOARD_FOCUS TRUE
    VST3_CATEGORIES Instrument Synth
    VST3_AUTO_MANIFEST FALSE
    COPY_PLUGIN_AFTER_BUILD FALSE)

target_sources(${play_target} PRIVATE ${play_sources}
    "${CMAKE_CURRENT_SOURCE_DIR}/PlayFactory.cpp")
target_include_directories(${play_target} PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/..")
target_link_libraries(${play_target}
    PRIVATE
        SonicatorUI
        SonicatorAssets
        juce::juce_audio_processors
        juce::juce_dsp)
target_compile_definitions(${play_target} PUBLIC JUCE_VST3_CAN_REPLACE_VST2=0)

if(WIN32)
    if(SONICATOR_ENABLE_ONNX)
        add_custom_command(TARGET ${play_target}_VST3 POST_BUILD
            COMMAND ${CMAKE_COMMAND} -E copy_if_different
                "${ONNXRUNTIME_SOURCE}/runtimes/win-x64/native/onnxruntime.dll"
                "$<TARGET_FILE_DIR:${play_target}_VST3>"
            VERBATIM)
    endif()
    juce_enable_vst3_manifest_step(${play_target})
elseif(APPLE)
    set(play_wrapper_targets ${play_target}_VST3 ${play_target}_AU)
    set(plugin_scripts "${CMAKE_CURRENT_SOURCE_DIR}/../plugin/cmake")
    foreach(wrapper_target IN LISTS play_wrapper_targets)
        set_target_properties(${wrapper_target} PROPERTIES
            BUILD_WITH_INSTALL_RPATH TRUE
            INSTALL_RPATH "@loader_path/../Frameworks")
        if(SONICATOR_ENABLE_ONNX)
            add_custom_command(TARGET ${wrapper_target} POST_BUILD
                COMMAND /bin/sh "${plugin_scripts}/EmbedDylib.sh"
                    "$<TARGET_BUNDLE_DIR:${wrapper_target}>"
                    "${ONNXRUNTIME_SOURCE}/lib/libonnxruntime.dylib"
                    "$<TARGET_FILE_NAME:${wrapper_target}>"
                VERBATIM)
        endif()
    endforeach()
    juce_enable_vst3_manifest_step(${play_target})
    foreach(wrapper_target IN LISTS play_wrapper_targets)
        add_custom_command(TARGET ${wrapper_target} POST_BUILD
            COMMAND /bin/sh "${plugin_scripts}/SignMacPluginBundle.sh"
                "$<TARGET_BUNDLE_DIR:${wrapper_target}>"
                "$<TARGET_BUNDLE_CONTENT_DIR:${wrapper_target}>/Frameworks/libonnxruntime.dylib"
            VERBATIM)
    endforeach()
endif()
