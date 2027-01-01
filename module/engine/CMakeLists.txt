# ilanaModule engine (step 1): the headless runtime - catalog, patch format,
# PER NOTE / ONCE plan, cables - and its test. Needs no Faust. The box
# adapters call ilanaSynth's DSP; the library compiles only the DSP sources
# it uses, so the ilanaModule plugin can link it (the ilanaSynth engine
# libraries carry ilanaSynth's plugin defines).
#
# JUCE module sources travel to every target that links the modules; this
# library is told not to compile them (as cmake/engine does), the executable
# or plugin that links it does. (Source file properties are per directory.)
get_property(ilm_juce_modules GLOBAL PROPERTY _juce_module_names)
foreach (module IN LISTS ilm_juce_modules)
    get_target_property(module_sources ${module} INTERFACE_JUCE_MODULE_SOURCES)
    if (module_sources)
        set_source_files_properties(${module_sources} PROPERTIES HEADER_FILE_ONLY TRUE)
    endif()
endforeach()

set(ILANA_MODULE_ENGINE_SOURCES
    "${CMAKE_CURRENT_SOURCE_DIR}/Catalog.cpp"
    "${CMAKE_CURRENT_SOURCE_DIR}/Patch.cpp"
    "${CMAKE_CURRENT_SOURCE_DIR}/Snap.cpp"
    "${CMAKE_CURRENT_SOURCE_DIR}/Tables.cpp"
    "${CMAKE_CURRENT_SOURCE_DIR}/Modules.cpp"
    "${CMAKE_CURRENT_SOURCE_DIR}/Engine.cpp"
    "${CMAKE_CURRENT_SOURCE_DIR}/FxBoxes.cpp"
    "${CMAKE_CURRENT_SOURCE_DIR}/SynthBoxes.cpp"
    "${CMAKE_CURRENT_SOURCE_DIR}/SongBoxes.cpp"
    "${CMAKE_CURRENT_SOURCE_DIR}/ToolBoxes.cpp"
    "${CMAKE_CURRENT_SOURCE_DIR}/ShapeBoxes.cpp"
    "${CMAKE_CURRENT_SOURCE_DIR}/PhysicalBoxes.cpp"
    "${CMAKE_CURRENT_SOURCE_DIR}/SampleBoxes.cpp"
    "${CMAKE_CURRENT_SOURCE_DIR}/Capture.cpp"
    "${CMAKE_CURRENT_SOURCE_DIR}/Mutate.cpp"
    "${CMAKE_CURRENT_SOURCE_DIR}/GroupLibrary.cpp"
    "${CMAKE_CURRENT_SOURCE_DIR}/Sections.cpp"
    "${CMAKE_CURRENT_SOURCE_DIR}/ImportIlana.cpp"
    "${CMAKE_CURRENT_SOURCE_DIR}/Dx7Box.cpp"
    "${CMAKE_CURRENT_SOURCE_DIR}/LfoBox.cpp"
    "${CMAKE_CURRENT_SOURCE_DIR}/VectorBox.cpp"
    "${CMAKE_CURRENT_SOURCE_DIR}/ThrowBox.cpp"
    "${CMAKE_CURRENT_SOURCE_DIR}/VoiceParts.cpp"
    "${CMAKE_CURRENT_SOURCE_DIR}/WavetableBox.cpp"
    "${CMAKE_CURRENT_SOURCE_DIR}/compiler/Jit.cpp"
    "${CMAKE_CURRENT_SOURCE_DIR}/compiler/Split.cpp"
    "${CMAKE_CURRENT_SOURCE_DIR}/compiler/ModParts.cpp"
    "${PROJECT_SOURCE_DIR}/src/dsp/BuiltInTables.cpp"
    "${PROJECT_SOURCE_DIR}/src/dsp/WavetableDoc.cpp"
    "${PROJECT_SOURCE_DIR}/src/processor/Migrations.cpp"
    "${PROJECT_SOURCE_DIR}/src/processor/FxEngine.cpp"
    "${PROJECT_SOURCE_DIR}/src/processor/FxKnobGlide.cpp"
    "${PROJECT_SOURCE_DIR}/src/dsp/Wavetable.cpp"
    "${PROJECT_SOURCE_DIR}/src/dsp/TableFactory.cpp"
    "${PROJECT_SOURCE_DIR}/src/dsp/ModalPianoTable.cpp"
    "${PROJECT_SOURCE_DIR}/src/dsp/ModalEngineParts.cpp"
    "${PROJECT_SOURCE_DIR}/src/dsp/airwindows/Registry.cpp"
)
# The plugin compiles these itself (a static library after the plugin's
# shared code would leave JUCE symbols unresolved at link time).
set(ILANA_MODULE_ENGINE_SOURCES ${ILANA_MODULE_ENGINE_SOURCES} PARENT_SCOPE)
# ilanaSynth's processor header (the FX engine is nested in it) names the
# plugin; the plugin target defines this itself.
set_source_files_properties("${CMAKE_CURRENT_SOURCE_DIR}/FxBoxes.cpp" "${PROJECT_SOURCE_DIR}/src/processor/FxEngine.cpp"
    "${PROJECT_SOURCE_DIR}/src/processor/FxKnobGlide.cpp"
    "${CMAKE_CURRENT_SOURCE_DIR}/ImportIlana.cpp" "${PROJECT_SOURCE_DIR}/src/processor/Migrations.cpp"
    PROPERTIES COMPILE_DEFINITIONS "JucePlugin_Name=\"ilanaModule\"")
