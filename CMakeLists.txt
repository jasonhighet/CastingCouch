cmake_minimum_required(VERSION 3.22)
set(CMAKE_POLICY_VERSION_MINIMUM "3.5" CACHE STRING "Minimum policy version" FORCE)

project(CastingCouch VERSION 1.0.0 LANGUAGES C CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

if(MSVC)
    add_compile_options(/MP /W3 /permissive- /EHsc /utf-8 /arch:AVX2 /fp:fast)
    add_compile_definitions(_CRT_SECURE_NO_WARNINGS NOMINMAX WIN32_LEAN_AND_MEAN)
endif()

include(FetchContent)

# 1. Fetch JUCE 8
FetchContent_Declare(
    JUCE
    GIT_REPOSITORY https://github.com/juce-framework/JUCE.git
    GIT_TAG        8.0.4
    GIT_SHALLOW    TRUE
)

# 2. Fetch Signalsmith Stretch (and its dependency signalsmith-linear)
FetchContent_Declare(
    signalsmith_linear
    GIT_REPOSITORY https://github.com/Signalsmith-Audio/linear.git
    GIT_TAG        main
    GIT_SHALLOW    TRUE
)

FetchContent_Declare(
    signalsmith_stretch
    GIT_REPOSITORY https://github.com/Signalsmith-Audio/signalsmith-stretch.git
    GIT_TAG        main
    GIT_SHALLOW    TRUE
)

# 3. Fetch SQLite3 Amalgamation
FetchContent_Declare(
    sqlite3_amalgamation
    URL https://www.sqlite.org/2024/sqlite-amalgamation-3460100.zip
    DOWNLOAD_EXTRACT_TIMESTAMP TRUE
)

# 4. Fetch Steinberg ASIO SDK for low-latency Focusrite / ASIO hardware support in Standalone
FetchContent_Declare(
    asio_sdk
    URL https://download.steinberg.net/sdk_downloads/ASIO-SDK_2.3.4_2025-10-15.zip
    DOWNLOAD_EXTRACT_TIMESTAMP TRUE
)

FetchContent_MakeAvailable(JUCE signalsmith_linear signalsmith_stretch sqlite3_amalgamation asio_sdk)

# Build SQLite3 static library with FTS5 and WAL enabled
add_library(sqlite3_static STATIC
    "${sqlite3_amalgamation_SOURCE_DIR}/sqlite3.c"
)
target_include_directories(sqlite3_static PUBLIC "${sqlite3_amalgamation_SOURCE_DIR}")
target_compile_definitions(sqlite3_static PUBLIC
    SQLITE_ENABLE_FTS5=1
    SQLITE_ENABLE_RTREE=1
    SQLITE_ENABLE_JSON1=1
    SQLITE_THREADSAFE=1
    SQLITE_DEFAULT_WAL_SYNCHRONOUS=1
    SQLITE_OMIT_LOAD_EXTENSION=1
)

# VST2: clean-room compatibility headers, not Steinberg's SDK (see third_party/README.md)
juce_set_vst2_sdk_path(${CMAKE_CURRENT_SOURCE_DIR}/third_party/vst2compat)

# Define the JUCE Plugin & Standalone targets
juce_add_plugin(CastingCouch
    COMPANY_NAME "CastingCouch Audio"
    BUNDLE_ID "com.castingcouchaudio.castingcouch"
    IS_SYNTH TRUE
    NEEDS_MIDI_INPUT TRUE
    NEEDS_MIDI_OUTPUT FALSE
    IS_MIDI_EFFECT FALSE
    EDITOR_WANTS_KEYBOARD_FOCUS TRUE
    COPY_PLUGIN_AFTER_BUILD FALSE
    PLUGIN_MANUFACTURER_CODE CCau
    PLUGIN_CODE CCst
    FORMATS VST VST3 Standalone
    VST2_CATEGORY kPlugCategSynth
    PRODUCT_NAME "CastingCouch"
)

juce_generate_juce_header(CastingCouch)

target_sources(CastingCouch
    PRIVATE
        Source/PluginProcessor.cpp
        Source/PluginProcessor.h
        Source/PluginEditor.cpp
        Source/PluginEditor.h
        Source/Metadata/SampleMetadata.h
        Source/Metadata/MetadataParser.cpp
        Source/Metadata/MetadataParser.h
        Source/Database/SampleDatabase.cpp
        Source/Database/SampleDatabase.h
        Source/Database/LibraryScanner.cpp
        Source/Database/LibraryScanner.h
        Source/Audio/SlotVoice.cpp
        Source/Audio/SlotVoice.h
        Source/Audio/MixerEngine.cpp
        Source/Audio/MixerEngine.h
        Source/Audio/StemSeparator.cpp
        Source/Audio/StemSeparator.h
        Source/Export/BounceExporter.cpp
        Source/Export/BounceExporter.h
        Source/UI/Theme.h
        Source/UI/BrowserTreeItems.cpp
        Source/UI/BrowserTreeItems.h
        Source/UI/BrowserComponent.cpp
        Source/UI/BrowserComponent.h
        Source/UI/MixerComponent.cpp
        Source/UI/MixerComponent.h
)

target_include_directories(CastingCouch
    PUBLIC
        "${asio_sdk_SOURCE_DIR}/common"
        "${asio_sdk_SOURCE_DIR}/ASIOSDK/common"
    PRIVATE
        Source
        "${signalsmith_stretch_SOURCE_DIR}"
        "${signalsmith_linear_SOURCE_DIR}"
        "${signalsmith_linear_SOURCE_DIR}/include"
)

target_compile_definitions(CastingCouch
    PUBLIC
        JUCE_ASIO=1
        JUCE_WASAPI=1
        JUCE_DIRECTSOUND=1
        JUCE_WEB_BROWSER=0
        JUCE_USE_CURL=0
        JUCE_VST3_CAN_REPLACE_VST2=0
        JUCE_USE_MP3AUDIOFORMAT=1
        JUCE_USE_WINDOWS_MEDIA_FORMAT=1
)

target_link_libraries(CastingCouch
    PRIVATE
        sqlite3_static
        juce::juce_audio_utils
        juce::juce_audio_processors
        juce::juce_audio_formats
        juce::juce_audio_devices
        juce::juce_audio_basics
        juce::juce_dsp
        juce::juce_gui_extra
        juce::juce_gui_basics
        juce::juce_graphics
        juce::juce_events
        juce::juce_data_structures
        juce::juce_core
    PUBLIC
        juce::juce_recommended_config_flags
        juce::juce_recommended_lto_flags
        juce::juce_recommended_warning_flags
)
