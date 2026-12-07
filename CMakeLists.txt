cmake_minimum_required(VERSION 3.16)
project(chinAMP VERSION 0.6.6 LANGUAGES CXX)
set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

find_package(X11 REQUIRED)
find_package(Threads REQUIRED)
add_executable(chinamp src/main.cpp src/tracker_info.cpp)
target_link_libraries(chinamp PRIVATE X11::X11 Threads::Threads ${CMAKE_DL_LIBS})
target_compile_options(chinamp PRIVATE -Wall -Wextra -Wpedantic)
install(TARGETS chinamp RUNTIME DESTINATION bin)
install(FILES packaging/chinamp.desktop DESTINATION share/applications)
install(FILES packaging/chinamp.png DESTINATION share/icons/hicolor/256x256/apps)

enable_testing()
add_test(NAME playlist_eq_fft COMMAND chinamp --self-test)

# Pitch test uses an FFmpeg filter already resolved by the Ubuntu package manager.
# No bundled codec or pitch library.
find_program(BASH_PROGRAM bash)
if(BASH_PROGRAM)
    add_test(NAME pitch_filter COMMAND "${BASH_PROGRAM}" "${CMAKE_SOURCE_DIR}/tests/test-pitch.sh")
    add_test(NAME gapless_playback COMMAND "${BASH_PROGRAM}" "${CMAKE_SOURCE_DIR}/tests/test-gapless.sh")
    set_tests_properties(gapless_playback PROPERTIES ENVIRONMENT "CHINAMP_PLAYER_BIN=$<TARGET_FILE:chinamp>")
    add_test(NAME local_security COMMAND "${BASH_PROGRAM}" "${CMAKE_SOURCE_DIR}/tests/test-hardening.sh")
    set_tests_properties(local_security PROPERTIES ENVIRONMENT "CHINAMP_PLAYER_BIN=$<TARGET_FILE:chinamp>")
endif()

find_program(PYTHON3_PROGRAM python3)
if(BASH_PROGRAM AND PYTHON3_PROGRAM)
    add_test(NAME tracker_playback_and_info COMMAND "${BASH_PROGRAM}" "${CMAKE_SOURCE_DIR}/tests/test-track-info.sh")
    set_tests_properties(tracker_playback_and_info PROPERTIES
        ENVIRONMENT "CHINAMP_PLAYER_BIN=$<TARGET_FILE:chinamp>" SKIP_RETURN_CODE 77)
endif()

# Optional integration test, with a real disposable X server.
find_program(XVFB_RUN xvfb-run)
find_program(GXX_PROGRAM g++)
if(BASH_PROGRAM AND XVFB_RUN AND GXX_PROGRAM)
    add_test(NAME docking_behavior COMMAND "${BASH_PROGRAM}" "${CMAKE_SOURCE_DIR}/tests/test-docking.sh")
    set_tests_properties(docking_behavior PROPERTIES ENVIRONMENT
        "CHINAMP_PLAYER_BIN=$<TARGET_FILE:chinamp>")
    add_test(NAME loop_export COMMAND "${BASH_PROGRAM}" "${CMAKE_SOURCE_DIR}/tests/test-loop-export.sh")
    set_tests_properties(loop_export PROPERTIES ENVIRONMENT "CHINAMP_PLAYER_BIN=$<TARGET_FILE:chinamp>")
    add_test(NAME session_restore COMMAND "${BASH_PROGRAM}" "${CMAKE_SOURCE_DIR}/tests/test-session.sh")
    set_tests_properties(session_restore PROPERTIES ENVIRONMENT "CHINAMP_PLAYER_BIN=$<TARGET_FILE:chinamp>" TIMEOUT 30)
    add_test(NAME drag_and_drop COMMAND "${BASH_PROGRAM}" "${CMAKE_SOURCE_DIR}/tests/test-xdnd.sh")
    set_tests_properties(drag_and_drop PROPERTIES ENVIRONMENT
        "CHINAMP_PLAYER_BIN=$<TARGET_FILE:chinamp>")
endif()

add_test(NAME deck_speed_and_vinyl COMMAND bash "${CMAKE_SOURCE_DIR}/tests/test-deck-speed.sh")

add_test(NAME auto_loop_finder COMMAND bash "${CMAKE_SOURCE_DIR}/tests/test-loop-finder.sh")
set_tests_properties(auto_loop_finder PROPERTIES ENVIRONMENT "CHINAMP_PLAYER_BIN=$<TARGET_FILE:chinamp>")
