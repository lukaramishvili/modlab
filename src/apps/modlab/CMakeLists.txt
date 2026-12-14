set(sources
    ../sequencer/model/Settings.cpp
    ../sequencer/model/Calibration.cpp
    ../sequencer/model/UserSettings.cpp
)

include_directories(. ../sequencer)

if(${PLATFORM} STREQUAL "stm32")
    add_executable(modlab ModLab.cpp ${sources})
    target_link_libraries(modlab core)
    platform_postprocess_executable(modlab)
    # same flash layout as the sequencer, so the stock bootloader can install it
    set_target_properties(modlab PROPERTIES LINK_FLAGS "-T ${CMAKE_SOURCE_DIR}/src/apps/sequencer/sequencer.ld")
    add_custom_command(TARGET modlab POST_BUILD COMMAND python3 ${CMAKE_SOURCE_DIR}/scripts/makeupdate modlab.bin UPDATE.DAT)
endif()

if(${PLATFORM} STREQUAL "sim")
    add_executable(modlab ModLabSim.cpp ${sources})
    target_link_libraries(modlab core)
    platform_postprocess_executable(modlab)
    if(${CMAKE_SYSTEM_NAME} MATCHES "Emscripten")
        # The simulator's Frontend (with SoLoud's ~100 KB Soloud object) lives on
        # main()'s stack. Emscripten >= 3.1.27 defaults to a 64 KB stack, which
        # overflows silently and crashes the next malloc. 5 MB was the old default.
        # web/webmidi.js: Web MIDI output, called from ModLabSim.cpp
        set_target_properties(modlab PROPERTIES
            LINK_FLAGS "-s ALLOW_MEMORY_GROWTH=1 -s STACK_SIZE=5MB --pre-js ${CMAKE_CURRENT_SOURCE_DIR}/web/webmidi.js"
            LINK_DEPENDS ${CMAKE_CURRENT_SOURCE_DIR}/web/webmidi.js)
    endif()
    add_custom_command(TARGET modlab COMMAND ${CMAKE_COMMAND} -E create_symlink ${CMAKE_CURRENT_SOURCE_DIR}/../../platform/sim/assets ${CMAKE_BINARY_DIR}/assets)
endif()
