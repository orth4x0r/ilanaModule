# ilanaModule engine (step 1, slice 1): the headless runtime - catalog, patch
# format, PER NOTE / ONCE plan, cables - and its test. Needs no Faust. The box
# adapters call ilanaSynth's DSP, so it links the test engine library (the
# DSP sources; JUCE modules come with it). The plugin target (slice 2) will
# link a non-test flavour.

add_library(ilanaModuleEngine STATIC
    Catalog.cpp
    Patch.cpp
    Tables.cpp
    Modules.cpp
    Engine.cpp
)
target_include_directories(ilanaModuleEngine PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}")
target_link_libraries(ilanaModuleEngine PUBLIC ilanaEngineTest)
set_target_properties(ilanaModuleEngine PROPERTIES POSITION_INDEPENDENT_CODE ON)

juce_add_console_app(ilanaModuleEngineTest PRODUCT_NAME "ilanaModuleEngineTest")
target_sources(ilanaModuleEngineTest PRIVATE EngineTest.cpp)
target_link_libraries(ilanaModuleEngineTest PRIVATE ilanaModuleEngine)
ilana_big_stack (ilanaModuleEngineTest)
