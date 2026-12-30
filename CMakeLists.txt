cmake_minimum_required(VERSION 3.22)

project(PhisGuitar VERSION 1.0.1 LANGUAGES C CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
# 静的ライブラリをプラグイン（DLL）に組み込むので位置独立コードにしておく
set(CMAKE_POSITION_INDEPENDENT_CODE ON)

option(PHIS_BUILD_PLUGIN "Build the VST3 / Standalone plugin (downloads JUCE)" ON)

# ----------------------------------------------------------------------------
# DSP コア: JUCE に依存しない純粋な C++。プラグインとツールの両方から使う。
# ----------------------------------------------------------------------------
add_library(phis_dsp STATIC
    src/dsp/GuitarString.cpp
    src/dsp/Guitar.cpp
    src/dsp/LinearCircuit.cpp
    src/dsp/GuitarCircuit.cpp
)
target_include_directories(phis_dsp PUBLIC src)

if(MSVC)
    target_compile_options(phis_dsp PRIVATE /W4)
else()
    target_compile_options(phis_dsp PRIVATE -Wall -Wextra)
endif()

# ----------------------------------------------------------------------------
# オフラインで WAV を書き出す確認用ツール
# ----------------------------------------------------------------------------
find_package(Threads REQUIRED)
add_executable(phis_calibrate_levels tools/calibrate_levels.cpp) # 音量補正の表（src/dsp/LevelTable.h）を作る
target_link_libraries(phis_calibrate_levels PRIVATE phis_dsp Threads::Threads)
add_executable(phis_render tools/render_demo.cpp)
target_link_libraries(phis_render PRIVATE phis_dsp)

# ----------------------------------------------------------------------------
# 自動テスト（ctest で実行）
# ----------------------------------------------------------------------------
enable_testing()
add_executable(phis_tests tests/test_string.cpp)
target_link_libraries(phis_tests PRIVATE phis_dsp)
add_test(NAME string_model COMMAND phis_tests)
add_executable(phis_tests_pickup tests/test_pickup.cpp)
target_link_libraries(phis_tests_pickup PRIVATE phis_dsp)
add_test(NAME pickup_circuit COMMAND phis_tests_pickup)

add_executable(phis_tests_performance tests/test_performance.cpp)
target_link_libraries(phis_tests_performance PRIVATE phis_dsp)
add_test(NAME performance COMMAND phis_tests_performance)

# ----------------------------------------------------------------------------
# プラグイン本体（JUCE を GitHub から自動取得）
# ----------------------------------------------------------------------------
if(PHIS_BUILD_PLUGIN)
    include(FetchContent)
    FetchContent_Declare(juce
        GIT_REPOSITORY https://github.com/juce-framework/JUCE.git
        GIT_TAG 8.0.9
        GIT_SHALLOW TRUE
    )
    FetchContent_MakeAvailable(juce)

    juce_add_plugin(PhisGuitar
        COMPANY_NAME "Phis"
        PRODUCT_NAME "Phis Guitar"
        PLUGIN_MANUFACTURER_CODE Phis   # 4 文字。大文字を 1 文字以上含める
        PLUGIN_CODE PgSt                # 4 文字。プラグインごとに固有
        FORMATS VST3 Standalone
        IS_SYNTH TRUE
        NEEDS_MIDI_INPUT TRUE
        NEEDS_MIDI_OUTPUT FALSE
        IS_MIDI_EFFECT FALSE
        EDITOR_WANTS_KEYBOARD_FOCUS FALSE
        VST3_CATEGORIES Instrument
        COPY_PLUGIN_AFTER_BUILD FALSE
    )

    target_sources(PhisGuitar PRIVATE
        src/plugin/PluginProcessor.cpp
        src/plugin/PluginEditor.cpp
        src/plugin/KeyMapPanel.cpp
        src/plugin/GuitarView.cpp
    )
    if(MSVC)
        # ソースは UTF-8。指定しないと、日本語の文字列が PC の文字コードで読まれて化ける
        target_compile_options(PhisGuitar PRIVATE /utf-8)
    endif()

    target_compile_definitions(PhisGuitar PUBLIC
        JUCE_WEB_BROWSER=0
        JUCE_USE_CURL=0
        JUCE_VST3_CAN_REPLACE_VST2=0
    )

    target_link_libraries(PhisGuitar
        PRIVATE
            phis_dsp
            juce::juce_audio_utils
        PUBLIC
            juce::juce_recommended_config_flags
            juce::juce_recommended_lto_flags
            juce::juce_recommended_warning_flags
    )

    # GUI の配置のテスト。プラグイン本体（共有コードのライブラリ）をそのままリンクする
    add_executable(phis_tests_gui tests/test_gui.cpp)
    target_include_directories(phis_tests_gui PRIVATE src $<TARGET_PROPERTY:PhisGuitar,INCLUDE_DIRECTORIES>)
    target_compile_definitions(phis_tests_gui PRIVATE $<TARGET_PROPERTY:PhisGuitar,COMPILE_DEFINITIONS>)
    target_link_libraries(phis_tests_gui PRIVATE PhisGuitar phis_dsp)
    add_test(NAME gui_layout COMMAND phis_tests_gui ${CMAKE_BINARY_DIR}/gui.png)
endif()
