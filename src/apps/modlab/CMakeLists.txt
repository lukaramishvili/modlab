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
        set_target_properties(modlab PROPERTIES LINK_FLAGS "-s ALLOW_MEMORY_GROWTH=1")
    endif()
    add_custom_command(TARGET modlab COMMAND ${CMAKE_COMMAND} -E create_symlink ${CMAKE_CURRENT_SOURCE_DIR}/../../platform/sim/assets ${CMAKE_BINARY_DIR}/assets)
endif()
