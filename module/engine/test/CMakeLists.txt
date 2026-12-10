juce_add_console_app(ilanaModuleEngineTest PRODUCT_NAME "ilanaModuleEngineTest")
target_sources(ilanaModuleEngineTest PRIVATE EngineTest.cpp)
target_link_libraries(ilanaModuleEngineTest PRIVATE ilanaModuleEngine)
ilana_big_stack (ilanaModuleEngineTest)

# Packs ilanaSynth's factory presets, converted, into module/presets/factory.zip
# (the regenerate steps are at the top of module/tools/PackFactoryPresets.cpp).
# Not part of the default build.
juce_add_console_app(ilmPackFactory PRODUCT_NAME "ilmPackFactory")
target_sources(ilmPackFactory PRIVATE "${PROJECT_SOURCE_DIR}/module/tools/PackFactoryPresets.cpp")
target_link_libraries(ilmPackFactory PRIVATE ilanaModuleEngine)
ilana_big_stack (ilmPackFactory)
set_target_properties(ilmPackFactory PROPERTIES EXCLUDE_FROM_ALL TRUE)
