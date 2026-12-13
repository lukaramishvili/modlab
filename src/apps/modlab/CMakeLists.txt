set(sources
    ModLab.cpp
    ../sequencer/model/Settings.cpp
    ../sequencer/model/Calibration.cpp
    ../sequencer/model/UserSettings.cpp
)

include_directories(. ../sequencer)

if(${PLATFORM} STREQUAL "stm32")
    add_executable(modlab ${sources})
    target_link_libraries(modlab core)
    platform_postprocess_executable(modlab)
    # same flash layout as the sequencer, so the stock bootloader can install it
    set_target_properties(modlab PROPERTIES LINK_FLAGS "-T ${CMAKE_SOURCE_DIR}/src/apps/sequencer/sequencer.ld")
    add_custom_command(TARGET modlab POST_BUILD COMMAND python3 ${CMAKE_SOURCE_DIR}/scripts/makeupdate modlab.bin UPDATE.DAT)
endif()
