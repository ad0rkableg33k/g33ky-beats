cmake_minimum_required(VERSION 3.22)
set(CMAKE_OSX_DEPLOYMENT_TARGET "11.0" CACHE STRING "")
project(ViciousLogic VERSION 0.3.0)
set(CMAKE_CXX_STANDARD 17)

if(DEFINED JUCE_DIR_LOCAL)
  add_subdirectory(${JUCE_DIR_LOCAL} JUCE)
else()
  include(FetchContent)
  FetchContent_Declare(JUCE GIT_REPOSITORY https://github.com/juce-framework/JUCE.git GIT_TAG 8.0.4 GIT_SHALLOW TRUE)
  FetchContent_MakeAvailable(JUCE)
endif()

set(FORMATS VST3 Standalone)
if(APPLE)
  list(APPEND FORMATS AU)
endif()

juce_add_plugin(ViciousLogic
  PRODUCT_NAME "Vicious Logic"
  COMPANY_NAME "G33KY Dragon"
  PLUGIN_MANUFACTURER_CODE Ad0k
  PLUGIN_CODE Vlgc
  AU_MAIN_TYPE kAudioUnitType_Effect
  FORMATS ${FORMATS})

juce_add_binary_data(ViciousAssets SOURCES plugins/vicious/assets/logo_plugin.png)
target_sources(ViciousLogic PRIVATE plugins/vicious/Source/Plugin.cpp)
target_compile_definitions(ViciousLogic PUBLIC JUCE_WEB_BROWSER=0 JUCE_USE_CURL=0 JUCE_VST3_CAN_REPLACE_VST2=0 JUCE_DISPLAY_SPLASH_SCREEN=0)
target_link_libraries(ViciousLogic PRIVATE ViciousAssets juce::juce_audio_utils juce::juce_dsp
  PUBLIC juce::juce_recommended_config_flags juce::juce_recommended_warning_flags)

juce_add_plugin(ViciousDrums
  PRODUCT_NAME "Drumpster Logic"
  COMPANY_NAME "G33KY Dragon"
  PLUGIN_MANUFACTURER_CODE Ad0k
  PLUGIN_CODE Vdrm
  IS_SYNTH TRUE
  NEEDS_MIDI_INPUT TRUE
  AU_MAIN_TYPE kAudioUnitType_MusicDevice
  FORMATS ${FORMATS})

juce_add_binary_data(DrumpsterAssets SOURCES plugins/drumpster/assets/drumpster_plugin.png)
target_sources(ViciousDrums PRIVATE plugins/drumpster/Source/Drums.cpp)
target_compile_definitions(ViciousDrums PUBLIC JUCE_WEB_BROWSER=0 JUCE_USE_CURL=0 JUCE_VST3_CAN_REPLACE_VST2=0 JUCE_DISPLAY_SPLASH_SCREEN=0)
target_link_libraries(ViciousDrums PRIVATE DrumpsterAssets juce::juce_audio_utils
  PUBLIC juce::juce_recommended_config_flags juce::juce_recommended_warning_flags)

juce_add_binary_data(GeekyAssets SOURCES plugins/geeky/assets/geeky_plugin.png)
juce_add_plugin(G33KYLogic
  PRODUCT_NAME "G33KY Logic"
  COMPANY_NAME "G33KY Dragon"
  PLUGIN_MANUFACTURER_CODE Ad0k
  PLUGIN_CODE Gkyl
  IS_SYNTH FALSE
  IS_MIDI_EFFECT TRUE
  NEEDS_MIDI_INPUT TRUE
  NEEDS_MIDI_OUTPUT TRUE
  AU_MAIN_TYPE kAudioUnitType_MIDIProcessor
  FORMATS ${FORMATS})

target_sources(G33KYLogic PRIVATE plugins/geeky/Source/Geeky.cpp)
target_include_directories(G33KYLogic PRIVATE shared)
target_compile_definitions(G33KYLogic PUBLIC JUCE_WEB_BROWSER=0 JUCE_USE_CURL=0 JUCE_VST3_CAN_REPLACE_VST2=0 JUCE_DISPLAY_SPLASH_SCREEN=0)
target_link_libraries(G33KYLogic PRIVATE GeekyAssets juce::juce_audio_utils
  PUBLIC juce::juce_recommended_config_flags juce::juce_recommended_warning_flags)

# Same engine, plus a built-in preview sound: an instrument you can hear without any other synth.
juce_add_plugin(G33KYLogicSynth
  PRODUCT_NAME "G33KY Logic Synth"
  COMPANY_NAME "G33KY Dragon"
  PLUGIN_MANUFACTURER_CODE Ad0k
  PLUGIN_CODE Gkys
  IS_SYNTH TRUE
  NEEDS_MIDI_INPUT TRUE
  AU_MAIN_TYPE kAudioUnitType_MusicDevice
  FORMATS ${FORMATS})

target_sources(G33KYLogicSynth PRIVATE plugins/geeky/Source/Geeky.cpp)
target_include_directories(G33KYLogicSynth PRIVATE shared)
target_compile_definitions(G33KYLogicSynth PUBLIC GL_SYNTH=1 JUCE_WEB_BROWSER=0 JUCE_USE_CURL=0 JUCE_VST3_CAN_REPLACE_VST2=0 JUCE_DISPLAY_SPLASH_SCREEN=0)
target_link_libraries(G33KYLogicSynth PRIVATE GeekyAssets juce::juce_audio_utils
  PUBLIC juce::juce_recommended_config_flags juce::juce_recommended_warning_flags)

# Faded Logic: vocal tuning, harmony and doubler (audio effect)
juce_add_binary_data(FadedAssets SOURCES plugins/faded/assets/faded_logic.png)
juce_add_plugin(FadedLogic
  PRODUCT_NAME "Faded Logic"
  COMPANY_NAME "G33KY Dragon"
  PLUGIN_MANUFACTURER_CODE Ad0k
  PLUGIN_CODE Fdlg
  IS_SYNTH FALSE
  NEEDS_MIDI_INPUT FALSE
  NEEDS_MIDI_OUTPUT FALSE
  IS_MIDI_EFFECT FALSE
  FORMATS ${FORMATS})

target_sources(FadedLogic PRIVATE plugins/faded/Source/Faded.cpp)
target_include_directories(FadedLogic PRIVATE shared)
target_compile_definitions(FadedLogic PUBLIC JUCE_WEB_BROWSER=0 JUCE_USE_CURL=0 JUCE_VST3_CAN_REPLACE_VST2=0 JUCE_DISPLAY_SPLASH_SCREEN=0)
target_link_libraries(FadedLogic PRIVATE FadedAssets juce::juce_audio_utils
  PUBLIC juce::juce_recommended_config_flags juce::juce_recommended_warning_flags)

# Ca$per Logic: 808 and heavy bass synth (processor and generic editor for now)
juce_add_binary_data(CasperAssets SOURCES plugins/casper/assets/casper_logo.png)

juce_add_plugin(CasperLogic
  PRODUCT_NAME "Ca$per Logic"
  COMPANY_NAME "G33KY Dragon"
  PLUGIN_MANUFACTURER_CODE Ad0k
  PLUGIN_CODE Cspr
  IS_SYNTH TRUE
  NEEDS_MIDI_INPUT TRUE
  AU_MAIN_TYPE kAudioUnitType_MusicDevice
  FORMATS ${FORMATS})

target_sources(CasperLogic PRIVATE plugins/casper/Source/Plugin.cpp)
target_include_directories(CasperLogic PRIVATE plugins/casper/Source)
target_compile_definitions(CasperLogic PUBLIC JUCE_WEB_BROWSER=0 JUCE_USE_CURL=0 JUCE_VST3_CAN_REPLACE_VST2=0 JUCE_DISPLAY_SPLASH_SCREEN=0)
target_link_libraries(CasperLogic PRIVATE CasperAssets juce::juce_audio_utils
  PUBLIC juce::juce_recommended_config_flags juce::juce_recommended_warning_flags)
