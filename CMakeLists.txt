cmake_minimum_required(VERSION 3.22)

set(CMAKE_OSX_ARCHITECTURES "arm64;x86_64" CACHE STRING "")
set(CMAKE_OSX_DEPLOYMENT_TARGET "10.13" CACHE STRING "")

# ONIRIQUE ONECOMP : la plateforme de compression d'ONIRIQUE (styles F76, L2A et nouveaux moteurs, chaîne de compresseurs,
# character, sidechain par module). Phase 2 : les moteurs F76 et L2A dans l'interface commune, bancs de nul.
set(SOLO_TARGET OniriqueOneComp)
set(SOLO_PRODUCT "ONIRIQUE ONECOMP")
set(SOLO_CODE Oocp)

project(${SOLO_TARGET} VERSION 1.0.0 LANGUAGES C CXX)

# Windows : le runtime C++ À L'INTÉRIEUR du plugin (/MT). Sinon le plugin utilise le MSVCP140.dll déjà chargé par le
# DAW ; s'il est plus ancien que le compilateur (Cubase), le plugin plante au scan et finit sur la liste de blocage.
set(CMAKE_MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

include(FetchContent)
FetchContent_Declare(
    JUCE
    GIT_REPOSITORY https://github.com/juce-framework/JUCE.git
    GIT_TAG        8.0.6
    GIT_SHALLOW    ON)
FetchContent_MakeAvailable(JUCE)


option(SOLO_LICENCE "Brancher la licence ONIRIQUE" ON)
option(ONIRIQUE_UI_TEST "Build de captures et de démo" OFF)

set(SOLO_FONTS License/Fonts/Unbounded800.ttf License/Fonts/HankenGrotesk600.ttf
               License/Fonts/JetBrainsMono500.ttf License/Fonts/JetBrainsMono600.ttf)

set(SOLO_FORMATS VST3)
if(APPLE)
    list(APPEND SOLO_FORMATS AU)
endif()

# AAX (Pro Tools) : seulement si on le demande (cmake -DONIRIQUE_AAX=ON), avec le SDK AAX embarqué par JUCE.
# Pro Tools n'ouvre le .aaxplugin qu'une fois signé avec les outils PACE.
option(ONIRIQUE_AAX "Compiler aussi le format AAX" OFF)
if(ONIRIQUE_AAX)
    list(APPEND SOLO_FORMATS AAX)
endif()

juce_add_plugin(${SOLO_TARGET}
    COMPANY_NAME                Onirique
    PLUGIN_MANUFACTURER_CODE    Onir
    PLUGIN_CODE                 ${SOLO_CODE}
    FORMATS                     ${SOLO_FORMATS}
    AU_MAIN_TYPE                kAudioUnitType_Effect
    PRODUCT_NAME                "${SOLO_PRODUCT}"
    IS_SYNTH                    FALSE
    NEEDS_MIDI_INPUT            TRUE
    NEEDS_MIDI_OUTPUT           FALSE
    IS_MIDI_EFFECT              FALSE
    VST3_CATEGORIES             Fx Dynamics
    COPY_PLUGIN_AFTER_BUILD     FALSE)

target_sources(${SOLO_TARGET} PRIVATE
    Source/PluginProcessor.cpp
    Source/PluginEditor.cpp)

juce_add_binary_data(SoloAssets SOURCES Resources/logo.png)
set_target_properties(SoloAssets PROPERTIES POSITION_INDEPENDENT_CODE TRUE)

target_include_directories(${SOLO_TARGET} PRIVATE Source Source/dsp ${CMAKE_CURRENT_SOURCE_DIR})

if(SOLO_LICENCE)
    include(License/OniriqueLicense.cmake)
    onirique_add_license(${SOLO_TARGET})
    target_compile_definitions(${SOLO_TARGET} PRIVATE SOLO_LICENCE=1)
else()
    juce_add_binary_data(SoloLicenseData HEADER_NAME OniriqueLicenseData.h NAMESPACE OniriqueLicenseData SOURCES ${SOLO_FONTS})
    set_target_properties(SoloLicenseData PROPERTIES POSITION_INDEPENDENT_CODE TRUE)
    target_link_libraries(${SOLO_TARGET} PRIVATE SoloLicenseData)
    target_compile_definitions(${SOLO_TARGET} PRIVATE SOLO_LICENCE=0)
endif()

if(ONIRIQUE_UI_TEST)
    target_compile_definitions(${SOLO_TARGET} PRIVATE ONIRIQUE_UI_TEST=1)
endif()

target_compile_definitions(${SOLO_TARGET} PUBLIC
    JUCE_WEB_BROWSER=0
    JUCE_USE_CURL=0
    JUCE_VST3_CAN_REPLACE_VST2=0
    JUCE_DISPLAY_SPLASH_SCREEN=0)

if(MSVC)
    target_compile_options(${SOLO_TARGET} PRIVATE /utf-8)
endif()
if(APPLE)
    target_compile_definitions(${SOLO_TARGET} PUBLIC JUCE_COREGRAPHICS_RENDER_WITH_MULTIPLE_PAINT_CALLS=1)
endif()

target_link_libraries(${SOLO_TARGET}
    PRIVATE
        juce::juce_audio_utils
        juce::juce_dsp
        SoloAssets
    PUBLIC
        juce::juce_recommended_config_flags
        juce::juce_recommended_lto_flags
        juce::juce_recommended_warning_flags)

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
