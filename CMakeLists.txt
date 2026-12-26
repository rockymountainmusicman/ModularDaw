cmake_minimum_required(VERSION 3.22)

project(ModularDAW VERSION 0.4.2 LANGUAGES C CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

# Windows: the C++ runtime built into the programs, so they run on any PC without installing Microsoft's runtime first
set(CMAKE_MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")

option(MDAW_BUILD_APP "Build the standalone app (fetches JUCE)" ON)

# ---- engine tests and bench (no JUCE needed) ----
enable_testing()
find_package(Threads REQUIRED)
add_executable(GraphTest tests/GraphTest.cpp)
target_link_libraries(GraphTest PRIVATE Threads::Threads)
target_include_directories(GraphTest PRIVATE Source tests)
add_test(NAME GraphTest COMMAND GraphTest)

add_executable(RadioAmpTest tests/RadioAmpTest.cpp)   # the Telefunken radio amplifier
add_test(NAME RadioAmpTest COMMAND RadioAmpTest)

add_executable(StripTest tests/StripTest.cpp)
target_include_directories(StripTest PRIVATE Source)
add_test(NAME StripTest COMMAND StripTest)
if(MSVC)
    target_compile_definitions(StripTest PRIVATE _USE_MATH_DEFINES)
endif()

# the U47 microphone amplifier as an output stage
add_executable(U47AmpTest tests/U47AmpTest.cpp)
target_include_directories(U47AmpTest PRIVATE Source)
add_test(NAME U47AmpTest COMMAND U47AmpTest)

add_executable(ConsoleBench bench/ConsoleBench.cpp)
target_include_directories(ConsoleBench PRIVATE Source)
target_link_libraries(ConsoleBench PRIVATE Threads::Threads)
if(NOT MSVC)
    target_compile_options(ConsoleBench PRIVATE -O2)
else()
    target_compile_definitions(ConsoleBench PRIVATE _USE_MATH_DEFINES)
endif()

if(NOT MDAW_BUILD_APP)
    return()
endif()

# ---- standalone app ----
include(FetchContent)
FetchContent_Declare(
    JUCE
    GIT_REPOSITORY https://github.com/juce-framework/JUCE.git
    GIT_TAG 8.0.12
    GIT_SHALLOW ON)
FetchContent_MakeAvailable(JUCE)

# NeuralAmpModelerCore for the NAM insert (pinned; only its Eigen submodule is needed). Same setup as The Workshop.
FetchContent_Declare(NeuralAmpModelerCore
    GIT_REPOSITORY https://github.com/sdatkinson/NeuralAmpModelerCore.git
    GIT_TAG 98e6836298529c130241c3a54fc990a2c841f3ec
    GIT_SUBMODULES Dependencies/eigen)
FetchContent_GetProperties(NeuralAmpModelerCore)
if(NOT neuralampmodelercore_POPULATED)
    FetchContent_Populate(NeuralAmpModelerCore)
endif()
file(GLOB_RECURSE NAM_CORE_SRC ${neuralampmodelercore_SOURCE_DIR}/NAM/*.cpp)
add_library(nam_core OBJECT ${NAM_CORE_SRC})
target_include_directories(nam_core SYSTEM PUBLIC
    ${neuralampmodelercore_SOURCE_DIR}
    ${neuralampmodelercore_SOURCE_DIR}/Dependencies/eigen
    ${neuralampmodelercore_SOURCE_DIR}/Dependencies/nlohmann)
target_compile_definitions(nam_core PUBLIC NAM_SAMPLE_FLOAT)
if(MSVC)
    target_compile_options(nam_core PRIVATE /bigobj /O2)
else()
    target_compile_options(nam_core PRIVATE -O2 -w)
endif()

# The Workshop (Umberfield's effect rack), built in: the chain and every effect in it, from its own repository (pinned).
# New effects in The Workshop come along at the next pin. Its dynamo, raq and ultimatefx are also the DAW's own
# Dynamo, RaQ and UltimateFX inserts (Source/app/*Unit.h include them from its effects folder).
FetchContent_Declare(TheWorkshop
    GIT_REPOSITORY https://github.com/rockymountainmusicman/theworkshop.git
    GIT_TAG 6dd88fb46980a98e88ccca486a23eafd3907c347)
FetchContent_GetProperties(TheWorkshop)
if(NOT theworkshop_POPULATED)
    FetchContent_Populate(TheWorkshop)
endif()
include(${theworkshop_SOURCE_DIR}/cmake/WorkshopChain.cmake)
set(MDAW_WORKSHOP_EFFECTS "${theworkshop_SOURCE_DIR}/Source/effects")

# Shine, an MP3 encoder (LGPL 2), for bouncing to MP3. Pinned to 3.1.1, the plain C one; only its library is built.
FetchContent_Declare(shine
    GIT_REPOSITORY https://github.com/toots/shine.git
    GIT_TAG 97f188efc3dc90315b79a2af1f477c0c18d85e82)
FetchContent_GetProperties(shine)
if(NOT shine_POPULATED)
    FetchContent_Populate(shine)
endif()
add_library(shine_mp3 STATIC
    ${shine_SOURCE_DIR}/src/lib/bitstream.c ${shine_SOURCE_DIR}/src/lib/huffman.c ${shine_SOURCE_DIR}/src/lib/l3bitstream.c
    ${shine_SOURCE_DIR}/src/lib/l3loop.c ${shine_SOURCE_DIR}/src/lib/l3mdct.c ${shine_SOURCE_DIR}/src/lib/l3subband.c
    ${shine_SOURCE_DIR}/src/lib/layer3.c ${shine_SOURCE_DIR}/src/lib/reservoir.c ${shine_SOURCE_DIR}/src/lib/tables.c)
target_include_directories(shine_mp3 SYSTEM PUBLIC ${shine_SOURCE_DIR}/src/lib)
if(MSVC)
    target_compile_options(shine_mp3 PRIVATE /O2 /W0 "/FI${CMAKE_CURRENT_SOURCE_DIR}/Source/compat/shine_msvc.h")
    target_compile_definitions(shine_mp3 PRIVATE _USE_MATH_DEFINES _CRT_SECURE_NO_WARNINGS)
else()
    target_compile_options(shine_mp3 PRIVATE -O2 -w -std=gnu11)   # its old C (empty-parentheses declarations) breaks under C23, the newer compilers' default
    target_link_libraries(shine_mp3 PRIVATE m)
endif()

# the splash screens' pictures, built into the programs, with the emblem and the training notebook for TheUmbrella
juce_add_binary_data(MdawAssets
    HEADER_NAME MdawAssets.h
    NAMESPACE MdawAssets
    SOURCES Resources/splash-mdaw.jpg Resources/splash-ridgeline.jpg
        Resources/splash-graphite.jpg Resources/splash-albion.jpg Resources/splash-northgate.jpg Resources/splash-marlow.jpg
        Resources/umbrella/umberfield.png Resources/umbrella/TheUmbrella.ipynb
        Resources/umbrella/Limelight.ttf Resources/umbrella/ZillaSlab-Medium.ttf Resources/umbrella/ZillaSlab-Bold.ttf)

set(MDAW_APP_SOURCES
    Source/app/Main.cpp
    Source/app/Edition.h
    Source/app/MainComponent.h
    Source/app/Console.h
    Source/app/PatchbayView.h
    Source/app/TapeDeck.h
    Source/app/InsertRack.h
    Source/app/StripView.h
    Source/app/KnobArt.h
    Source/app/ReelView.h
    Source/app/CrossfadeEditor.h
    Source/app/MissingPlugins.h
    Source/app/WaveEditor.h
    Source/app/Session.h
    Source/app/PortablePath.h
    Source/app/Vst3Find.h
    Source/app/TrackClipboard.h
    Source/app/Freeze.h
    Source/app/Render.h
    Source/app/Mp3.h
    Source/app/RackView.h
    Source/app/Utilities.h
    Source/app/Instrument.h
    Source/app/CrashLog.h
    Source/app/Transport.h
    Source/app/MidiTrack.h
    Source/app/MidiEditor.h
    Source/app/MidiTools.h
    Source/app/History.h
    Source/app/Latency.h
    Source/app/UmbrellaSignal.h
    Source/app/UmbrellaXray.h
    Source/app/UmbrellaIr.h
    Source/app/UmbrellaGuitar.h
    Source/app/UmbrellaCapture.h
    Source/app/UmbrellaDetails.h
    Source/app/UmbrellaLook.h
    Source/app/UmbrellaView.h
    Source/app/Loupe.h
    Source/app/TapeMachine.h
    Source/app/Lunchbox.h
    Source/app/LunchboxView.h
    Source/app/Splash.h
    Source/app/Backdrop.h
    Source/app/ModuleFrame.h
    Source/app/MasterInsert.h
    Source/app/LevelMeter.h
    Source/engine/GraphiteE.h
    Source/engine/Handoff.h
    Source/engine/Resampler.h
    Source/engine/Graph.h
    Source/engine/Engine.h
    Source/engine/Patchbay.h
    Source/engine/Feedback.h
    Source/engine/ConsoleModules.h)

# One source tree, two apps. EDITION 1 is Modular DAW (the E-Series), 2 is Ridgeline 16 (see Source/app/Edition.h).
function(mdaw_add_app target product bundle edition icon_dir)
    set(icon_args "")
    if(EXISTS "${icon_dir}/icon.png")
        set(icon_args ICON_BIG "${icon_dir}/icon.png")
        # a simpler mark for the 16 to 48 pixel sizes (taskbar, title bar, Explorer lists); the full logo is the
        # 256 pixel icon. Both go into the .exe's icon.
        if(EXISTS "${icon_dir}/icon-small.png")
            list(APPEND icon_args ICON_SMALL "${icon_dir}/icon-small.png")
        endif()
    endif()
    juce_add_gui_app(${target}
        PRODUCT_NAME "${product}"
        COMPANY_NAME "Umberfield Audio"
        BUNDLE_ID ${bundle}
        MICROPHONE_PERMISSION_ENABLED TRUE   # the Mac asks once; without this it records silence
        MICROPHONE_PERMISSION_TEXT "${product} needs your audio inputs to record."
        VERSION ${PROJECT_VERSION}
        ${icon_args})
    target_sources(${target} PRIVATE ${MDAW_APP_SOURCES})
    target_include_directories(${target} PRIVATE Source "${MDAW_WORKSHOP_EFFECTS}")
    workshop_add_chain(${target})
    target_compile_definitions(${target} PRIVATE
        MDAW_EDITION=${edition}
        MDAW_VERSION="${PROJECT_VERSION}"
        JUCE_WEB_BROWSER=0
        JUCE_USE_CURL=0
        JUCE_DISPLAY_SPLASH_SCREEN=0
        JUCE_PLUGINHOST_VST3=1
        JUCE_USE_MP3AUDIOFORMAT=1   # importing MP3s onto the reel
        JUCE_USE_WINDOWS_MEDIA_FORMAT=1   # and, on Windows, WMA, M4A / AAC and the sound of videos, by Windows' own decoder
        JUCE_APPLICATION_NAME_STRING="$<TARGET_PROPERTY:${target},JUCE_PRODUCT_NAME>"
        JUCE_APPLICATION_VERSION_STRING="$<TARGET_PROPERTY:${target},JUCE_VERSION>")
    target_link_libraries(${target} PRIVATE
        MdawAssets
        nam_core
        shine_mp3
        juce::juce_audio_utils
        juce::juce_audio_processors
        juce::juce_dsp
        juce::juce_audio_formats
        juce::juce_audio_devices
        juce::juce_gui_basics
        PUBLIC
        juce::juce_recommended_config_flags
        juce::juce_recommended_warning_flags)
endfunction()

mdaw_add_app(ModularDAW "Modular DAW" com.ufxaudio.modulardaw 1 "${CMAKE_CURRENT_SOURCE_DIR}")
mdaw_add_app(Ridgeline16 "Ridgeline 16" com.ufxaudio.ridgeline16 2 "${CMAKE_CURRENT_SOURCE_DIR}/Resources/ridgeline")
# each desk as a program of its own (Edition.h), with the Modular DAW icon for now. Each builds the whole DAW and The
# Workshop again, so they are only made when asked (-DMDAW_DESK_APPS=ON): the GitHub build makes them in a job of their
# own, beside the Modular DAW one, so they never slow its installer down.
option(MDAW_DESK_APPS "Build Graphite E, Albion A, Northgate 12 and Marlow 73 as programs of their own" OFF)
set(MDAW_APPS ModularDAW Ridgeline16)
set(MDAW_DESKS "")
if(MDAW_DESK_APPS)
    mdaw_add_app(GraphiteE "Graphite E" com.ufxaudio.graphitee 3 "${CMAKE_CURRENT_SOURCE_DIR}")
    mdaw_add_app(AlbionA "Albion A" com.ufxaudio.albiona 4 "${CMAKE_CURRENT_SOURCE_DIR}")
    mdaw_add_app(Northgate12 "Northgate 12" com.ufxaudio.northgate12 5 "${CMAKE_CURRENT_SOURCE_DIR}")
    mdaw_add_app(Marlow73 "Marlow 73" com.ufxaudio.marlow73 6 "${CMAKE_CURRENT_SOURCE_DIR}")
    set(MDAW_DESKS GraphiteE AlbionA Northgate12 Marlow73)
    list(APPEND MDAW_APPS ${MDAW_DESKS})
endif()
set(MDAW_ICON_ARGS ICON_BIG "${CMAKE_CURRENT_SOURCE_DIR}/icon.png")
if(EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/icon-small.png")
    list(APPEND MDAW_ICON_ARGS ICON_SMALL "${CMAKE_CURRENT_SOURCE_DIR}/icon-small.png")
endif()

# System Check: measures the computer and suggests Windows settings for audio (the installer runs it first)
juce_add_gui_app(SystemCheck PRODUCT_NAME "Modular DAW System Check" COMPANY_NAME "Umberfield Audio" BUNDLE_ID com.ufxaudio.systemcheck
    VERSION ${PROJECT_VERSION} ${MDAW_ICON_ARGS})

# JUCE has just made an .ico or .icns from the PNGs. Use the hand-drawn ones instead: they have a simpler drawing for the
# smallest sizes. (Ridgeline 16 keeps its own icon.)
foreach(app ModularDAW ${MDAW_DESKS} SystemCheck)
    get_target_property(APP_ICON_FILE ${app} JUCE_ICON_FILE)
    if(APP_ICON_FILE)
        get_filename_component(APP_ICON_EXT "${APP_ICON_FILE}" EXT)
        configure_file("${CMAKE_CURRENT_SOURCE_DIR}/icons/icon${APP_ICON_EXT}" "${APP_ICON_FILE}" COPYONLY)
    endif()
endforeach()
target_sources(SystemCheck PRIVATE Source/check/SystemCheck.cpp Source/check/Probe.h Source/check/Tweaks.h bench/BenchCore.h)
target_include_directories(SystemCheck PRIVATE Source)
target_compile_definitions(SystemCheck PRIVATE JUCE_WEB_BROWSER=0 JUCE_USE_CURL=0 MDAW_VERSION="${PROJECT_VERSION}"
    JUCE_APPLICATION_NAME_STRING="Modular DAW System Check" JUCE_APPLICATION_VERSION_STRING="${PROJECT_VERSION}")
target_link_libraries(SystemCheck PRIVATE juce::juce_gui_basics Threads::Threads
    PUBLIC juce::juce_recommended_config_flags juce::juce_recommended_warning_flags)

# Headless check of recording and playback (needs JUCE)
juce_add_console_app(TapeTest PRODUCT_NAME "TapeTest")
target_sources(TapeTest PRIVATE tests/TapeTest.cpp)
target_include_directories(TapeTest PRIVATE Source)
target_compile_definitions(TapeTest PRIVATE JUCE_WEB_BROWSER=0 JUCE_USE_CURL=0)
juce_generate_juce_header(TapeTest)
target_link_libraries(TapeTest PRIVATE juce::juce_audio_formats juce::juce_events PUBLIC juce::juce_recommended_config_flags)
add_test(NAME TapeTest COMMAND TapeTest)

# Insert slots: IR and NAM (needs JUCE and the NAM core)
juce_add_console_app(InsertTest PRODUCT_NAME "InsertTest")
target_sources(InsertTest PRIVATE tests/InsertTest.cpp)
target_include_directories(InsertTest PRIVATE Source "${MDAW_WORKSHOP_EFFECTS}")
target_compile_definitions(InsertTest PRIVATE MDAW_NO_WORKSHOP=1 JUCE_WEB_BROWSER=0 JUCE_USE_CURL=0 JUCE_PLUGINHOST_VST3=1
    MDAW_NAM_EXAMPLE="${neuralampmodelercore_SOURCE_DIR}/example_models/wavenet.nam")
juce_generate_juce_header(InsertTest)
target_link_libraries(InsertTest PRIVATE nam_core juce::juce_audio_processors juce::juce_dsp juce::juce_audio_formats
    PUBLIC juce::juce_recommended_config_flags)
add_test(NAME InsertTest COMMAND InsertTest)

# TheUmbrella: the checks on a recording, the plugin chain, the interface pass and the saved capture
juce_add_console_app(UmbrellaTest PRODUCT_NAME "UmbrellaTest")
target_sources(UmbrellaTest PRIVATE tests/UmbrellaTest.cpp)
target_include_directories(UmbrellaTest PRIVATE Source "${MDAW_WORKSHOP_EFFECTS}")
target_compile_definitions(UmbrellaTest PRIVATE JUCE_MODAL_LOOPS_PERMITTED=1 MDAW_NO_WORKSHOP=1 JUCE_WEB_BROWSER=0 JUCE_USE_CURL=0 JUCE_PLUGINHOST_VST3=1
    MDAW_NAM_EXAMPLE="${neuralampmodelercore_SOURCE_DIR}/example_models/wavenet.nam")
juce_generate_juce_header(UmbrellaTest)
target_link_libraries(UmbrellaTest PRIVATE MdawAssets nam_core juce::juce_audio_processors juce::juce_dsp juce::juce_audio_formats juce::juce_gui_basics juce::juce_audio_devices juce::juce_audio_utils
    PUBLIC juce::juce_recommended_config_flags)
add_test(NAME UmbrellaTest COMMAND UmbrellaTest)

# Sessions: save and reopen a console
juce_add_console_app(SessionTest PRODUCT_NAME "SessionTest")
target_sources(SessionTest PRIVATE tests/SessionTest.cpp)
target_include_directories(SessionTest PRIVATE Source "${MDAW_WORKSHOP_EFFECTS}")
workshop_add_chain(SessionTest)   # bounces through a loaded Workshop
target_compile_definitions(SessionTest PRIVATE JUCE_WEB_BROWSER=0 JUCE_USE_CURL=0 JUCE_PLUGINHOST_VST3=1 JUCE_USE_MP3AUDIOFORMAT=1 MDAW_TEST_DATA="${CMAKE_CURRENT_SOURCE_DIR}/tests/data")   # to read MP3 bounces back
juce_generate_juce_header(SessionTest)
target_link_libraries(SessionTest PRIVATE MdawAssets nam_core shine_mp3 juce::juce_audio_processors juce::juce_dsp juce::juce_audio_formats juce::juce_gui_basics juce::juce_audio_devices juce::juce_audio_utils
    PUBLIC juce::juce_recommended_config_flags)
add_test(NAME SessionTest COMMAND SessionTest)

# The strips on screen: nothing overlaps on any desk at any height, and the knob pictures are shared
juce_add_console_app(StripViewTest PRODUCT_NAME "StripViewTest")
target_sources(StripViewTest PRIVATE tests/StripViewTest.cpp)
target_include_directories(StripViewTest PRIVATE Source "${MDAW_WORKSHOP_EFFECTS}")
target_compile_definitions(StripViewTest PRIVATE MDAW_NO_WORKSHOP=1 JUCE_WEB_BROWSER=0 JUCE_USE_CURL=0 JUCE_PLUGINHOST_VST3=1)
juce_generate_juce_header(StripViewTest)
target_link_libraries(StripViewTest PRIVATE nam_core juce::juce_audio_processors juce::juce_dsp juce::juce_audio_formats juce::juce_gui_basics juce::juce_audio_devices juce::juce_audio_utils
    PUBLIC juce::juce_recommended_config_flags)
add_test(NAME StripViewTest COMMAND StripViewTest)

# a tiny VST3 instrument, so SessionTest can check instrument tracks end to end
juce_add_plugin(TestSynth IS_SYNTH TRUE NEEDS_MIDI_INPUT TRUE FORMATS VST3 PRODUCT_NAME "TestSynth"
    PLUGIN_MANUFACTURER_CODE Ufxa PLUGIN_CODE Tsy1 COPY_PLUGIN_AFTER_BUILD FALSE)
target_sources(TestSynth PRIVATE tests/TestSynth/TestSynth.cpp)
target_compile_definitions(TestSynth PUBLIC JUCE_WEB_BROWSER=0 JUCE_USE_CURL=0 JUCE_VST3_CAN_REPLACE_VST2=0)
target_link_libraries(TestSynth PRIVATE juce::juce_audio_utils PUBLIC juce::juce_recommended_config_flags)
add_dependencies(SessionTest TestSynth_VST3)
target_compile_definitions(SessionTest PRIVATE MDAW_TEST_SYNTH="$<GENEX_EVAL:$<TARGET_PROPERTY:TestSynth_VST3,JUCE_PLUGIN_ARTEFACT_FILE>>")

# Optional ASIO (Windows), set up as in The Workshop: put the Steinberg ASIO SDK's "common" folder anywhere in this
# repo. Without it the app uses the Windows drivers (WASAPI, with exclusive mode for low latency).
if(WIN32)
    foreach(app ${MDAW_APPS})
        target_compile_definitions(${app} PRIVATE JUCE_WASAPI_EXCLUSIVE=1)
    endforeach()
    file(GLOB_RECURSE MDAW_ASIO_HDR "${CMAKE_CURRENT_SOURCE_DIR}/*iasiodrv.h")
    list(FILTER MDAW_ASIO_HDR EXCLUDE REGEX "/build/")
    if(MDAW_ASIO_HDR)
        list(GET MDAW_ASIO_HDR 0 MDAW_ASIO_FIRST)
        get_filename_component(MDAW_ASIO_DIR "${MDAW_ASIO_FIRST}" DIRECTORY)
        set(MDAW_ASIO_PATCHED "${CMAKE_BINARY_DIR}/asio_patched")
        file(REMOVE_RECURSE "${MDAW_ASIO_PATCHED}")
        file(MAKE_DIRECTORY "${MDAW_ASIO_PATCHED}")
        file(GLOB MDAW_ASIO_COPY "${MDAW_ASIO_DIR}/asio*.h" "${MDAW_ASIO_DIR}/iasiodrv.h" "${MDAW_ASIO_DIR}/combase.h" "${MDAW_ASIO_DIR}/wxdebug.h")
        file(COPY ${MDAW_ASIO_COPY} DESTINATION "${MDAW_ASIO_PATCHED}")
        if(EXISTS "${MDAW_ASIO_PATCHED}/asio.h")
            file(READ "${MDAW_ASIO_PATCHED}/asio.h" MDAW_ASIO_TEXT)
            string(REPLACE "typedef int32_t ASIOInt32;"   "typedef long ASIOInt32;"           MDAW_ASIO_TEXT "${MDAW_ASIO_TEXT}")
            string(REPLACE "typedef uint32_t ASIOUInt32;" "typedef unsigned long ASIOUInt32;" MDAW_ASIO_TEXT "${MDAW_ASIO_TEXT}")
            file(WRITE "${MDAW_ASIO_PATCHED}/asio.h" "${MDAW_ASIO_TEXT}")
        endif()
        foreach(app ${MDAW_APPS})
            target_compile_definitions(${app} PRIVATE JUCE_ASIO=1 IEEE754_64FLOAT=1 NATIVE_INT64=0)
            target_include_directories(${app} PRIVATE "${MDAW_ASIO_PATCHED}")
        endforeach()
        message(STATUS "ASIO enabled (${MDAW_ASIO_DIR})")
    else()
        message(STATUS "ASIO SDK not found - building with the Windows drivers only")
    endif()
endif()
