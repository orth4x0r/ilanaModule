# ilanaModule the plugin (step 1, slice 2): the processor holding the patch
# and the engine, and the canvas editor. VST3 + Standalone, Windows first.

set(ILANA_MODULE_UI_SOURCES
    "${CMAKE_CURRENT_SOURCE_DIR}/ModuleProcessor.cpp"
    "${CMAKE_CURRENT_SOURCE_DIR}/ModuleEditor.cpp"
    "${CMAKE_CURRENT_SOURCE_DIR}/Canvas.cpp"
    "${CMAKE_CURRENT_SOURCE_DIR}/BoxView.cpp"
    "${CMAKE_CURRENT_SOURCE_DIR}/BoxFiles.cpp"
    "${CMAKE_CURRENT_SOURCE_DIR}/CardPlan.cpp"
    "${CMAKE_CURRENT_SOURCE_DIR}/SnapCanvas.cpp"
    "${CMAKE_CURRENT_SOURCE_DIR}/CodePanel.cpp"
    "${CMAKE_CURRENT_SOURCE_DIR}/McpServer.cpp"
    "${CMAKE_CURRENT_SOURCE_DIR}/ClaudeChat.cpp"
    "${CMAKE_CURRENT_SOURCE_DIR}/BoxPictures.cpp"
    "${CMAKE_CURRENT_SOURCE_DIR}/FxPicture.cpp"
    "${CMAKE_CURRENT_SOURCE_DIR}/GroupView.cpp"
    "${CMAKE_CURRENT_SOURCE_DIR}/LibraryPopup.cpp"
    "${CMAKE_CURRENT_SOURCE_DIR}/ScenesPanel.cpp"
    "${CMAKE_CURRENT_SOURCE_DIR}/PerformView.cpp"
    "${CMAKE_CURRENT_SOURCE_DIR}/MutatePanel.cpp"
    "${CMAKE_CURRENT_SOURCE_DIR}/CableToolsPanel.cpp"
    "${CMAKE_CURRENT_SOURCE_DIR}/PresetLibrary.cpp"
    "${CMAKE_CURRENT_SOURCE_DIR}/PresetBar.cpp"
    "${CMAKE_CURRENT_SOURCE_DIR}/PresetBrowser.cpp"
)

# The factory patches: ilanaSynth's factory presets, converted (module/presets/factory.zip,
# made by ilmPackFactory: the steps are at the top of module/tools/PackFactoryPresets.cpp).
juce_add_binary_data(ilanaModulePresets
    HEADER_NAME ModulePresetData.h
    NAMESPACE ModulePresetData
    SOURCES "${PROJECT_SOURCE_DIR}/module/presets/factory.zip")

# ilanaSynth's FX pictures include its processor header, which names the plugin.
set_source_files_properties("${CMAKE_CURRENT_SOURCE_DIR}/FxPicture.cpp" PROPERTIES COMPILE_DEFINITIONS "JucePlugin_Name=\"ilanaModule\"")

# Roadmap step 5: AU too on macOS (Logic, GarageBand), as ilanaSynth.
if (APPLE)
    set(ILANA_MODULE_FORMATS VST3 AU Standalone)
else()
    set(ILANA_MODULE_FORMATS VST3 Standalone)
endif()

juce_add_plugin(ilanaModule
    COMPANY_NAME "Ilana Audio"
    BUNDLE_ID "com.ilanaaudio.ilanamodule"
    PLUGIN_MANUFACTURER_CODE Ilan
    PLUGIN_CODE Ilmd
    FORMATS ${ILANA_MODULE_FORMATS}
    PRODUCT_NAME "ilanaModule"
    DESCRIPTION "ilanaModule: ilanaSynth's modules on a canvas"
    IS_SYNTH TRUE
    NEEDS_MIDI_INPUT TRUE
    NEEDS_MIDI_OUTPUT TRUE
    IS_MIDI_EFFECT FALSE
    EDITOR_WANTS_KEYBOARD_FOCUS TRUE
    COPY_PLUGIN_AFTER_BUILD FALSE
    MICROPHONE_PERMISSION_ENABLED TRUE
    MICROPHONE_PERMISSION_TEXT "ilanaModule processes the audio input through its Audio In box."
    VST3_CATEGORIES Instrument Synth
)
target_sources(ilanaModule PRIVATE ${ILANA_MODULE_UI_SOURCES} ${ILANA_MODULE_ENGINE_SOURCES})
target_include_directories(ilanaModule PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}" "${PROJECT_SOURCE_DIR}/module/engine" "${PROJECT_BINARY_DIR}/module/engine" "${PROJECT_SOURCE_DIR}/src")
target_compile_definitions(ilanaModule PUBLIC JUCE_DISPLAY_SPLASH_SCREEN=0 JUCE_WEB_BROWSER=0 JUCE_USE_CURL=0 JUCE_VST3_CAN_REPLACE_VST2=0)
target_link_libraries(ilanaModule
    PRIVATE ilanaFonts ilanaWavetables ilanaModulePresets juce::juce_dsp juce::juce_audio_formats juce::juce_audio_utils juce::juce_gui_extra
    PUBLIC juce::juce_recommended_config_flags)
