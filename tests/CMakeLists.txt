add_executable(SonicatorTests TestRhythmAnalyzer.cpp TestIgnore.cpp TestStereoPairs.cpp TestSilenceSplit.cpp TestMain.cpp TestScaffold.cpp TestSettings.cpp TestDatabase.cpp TestScanner.cpp TestAnalyzer.cpp TestAudioEngine.cpp TestIndexing.cpp TestUI.cpp TestShell.cpp TestScale.cpp TestFormats.cpp TestMedia.cpp TestExternalLibrary.cpp TestSelection.cpp TestExport.cpp TestLibraryDrag.cpp TestPathRelocation.cpp TestSmartResolver.cpp TestNameHeuristics.cpp TestWavMetadata.cpp TestAiffMetadata.cpp TestAbletonAsd.cpp TestRex2Metadata.cpp TestSmartDatabase.cpp TestSmartIndexing.cpp TestSmartFoundation.cpp TestSmartCollections.cpp TestRealMetadata.cpp TestSearchSyntax.cpp TestAssetIndexing.cpp TestRecentTags.cpp TestTagRanking.cpp TestRoundTagLayout.cpp TestTagging.cpp TestAutoTag.cpp TestAutoTagService.cpp TestSf2Bank.cpp TestSf2Samples.cpp TestSf2Preview.cpp TestSf2Kit.cpp TestSamplerFormats.cpp TestRealSamplerFormats.cpp TestRealSf2.cpp TestRealRex.cpp TestTrackerFormats.cpp TestAssetCompatibility.cpp TestDiscSources.cpp TestDiscSectors.cpp TestDiscProbe.cpp TestIso9660.cpp TestDiscAudio.cpp TestAkaiFilesystem.cpp TestDiscIndexing.cpp TestDiscPreview.cpp TestDiscBrowserService.cpp TestCueSheet.cpp TestRealDiscImages.cpp TestDiscAcceptance.cpp TestAkaiSampleReader.cpp TestStereoPair.cpp TestEmbeddedSamples.cpp TestExtractService.cpp TestExtractDisc.cpp TestExtractCandidates.cpp TestExtractFollowUp.cpp TestEblReader.cpp TestEblFormat.cpp TestEblCorpus.cpp)
target_link_libraries(SonicatorTests PRIVATE SonicatorUI SonicatorAssets Catch2::Catch2)
target_sources(SonicatorTests PRIVATE TestUIPolish.cpp)
target_sources(SonicatorTests PRIVATE TestReasonPacks.cpp)
target_sources(SonicatorTests PRIVATE TestAbletonPacks.cpp)
target_sources(SonicatorTests PRIVATE TestDiscContent.cpp)
target_sources(SonicatorTests PRIVATE TestRhythmRealSamples.cpp)
target_sources(SonicatorTests PRIVATE TestAnalysisAudio.cpp)
target_sources(SonicatorTests PRIVATE TestTonalAnalyzer.cpp)
target_sources(SonicatorTests PRIVATE TestTonalCandidates.cpp)
target_sources(SonicatorTests PRIVATE TestTonalRealSamples.cpp)
target_sources(SonicatorTests PRIVATE TestGenreContext.cpp)
target_sources(SonicatorTests PRIVATE TestAcousticFeatures.cpp)
target_sources(SonicatorTests PRIVATE TestFastAcousticRules.cpp)
target_sources(SonicatorTests PRIVATE TestOnnxAudioClassifier.cpp)
target_sources(SonicatorTests PRIVATE TestAcousticClassifierService.cpp)
target_sources(SonicatorTests PRIVATE TestAcousticResolver.cpp)
target_sources(SonicatorTests PRIVATE TestAcousticAcceptance.cpp)
target_sources(SonicatorTests PRIVATE TestAdaptiveClassifier.cpp)
target_sources(SonicatorTests PRIVATE TestDiagnostics.cpp)
target_sources(SonicatorTests PRIVATE TestContribution.cpp)
target_sources(SonicatorTests PRIVATE TestGlobalPrototypes.cpp)
target_sources(SonicatorTests PRIVATE TestUpdateCheck.cpp)
target_sources(SonicatorTests PRIVATE TestUpdateDialog.cpp)
target_sources(SonicatorTests PRIVATE TestFolderIndex.cpp)
target_sources(SonicatorTests PRIVATE TestFileSafety.cpp)
target_sources(SonicatorTests PRIVATE TestDuplicateDialog.cpp)
target_compile_definitions(SonicatorTests PRIVATE SONICATOR_FIXTURE_DIR="${CMAKE_CURRENT_SOURCE_DIR}/fixtures" JUCE_MODAL_LOOPS_PERMITTED=1 SONICATOR_RESOURCE_DIR="${CMAKE_SOURCE_DIR}/resources/ml")
if(SONICATOR_ENABLE_ONNX)
    set_target_properties(SonicatorTests PROPERTIES BUILD_RPATH "${ONNXRUNTIME_SOURCE}/lib")
    if(WIN32)
        add_custom_command(TARGET SonicatorTests POST_BUILD
            COMMAND ${CMAKE_COMMAND} -E copy_if_different
                "${ONNXRUNTIME_SOURCE}/runtimes/win-x64/native/onnxruntime.dll" "$<TARGET_FILE_DIR:SonicatorTests>"
            VERBATIM)
    endif()
