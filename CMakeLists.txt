cmake_minimum_required(VERSION 3.22)

set(CMAKE_OSX_ARCHITECTURES "arm64;x86_64" CACHE STRING "")
set(CMAKE_OSX_DEPLOYMENT_TARGET "10.13" CACHE STRING "")

# ONIRIQUE ONECOMP : la plateforme de compression d'ONIRIQUE (styles F76, L2A et nouveaux moteurs, chaîne de compresseurs,
# character, sidechain par module). Phase 2 : les moteurs F76 et L2A dans l'interface commune, bancs de nul.
set(SOLO_TARGET OniriqueOneComp)
set(SOLO_PRODUCT "ONIRIQUE ONECOMP")
set(SOLO_CODE Oocp)

project(${SOLO_TARGET} VERSION 1.0.0 LANGUAGES C CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

include(FetchContent)
FetchContent_Declare(
    JUCE
    GIT_REPOSITORY https://github.com/juce-framework/JUCE.git
    GIT_TAG        8.0.6
    GIT_SHALLOW    ON)
FetchContent_MakeAvailable(JUCE)

option(ONECOMP_TESTS "Compiler les bancs" ON)

# Bancs : NUL contre F76 et L2A d'origine (Source/dsp/legacy, figés), ajouts de ONECOMP
if(ONECOMP_TESTS)
    juce_add_console_app(NullBench PRODUCT_NAME "NullBench")
    target_sources(NullBench PRIVATE Tests/NullBench.cpp)
    target_include_directories(NullBench PRIVATE Source Source/dsp)
    target_compile_definitions(NullBench PRIVATE JUCE_WEB_BROWSER=0 JUCE_USE_CURL=0)
    if(MSVC)
        target_compile_options(NullBench PRIVATE /utf-8)
    endif()
    target_link_libraries(NullBench PRIVATE juce::juce_audio_basics juce::juce_audio_formats juce::juce_recommended_config_flags)
endif()

if(ONECOMP_TESTS)
    juce_add_console_app(StyleBench PRODUCT_NAME "StyleBench")
    target_sources(StyleBench PRIVATE Tests/StyleBench.cpp)
    target_include_directories(StyleBench PRIVATE Source Source/dsp)
    target_compile_definitions(StyleBench PRIVATE JUCE_WEB_BROWSER=0 JUCE_USE_CURL=0)
    if(MSVC)
        target_compile_options(StyleBench PRIVATE /utf-8)
    endif()
    target_link_libraries(StyleBench PRIVATE juce::juce_audio_basics juce::juce_recommended_config_flags)
endif()

if(ONECOMP_TESTS)
    juce_add_console_app(CharacterBench PRODUCT_NAME "CharacterBench")
    target_sources(CharacterBench PRIVATE Tests/CharacterBench.cpp)
    target_include_directories(CharacterBench PRIVATE Source Source/dsp)
    target_compile_definitions(CharacterBench PRIVATE JUCE_WEB_BROWSER=0 JUCE_USE_CURL=0)
    if(MSVC)
        target_compile_options(CharacterBench PRIVATE /utf-8)
    endif()
    target_link_libraries(CharacterBench PRIVATE juce::juce_audio_basics juce::juce_recommended_config_flags)
endif()

if(ONECOMP_TESTS)
    juce_add_console_app(ChainBench PRODUCT_NAME "ChainBench")
    target_sources(ChainBench PRIVATE Tests/ChainBench.cpp)
    target_include_directories(ChainBench PRIVATE Source Source/dsp)
    target_compile_definitions(ChainBench PRIVATE JUCE_WEB_BROWSER=0 JUCE_USE_CURL=0)
    if(MSVC)
        target_compile_options(ChainBench PRIVATE /utf-8)
    endif()
    target_link_libraries(ChainBench PRIVATE juce::juce_dsp juce::juce_audio_basics juce::juce_recommended_config_flags)
endif()

    target_link_libraries(Diag PRIVATE juce::juce_dsp juce::juce_audio_basics juce::juce_recommended_config_flags)
endif()