include("${PROJECT_SOURCE_DIR}/cmake/IlmFaust.cmake")
if (ILM_FAUST_FOUND) # the compiler (module/engine/compiler)
    target_include_directories(ilanaModule PRIVATE "${ILANA_FAUST_INCLUDE}")
    target_compile_definitions(ilanaModule PRIVATE ILM_FAUST=1)
    target_link_libraries(ilanaModule PRIVATE ${ILANA_FAUST_LINK})
elseif (ILANA_FAUST_DIR) # asked for: never build a plugin quietly without it
    message(FATAL_ERROR "ilanaModule: ILANA_FAUST_DIR is '${ILANA_FAUST_DIR}' but the plugin would get no compiler "
                        "(include: ${ILANA_FAUST_INCLUDE}, lib: ${ILANA_FAUST_LIB})")
endif()

# The test: the processor and the canvas headless (gestures, undo, state),
# and PNG pictures of the window: ilanaModuleUiTest [picture folder].
juce_add_console_app(ilanaModuleUiTest PRODUCT_NAME "ilanaModuleUiTest")
target_sources(ilanaModuleUiTest PRIVATE UiTest.cpp ${ILANA_MODULE_UI_SOURCES})
target_include_directories(ilanaModuleUiTest PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}")
target_compile_definitions(ilanaModuleUiTest PRIVATE JUCE_MODAL_LOOPS_PERMITTED=1 JucePlugin_Name="ilanaModule")
target_link_libraries(ilanaModuleUiTest PRIVATE ilanaModuleEngine ilanaFonts ilanaModulePresets juce::juce_gui_extra juce::juce_audio_processors)
ilana_big_stack (ilanaModuleUiTest)

# The built VST3 in a small host: ilanaModulePluginTest <ilanaModule.vst3>.
# Links none of ilanaModule's own code, so it tests what the plugin was built with.
juce_add_console_app(ilanaModulePluginTest PRODUCT_NAME "ilanaModulePluginTest")
target_sources(ilanaModulePluginTest PRIVATE PluginTest.cpp)
target_compile_definitions(ilanaModulePluginTest PRIVATE JUCE_WEB_BROWSER=0 JUCE_USE_CURL=0 JUCE_PLUGINHOST_VST3=1 JUCE_MODAL_LOOPS_PERMITTED=1)
target_link_libraries(ilanaModulePluginTest PRIVATE juce::juce_audio_processors juce::juce_recommended_config_flags)

# Dev tool: Freeze / Export, patch by patch (FreezeTest.cpp).
juce_add_console_app(ilanaModuleFreezeTest PRODUCT_NAME "ilanaModuleFreezeTest")
target_sources(ilanaModuleFreezeTest PRIVATE FreezeTest.cpp ${ILANA_MODULE_UI_SOURCES})
target_include_directories(ilanaModuleFreezeTest PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}")
target_compile_definitions(ilanaModuleFreezeTest PRIVATE JUCE_MODAL_LOOPS_PERMITTED=1 JucePlugin_Name="ilanaModule")
target_link_libraries(ilanaModuleFreezeTest PRIVATE ilanaModuleEngine ilanaFonts ilanaModulePresets juce::juce_gui_extra juce::juce_audio_processors)
ilana_big_stack (ilanaModuleFreezeTest)
set_target_properties(ilanaModuleFreezeTest PROPERTIES EXCLUDE_FROM_ALL TRUE)
