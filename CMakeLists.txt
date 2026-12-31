cmake_minimum_required(VERSION 3.22)
project(RoaBeats VERSION 1.0.0)
set(CMAKE_CXX_STANDARD 17)
set(CMAKE_MSVC_RUNTIME_LIBRARY "MultiThreaded")
include(FetchContent)
FetchContent_Declare(JUCE GIT_REPOSITORY https://github.com/juce-framework/JUCE.git GIT_TAG 8.0.4 GIT_SHALLOW TRUE)
FetchContent_MakeAvailable(JUCE)
juce_add_plugin(RoaBeats PRODUCT_NAME "RoaBeats Trap RnB Boricua" COMPANY_NAME RoaBeats
  PLUGIN_MANUFACTURER_CODE Roab PLUGIN_CODE Trbg FORMATS VST3 Standalone
  IS_SYNTH TRUE NEEDS_MIDI_INPUT TRUE EDITOR_WANTS_KEYBOARD_FOCUS TRUE VST3_CATEGORIES Instrument Synth)
juce_add_binary_data(Fondo SOURCES fondo.jpg)
target_sources(RoaBeats PRIVATE Main.cpp)
target_compile_definitions(RoaBeats PUBLIC JUCE_WEB_BROWSER=0 JUCE_USE_CURL=0 JUCE_VST3_CAN_REPLACE_VST2=0)
target_link_libraries(RoaBeats PRIVATE Fondo juce::juce_audio_utils juce::juce_dsp PUBLIC juce::juce_recommended_config_flags)
