cmake_minimum_required(VERSION 3.20)
project(OrbisRecompProvisioner LANGUAGES C CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

option(ORBIS_PROVISIONER_BUILD_HARNESS "Build Otomedius Excellent test harness" ON)
option(ORBIS_PROVISIONER_BUILD_TESTS   "Build host unit & integration test suite" ON)

add_library(OrbisRecompProvisioner STATIC
    src/sha256.cpp
    src/qrcodegen.cpp
    src/fs_utils.cpp
    src/archive_extract.cpp
    src/http_server.cpp
    src/cracktro_ui.cpp
    src/pad_input.cpp
    src/tracker_audio.cpp
    src/fpkg_builder.cpp
    src/provisioner.cpp
)
add_library(OrbisRecompProvisioner::OrbisRecompProvisioner ALIAS OrbisRecompProvisioner)

target_include_directories(OrbisRecompProvisioner
    PUBLIC
        $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include>
        $<INSTALL_INTERFACE:include>
    PRIVATE
        ${CMAKE_CURRENT_SOURCE_DIR}/src
)

if(ORBIS)
    # Match Gears of War 2 PS4 OpenOrbis system libraries
    target_link_libraries(OrbisRecompProvisioner PUBLIC
        -lc -lkernel -lc++ -lc++abi -lunwind -lm
        -lSceVideoOut -lSceAudioOut -lScePad -lSceNet -lSceNetCtl
        -lSceSysmodule -lSceSystemService -lSceUserService
    )
else()
    find_package(Threads REQUIRED)
    target_link_libraries(OrbisRecompProvisioner PUBLIC Threads::Threads m)
    target_compile_options(OrbisRecompProvisioner PRIVATE -Wall -Wextra)
endif()

# Helper to convert an Orbis ELF executable into a PS4 eboot.bin + sce_module/
function(orbis_add_eboot TARGET_NAME OUTPUT_APP_DIR)
    if(NOT ORBIS)
        return()
    endif()
    add_custom_command(TARGET ${TARGET_NAME} POST_BUILD
        COMMAND ${CMAKE_COMMAND} -E make_directory "${OUTPUT_APP_DIR}/sce_module"
        COMMAND "${ORBIS_CREATE_FSELF}"
                -in "$<TARGET_FILE:${TARGET_NAME}>"
                -out "$<TARGET_FILE:${TARGET_NAME}>.oelf"
                --eboot "${OUTPUT_APP_DIR}/eboot.bin"
                --paid 0x3800000000000011
        COMMAND ${CMAKE_COMMAND} -E copy_if_different
                "${OO_PS4_TOOLCHAIN}/samples/graphics/sce_module/libc.prx"
                "${OO_PS4_TOOLCHAIN}/samples/graphics/sce_module/libSceFios2.prx"
                "${OUTPUT_APP_DIR}/sce_module/"
        COMMENT "Packaging PS4 eboot.bin for ${TARGET_NAME} -> ${OUTPUT_APP_DIR}/eboot.bin"
    )
endfunction()

if(ORBIS_PROVISIONER_BUILD_HARNESS)
    add_executable(otomedius_harness examples/otomedius_harness.cpp)
    target_link_libraries(otomedius_harness PRIVATE OrbisRecompProvisioner::OrbisRecompProvisioner)
    if(ORBIS)
        set_target_properties(otomedius_harness PROPERTIES SUFFIX ".elf")
        orbis_add_eboot(otomedius_harness "${CMAKE_BINARY_DIR}/app")
    endif()
endif()

if(ORBIS_PROVISIONER_BUILD_TESTS AND NOT ORBIS)
    enable_testing()
    add_executable(provisioner_tests tests/provisioner_tests.cpp)
    target_link_libraries(provisioner_tests PRIVATE OrbisRecompProvisioner::OrbisRecompProvisioner)
    target_include_directories(provisioner_tests PRIVATE src)
    add_test(NAME provisioner_tests COMMAND provisioner_tests)
endif()

add_executable(worms_installer worms/main.cpp worms/recipe.cpp worms/mdns.cpp)
target_include_directories(worms_installer PRIVATE src)
set_source_files_properties(worms/recipe.cpp PROPERTIES COMPILE_OPTIONS "-maes")
target_link_libraries(worms_installer PRIVATE OrbisRecompProvisioner)
if(ORBIS)
    set_target_properties(worms_installer PROPERTIES SUFFIX ".elf")
    orbis_add_eboot(worms_installer "${CMAKE_BINARY_DIR}/worms-app")
endif()
