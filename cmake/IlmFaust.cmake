# libfaust for ilanaModule's compiler (step 2) and the step 0 proof.
# Sets ILM_FAUST_FOUND, ILANA_FAUST_INCLUDE, ILANA_FAUST_LINK.
#   Linux:   tools/module-proof/build-libfaust.sh  (builds ext/faust from source)
#   Windows: tools/build-module.ps1                 (the official Faust install, ext\faust-win)
#   macOS:   tools/build-module-mac.sh             (the official Faust dmg, ext/faust-mac)
# then configure with -DILANA_FAUST_DIR=<that folder>.
# No include_guard: the engine and the plugin are sibling folders and each
# needs these (plain, folder-scoped) variables. A global guard left the plugin
# without the compiler while the engine's tests had it.
set(ILANA_FAUST_DIR "" CACHE PATH "Faust install or source+build folder (has include/ or architecture/, and lib/)")
set(ILM_FAUST_FOUND FALSE)
if (ILANA_FAUST_DIR)
    find_path(ILANA_FAUST_INCLUDE faust/dsp/llvm-dsp.h
        HINTS "${ILANA_FAUST_DIR}/include" "${ILANA_FAUST_DIR}/architecture" NO_DEFAULT_PATH)
    find_library(ILANA_FAUST_LIB
        NAMES libfaustwithllvm.lib libfaust.lib libfaustwithllvm.a libfaust.a
        HINTS "${ILANA_FAUST_DIR}/lib" "${ILANA_FAUST_DIR}/build/lib" NO_DEFAULT_PATH)
endif()
if (ILANA_FAUST_INCLUDE AND ILANA_FAUST_LIB)
    set(ILM_FAUST_FOUND TRUE)
    set(ILANA_FAUST_LINK "${ILANA_FAUST_LIB}")
    if (APPLE)
        # The official dmg's lib/libfaustwithllvm.a: static, LLVM inside
        # (Faust's own static recipe links these system libraries with it).
        list(APPEND ILANA_FAUST_LINK m z curses xml2 "-framework CoreFoundation")
    elseif (WIN32)
        # The official package's lib/libfaustwithllvm.lib is static with LLVM
        # folded in, built /MD Release: build Release (or RelWithDebInfo).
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
    message(STATUS "ilanaModule compiler: libfaust ${ILANA_FAUST_LIB}")
else()
    message(STATUS "ilanaModule compiler: no libfaust (set ILANA_FAUST_DIR); split blocks will be silent")
endif()