endif()
add_test(NAME SonicatorTests COMMAND SonicatorTests)
target_sources(SonicatorTests PRIVATE TestFeatureExtractorV2.cpp)
target_sources(SonicatorTests PRIVATE TestFeatureJson.cpp)
# The catalog reader is compiled into the test binary directly: the training tools stay optional.
target_sources(SonicatorTests PRIVATE TestFeaturesCatalog.cpp ${CMAKE_SOURCE_DIR}/tools/sonicator-features/CatalogReader.cpp)
target_sources(SonicatorTests PRIVATE TestFeatureSchema16.cpp)
target_sources(SonicatorTests PRIVATE TestFeatureV2Backfill.cpp)
target_sources(SonicatorTests PRIVATE TestSimilaritySearch.cpp)
target_sources(SonicatorTests PRIVATE TestGlobalLinearModel.cpp)
target_sources(SonicatorTests PRIVATE TestLearningModel.cpp)
target_sources(SonicatorTests PRIVATE TestKrzFile.cpp)
target_sources(SonicatorTests PRIVATE TestKrzCorpus.cpp)
target_sources(SonicatorTests PRIVATE TestKrzInstrument.cpp)
target_sources(SonicatorTests PRIVATE TestKrzPreview.cpp)
target_sources(SonicatorTests PRIVATE TestKrzCatalog.cpp)
target_sources(SonicatorTests PRIVATE TestKrzExtract.cpp)
target_sources(SonicatorTests PRIVATE TestSfzFormats.cpp)
target_sources(SonicatorTests PRIVATE TestMpcFormats.cpp)
target_sources(SonicatorTests PRIVATE TestAkpFormat.cpp)
target_sources(SonicatorTests PRIVATE TestSxtFormat.cpp)
target_sources(SonicatorTests PRIVATE TestVocFormat.cpp)
target_sources(SonicatorTests PRIVATE TestIffFormat.cpp)
target_sources(SonicatorTests PRIVATE TestCafFormat.cpp)
target_sources(SonicatorTests PRIVATE TestContentSniffing.cpp)
target_sources(SonicatorTests PRIVATE TestZeroCrossing.cpp)
target_sources(SonicatorTests PRIVATE TestXiFormat.cpp)
target_sources(SonicatorTests PRIVATE TestExtraTrackers.cpp)
target_sources(SonicatorTests PRIVATE TestAudioEditBuffer.cpp)
target_sources(SonicatorTests PRIVATE TestAudioEditMarkers.cpp)
target_sources(SonicatorTests PRIVATE TestAudioEditWriter.cpp)
target_sources(SonicatorTests PRIVATE TestCatalogFileSync.cpp)
target_sources(SonicatorTests PRIVATE TestWaveformView.cpp)
target_sources(SonicatorTests PRIVATE TestSpectrogram.cpp)
target_sources(SonicatorTests PRIVATE TestSpectrogramService.cpp)
target_sources(SonicatorTests PRIVATE TestPreviewSpectrogram.cpp)
target_sources(SonicatorTests PRIVATE TestSpectrogramCache.cpp)
target_sources(SonicatorTests PRIVATE TestSpectralMask.cpp)
target_sources(SonicatorTests PRIVATE TestSpectralRender.cpp)
target_sources(SonicatorTests PRIVATE TestSpectralAnalysis.cpp)
target_sources(SonicatorTests PRIVATE TestPreviewSpectrumExtra.cpp)
target_sources(SonicatorTests PRIVATE TestPreviewEditing.cpp)
target_sources(SonicatorTests PRIVATE TestTapTempo.cpp)
target_sources(SonicatorTests PRIVATE TestBpmOverride.cpp)
target_sources(SonicatorTests PRIVATE TestRiffChunks.cpp)
target_sources(SonicatorTests PRIVATE TestDragMetadata.cpp)
target_sources(SonicatorTests PRIVATE TestPreviewLooping.cpp)
target_sources(SonicatorTests PRIVATE TestPreviewSwitching.cpp)
target_sources(SonicatorTests PRIVATE TestEditCommands.cpp)
target_sources(SonicatorTests PRIVATE TestNormalizeService.cpp)
target_sources(SonicatorTests PRIVATE TestStudioTheme.cpp)
target_sources(SonicatorTests PRIVATE TestStudioControls.cpp)
target_sources(SonicatorTests PRIVATE TestCommandRegistry.cpp)
target_sources(SonicatorTests PRIVATE TestShortcutBindings.cpp)
target_sources(SonicatorTests PRIVATE TestCommandRouting.cpp)
target_sources(SonicatorTests PRIVATE TestHotkeysSettings.cpp)
target_sources(SonicatorTests PRIVATE TestPanelLayout.cpp)
target_sources(SonicatorTests PRIVATE TestPanelSplitters.cpp)
target_sources(SonicatorTests PRIVATE TestSettingsNavigation.cpp)
target_sources(SonicatorTests PRIVATE TestStudioRendering.cpp)
target_sources(SonicatorTests PRIVATE TestManualShots.cpp)
target_sources(SonicatorTests PRIVATE TestManualClaims.cpp)
target_sources(SonicatorTests PRIVATE TestSettingsRegressions.cpp)
target_sources(SonicatorTests PRIVATE TestDomainRepositories.cpp TestJobCoordinator.cpp TestFormatRegistry.cpp)
target_sources(SonicatorTests PRIVATE TestSmartGenre.cpp)
target_sources(SonicatorTests PRIVATE TestGenreColumn.cpp)
target_sources(SonicatorTests PRIVATE TestSoundDesign.cpp)
target_sources(SonicatorTests PRIVATE TestFolderGenre.cpp)
target_sources(SonicatorTests PRIVATE TestCustomGenres.cpp)
target_sources(SonicatorTests PRIVATE TestCatalogSort.cpp)
target_sources(SonicatorTests PRIVATE TestWorkspaceStudio.cpp)
target_sources(SonicatorTests PRIVATE TestBatchPreflight.cpp TestBatchPipeline.cpp TestBatchResampler.cpp TestBatchPublish.cpp TestBatchService.cpp TestBatchPresets.cpp TestBatchPreview.cpp TestBatchSplit.cpp TestBatchDialog.cpp)
# The plugin sources are part of the test binary: the processor and editor are exercised with the
# same shared catalog and settings the host build uses. PluginFactory.cpp stays out so the test
# executable defines no createPluginFilter.
target_sources(SonicatorTests PRIVATE TestPlugin.cpp
    ${CMAKE_SOURCE_DIR}/plugin/PluginState.cpp
    ${CMAKE_SOURCE_DIR}/plugin/PluginProcessor.cpp
    ${CMAKE_SOURCE_DIR}/plugin/PluginEditor.cpp)
