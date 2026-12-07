# ilanaModule step 0 proof plugin + bench. Needs libfaust with the
# interpreter and LLVM backends:
#   Linux:   tools/module-proof/build-libfaust.sh  (builds ext/faust from source)
#   Windows: tools/module-proof/get-faust.ps1      (the official Faust install)
# then: cmake -B build -DILANA_MODULE_PROOF=ON -DILANA_FAUST_DIR=<that folder>

set(ILANA_FAUST_DIR "" CACHE PATH "Faust install or source+build folder (has include/ or architecture/, and lib/)")

find_path(ILANA_FAUST_INCLUDE faust/dsp/llvm-dsp.h
    HINTS "${ILANA_FAUST_DIR}/include" "${ILANA_FAUST_DIR}/architecture" NO_DEFAULT_PATH)
find_library(ILANA_FAUST_LIB
    NAMES libfaustwithllvm.lib libfaust.lib libfaustwithllvm.a libfaust.a
    HINTS "${ILANA_FAUST_DIR}/lib" "${ILANA_FAUST_DIR}/build/lib" NO_DEFAULT_PATH)
if (NOT ILANA_FAUST_INCLUDE OR NOT ILANA_FAUST_LIB)
    message(FATAL_ERROR "ILANA_MODULE_PROOF: libfaust not found under ILANA_FAUST_DIR='${ILANA_FAUST_DIR}' "
                        "(include: ${ILANA_FAUST_INCLUDE}, lib: ${ILANA_FAUST_LIB})")
endif()
message(STATUS "ilanaModule proof: libfaust ${ILANA_FAUST_LIB}")

set(ILANA_FAUST_LINK "${ILANA_FAUST_LIB}")
if (WIN32)
    # The official Windows package's lib/libfaustwithllvm.lib (2.95.5) is
    # static with LLVM folded in, built /MD Release (checked: every object says
    # RuntimeLibrary=MD_DynamicRelease), the same runtime as JUCE's defaults.
    # So build this target Release (RelWithDebInfo also works); Debug won't link.
    list(APPEND ILANA_FAUST_LINK psapi shell32 ole32 uuid advapi32 ws2_32 ntdll version)
else()
    # A source build links LLVM separately (shared libLLVM).
    find_program(ILANA_LLVM_CONFIG NAMES llvm-config-18 llvm-config)
    if (ILANA_LLVM_CONFIG)
        execute_process(COMMAND "${ILANA_LLVM_CONFIG}" --ldflags OUTPUT_VARIABLE llvm_ldflags OUTPUT_STRIP_TRAILING_WHITESPACE)
        execute_process(COMMAND "${ILANA_LLVM_CONFIG}" --libs OUTPUT_VARIABLE llvm_libs OUTPUT_STRIP_TRAILING_WHITESPACE)
        separate_arguments(llvm_ldflags)
        separate_arguments(llvm_libs)
        list(APPEND ILANA_FAUST_LINK ${llvm_ldflags} ${llvm_libs})
    endif()
    list(APPEND ILANA_FAUST_LINK pthread dl)
endif()

juce_add_plugin(ilanaModuleProof
    COMPANY_NAME "Ilana Audio"
    BUNDLE_ID "com.ilanaaudio.ilanamoduleproof"
    PLUGIN_MANUFACTURER_CODE Ilan
    PLUGIN_CODE Ilmp
    FORMATS VST3 Standalone
    PRODUCT_NAME "ilanaModule Proof"
    DESCRIPTION "ilanaModule step 0: runtime Faust compile, MIDI out, multi-out"
    IS_SYNTH TRUE
    NEEDS_MIDI_INPUT TRUE
    NEEDS_MIDI_OUTPUT TRUE
    IS_MIDI_EFFECT FALSE
    EDITOR_WANTS_KEYBOARD_FOCUS TRUE
    COPY_PLUGIN_AFTER_BUILD FALSE
    VST3_CATEGORIES Instrument Synth
)
target_sources(ilanaModuleProof PRIVATE ProofProcessor.cpp)
target_include_directories(ilanaModuleProof PRIVATE "${ILANA_FAUST_INCLUDE}")
target_compile_definitions(ilanaModuleProof PUBLIC
    JUCE_WEB_BROWSER=0 JUCE_USE_CURL=0 JUCE_VST3_CAN_REPLACE_VST2=0 JUCE_DISPLAY_SPLASH_SCREEN=0)
target_link_libraries(ilanaModuleProof
    PRIVATE juce::juce_audio_utils ${ILANA_FAUST_LINK}
    PUBLIC juce::juce_recommended_config_flags)

add_executable(ilanaModuleProofBench ProofBench.cpp)
target_compile_features(ilanaModuleProofBench PRIVATE cxx_std_20)
target_include_directories(ilanaModuleProofBench PRIVATE "${ILANA_FAUST_INCLUDE}")
target_link_libraries(ilanaModuleProofBench PRIVATE ${ILANA_FAUST_LINK})

# Host test: drives the processor (compile swap, MIDI out, OUT 2, errors).
juce_add_console_app(ilanaModuleProofTest PRODUCT_NAME "ilanaModuleProofTest")
target_sources(ilanaModuleProofTest PRIVATE ProofTest.cpp ProofProcessor.cpp)
target_include_directories(ilanaModuleProofTest PRIVATE "${ILANA_FAUST_INCLUDE}")
target_compile_definitions(ilanaModuleProofTest PRIVATE JUCE_WEB_BROWSER=0 JUCE_USE_CURL=0 JUCE_MODAL_LOOPS_PERMITTED=1)
target_link_libraries(ilanaModuleProofTest
    PRIVATE juce::juce_audio_utils ${ILANA_FAUST_LINK}
    PUBLIC juce::juce_recommended_config_flags)