# The DX7's eight ROM banks (resources/dx7/rom*.syx), 4096 bytes of voices
# each after the 6-byte sysex header, as C arrays for the DX7 box.
set(ILM_DX7_BANKS "")
foreach (bank rom1a rom1b rom2a rom2b rom3a rom3b rom4a rom4b)
    set(bank_file "${PROJECT_SOURCE_DIR}/resources/dx7/${bank}.syx")
    file(READ "${bank_file}" bank_hex OFFSET 6 LIMIT 4096 HEX)
    string(REGEX REPLACE "([0-9a-f][0-9a-f])" "0x\\1," bank_hex "${bank_hex}")
    string(APPEND ILM_DX7_BANKS "{ ${bank_hex} },\n")
    set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${bank_file}")
endforeach()
file(CONFIGURE OUTPUT "${CMAKE_CURRENT_BINARY_DIR}/Dx7Banks.inc" CONTENT "${ILM_DX7_BANKS}")

add_library(ilanaModuleEngine STATIC ${ILANA_MODULE_ENGINE_SOURCES})
target_include_directories(ilanaModuleEngine PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}" "${PROJECT_SOURCE_DIR}/src")
target_include_directories(ilanaModuleEngine PRIVATE "${CMAKE_CURRENT_BINARY_DIR}")
target_compile_definitions(ilanaModuleEngine PUBLIC JUCE_WEB_BROWSER=0 JUCE_USE_CURL=0 JUCE_VST3_CAN_REPLACE_VST2=0)
target_link_libraries(ilanaModuleEngine PUBLIC
    juce::juce_dsp juce::juce_audio_formats juce::juce_audio_utils juce::juce_recommended_config_flags ilanaWavetables)
set_target_properties(ilanaModuleEngine PROPERTIES POSITION_INDEPENDENT_CODE ON)

# The compiler (step 2): libfaust, when ILANA_FAUST_DIR points at it (Linux:
# tools/module-proof/build-libfaust.sh; Windows: tools/module-proof/get-faust.ps1
# or the official Faust install). Without it split blocks report "no
# compiler in this build" and stay silent.
include("${PROJECT_SOURCE_DIR}/cmake/IlmFaust.cmake")
if (ILM_FAUST_FOUND)
    target_include_directories(ilanaModuleEngine PUBLIC "${ILANA_FAUST_INCLUDE}")
    target_compile_definitions(ilanaModuleEngine PUBLIC ILM_FAUST=1)
    target_link_libraries(ilanaModuleEngine PUBLIC ${ILANA_FAUST_LINK})
endif()

# The test lives in its own folder so JUCE's module sources compile there.
add_subdirectory(test)