target_sources(SonicatorTests PRIVATE TestReaSonicator.cpp)
target_sources(SonicatorTests PRIVATE TestPluginMatchState.cpp)
target_sources(SonicatorTests PRIVATE TestMatchPolicy.cpp)
target_sources(SonicatorTests PRIVATE TestOfflineMatch.cpp)
target_sources(SonicatorTests PRIVATE TestMatchRenderService.cpp)
target_sources(SonicatorTests PRIVATE TestPluginMatchUI.cpp)
target_sources(SonicatorTests PRIVATE TestMatchedDrag.cpp)
target_sources(SonicatorTests PRIVATE TestCloudSource.cpp)
target_sources(SonicatorTests PRIVATE TestCloudLayout.cpp)
target_sources(SonicatorTests PRIVATE TestCloudBuild.cpp)
target_sources(SonicatorTests PRIVATE TestHoverAudition.cpp)
target_sources(SonicatorTests PRIVATE TestCloudView.cpp)
target_sources(SonicatorTests PRIVATE TestCloudScreenshot.cpp)
# SONICATOR Play sampler plugin sources (PlayFactory.cpp stays out to avoid createPluginFilter clash).
target_sources(SonicatorTests PRIVATE
    TestPlayArticulation.cpp
    TestPlayEngine.cpp
    TestPlayStateAndPresets.cpp
    TestPlayUI.cpp
    ${CMAKE_SOURCE_DIR}/play/dsp/PlayAssetLoader.cpp
    ${CMAKE_SOURCE_DIR}/play/dsp/PlayEngine.cpp
    ${CMAKE_SOURCE_DIR}/play/state/PlayState.cpp
    ${CMAKE_SOURCE_DIR}/play/state/PlayPresetStore.cpp
    ${CMAKE_SOURCE_DIR}/play/ui/PlayKnob.cpp
    ${CMAKE_SOURCE_DIR}/play/ui/PlaySegmentedBar.cpp
    ${CMAKE_SOURCE_DIR}/play/ui/PlayPopover.cpp
    ${CMAKE_SOURCE_DIR}/play/ui/PlayEqPopover.cpp
    ${CMAKE_SOURCE_DIR}/play/ui/PlayModPopover.cpp
    ${CMAKE_SOURCE_DIR}/play/ui/PlayLfoPopover.cpp
    ${CMAKE_SOURCE_DIR}/play/ui/PlayWaveformStage.cpp
    ${CMAKE_SOURCE_DIR}/play/ui/PlayContextPanel.cpp
    ${CMAKE_SOURCE_DIR}/play/ui/PlayBrowserPanel.cpp
    ${CMAKE_SOURCE_DIR}/play/PlayProcessor.cpp
    ${CMAKE_SOURCE_DIR}/play/PlayEditor.cpp)
