# CMake toolchain file for OpenOrbis PS4 (matching Gears of War 2 PS4 flags)
set(CMAKE_SYSTEM_NAME Generic)
set(CMAKE_SYSTEM_PROCESSOR x86_64)
set(ORBIS TRUE)

if(NOT DEFINED OO_PS4_TOOLCHAIN)
    if(DEFINED ENV{OO_PS4_TOOLCHAIN})
        set(OO_PS4_TOOLCHAIN "$ENV{OO_PS4_TOOLCHAIN}")
    else()
        set(OO_PS4_TOOLCHAIN "/opt/openorbis/OpenOrbis/PS4Toolchain")
    endif()
endif()
set(OO_PS4_TOOLCHAIN "${OO_PS4_TOOLCHAIN}" CACHE PATH "Path to OpenOrbis PS4Toolchain")

set(CMAKE_C_COMPILER clang)
set(CMAKE_CXX_COMPILER clang++)
set(CMAKE_AR llvm-ar)
set(CMAKE_RANLIB llvm-ranlib)
set(CMAKE_TRY_COMPILE_TARGET_TYPE STATIC_LIBRARY)

set(_ORBIS_COMMON_FLAGS "--target=x86_64-pc-freebsd12-elf -march=btver2 -D__ORBIS__ -D_POSIX_C_SOURCE=200809L --sysroot=${OO_PS4_TOOLCHAIN} -isystem ${OO_PS4_TOOLCHAIN}/include -fPIC")
set(CMAKE_C_FLAGS_INIT   "${_ORBIS_COMMON_FLAGS}")
set(CMAKE_CXX_FLAGS_INIT "${_ORBIS_COMMON_FLAGS} -nostdinc++ -isystem ${OO_PS4_TOOLCHAIN}/include/c++/v1")

set(ORBIS_LINK_SCRIPT "${CMAKE_CURRENT_LIST_DIR}/link.x" CACHE FILEPATH "OpenOrbis linker script")
set(ORBIS_CREATE_FSELF "${OO_PS4_TOOLCHAIN}/bin/linux/create-fself" CACHE FILEPATH "create-fself tool")

# Use ld.lld directly like gears-of-war-2-ps4/ps4/build-guest-check.sh
set(CMAKE_CXX_LINK_EXECUTABLE
    "ld.lld -m elf_x86_64 -pie -T ${ORBIS_LINK_SCRIPT} --eh-frame-hdr -L${OO_PS4_TOOLCHAIN}/lib ${OO_PS4_TOOLCHAIN}/lib/crt1.o <OBJECTS> <LINK_LIBRARIES> -o <TARGET>")
set(CMAKE_C_LINK_EXECUTABLE "${CMAKE_CXX_LINK_EXECUTABLE}")
