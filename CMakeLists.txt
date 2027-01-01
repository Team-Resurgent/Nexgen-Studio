cmake_minimum_required(VERSION 3.21)
project(NexgenStudio LANGUAGES C CXX RC)

if(NOT WIN32)
  message(FATAL_ERROR "Nexgen Studio is Windows only for now.")
endif()

set(ENGINE ${CMAKE_CURRENT_SOURCE_DIR}/external/NexgenRedux/engine)
set(MEDIA ${CMAKE_CURRENT_SOURCE_DIR}/external/NexgenRedux/NexgenRedux-Media/media)
if(NOT EXISTS ${ENGINE}/CMakeLists.txt)
  message(FATAL_ERROR "The engine is not here. See README.md for the submodules to fetch.")
endif()

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
set(CMAKE_MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")

# The Nexgen engine: only what the studio links is built.
add_subdirectory(${ENGINE} nexgen EXCLUDE_FROM_ALL)

# The studio needs more of the module player than the engine gives yet: override/audio stands in for the engine's.
get_target_property(_audio nx_audio SOURCES)
list(REMOVE_ITEM _audio audio/tracker.cpp)
set_property(TARGET nx_audio PROPERTY SOURCES ${_audio} ${CMAKE_CURRENT_SOURCE_DIR}/override/audio/tracker.cpp)
target_include_directories(nx_audio BEFORE PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/override)

# Ogg is written and SoundFonts and XM read with the engine's cook tool's code.
add_executable(nexgen-studio
  src/main.cpp src/song.cpp src/modules.cpp src/import.cpp src/synth.cpp src/engine.cpp src/vocal.cpp src/booth.cpp
  src/booth_view.cpp src/commands.cpp src/ui.cpp src/ui_views.cpp src/gpusynth.cpp src/swarm.cpp src/singer.cpp src/helpers.cpp src/compose.cpp src/selftest.cpp
  res/nexgen-studio.rc
  ${ENGINE}/tools/cook/xm.cpp ${ENGINE}/tools/cook/sf2.cpp ${ENGINE}/tools/cook/third_party.c)
set_source_files_properties(${ENGINE}/tools/cook/third_party.c PROPERTIES COMPILE_OPTIONS /w)
# nx_screens for the machine layer the platform calls (its clipboard and dark title bar).
target_link_libraries(nexgen-studio PRIVATE nx_canvas nx_platform nx_audio nx_screens nx_vorbisenc comdlg32 shell32 d3d11 d3dcompiler)
nx_options(nexgen-studio)
set_target_properties(nexgen-studio PROPERTIES RUNTIME_OUTPUT_DIRECTORY ${CMAKE_BINARY_DIR}/studio)

# The font it writes with, the sample songs and the singer's script, beside it.
add_custom_command(TARGET nexgen-studio POST_BUILD
  COMMAND ${CMAKE_COMMAND} -E make_directory "$<TARGET_FILE_DIR:nexgen-studio>/media/engine"
  COMMAND ${CMAKE_COMMAND} -E copy_if_different "${MEDIA}/engine/freesans.sfn" "$<TARGET_FILE_DIR:nexgen-studio>/media/engine"
  COMMAND ${CMAKE_COMMAND} -E copy_directory "${CMAKE_CURRENT_SOURCE_DIR}/songs" "$<TARGET_FILE_DIR:nexgen-studio>/songs"
  COMMAND ${CMAKE_COMMAND} -E copy_directory "${CMAKE_CURRENT_SOURCE_DIR}/singer" "$<TARGET_FILE_DIR:nexgen-studio>/singer"
  COMMAND ${CMAKE_COMMAND} -E copy_if_different "${CMAKE_CURRENT_SOURCE_DIR}/train/curves.py" "${CMAKE_CURRENT_SOURCE_DIR}/train/make_data.py" "$<TARGET_FILE_DIR:nexgen-studio>/singer"
  VERBATIM)

enable_testing()
add_test(NAME studio COMMAND nexgen-studio --selftest)
set_tests_properties(studio PROPERTIES TIMEOUT 300)
# The voice booth clicked through: a voice made, a note asked for, a note on the chart pressed, Record, the microphone changed.
add_test(NAME booth COMMAND nexgen-studio --input "${CMAKE_CURRENT_SOURCE_DIR}/tests/booth.txt")
# The window clicked through: a tune written, its sounds changed, and Undo after a tune helper knob is turned.
add_test(NAME window COMMAND nexgen-studio --input "${CMAKE_CURRENT_SOURCE_DIR}/tests/window.txt")
set_tests_properties(window PROPERTIES TIMEOUT 120)
set_tests_properties(booth PROPERTIES TIMEOUT 120 ENVIRONMENT "NEXGEN_STUDIO_VOICES=${CMAKE_CURRENT_BINARY_DIR}/booth-test/voices")
