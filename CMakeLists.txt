cmake_minimum_required(VERSION 3.24)
project(GalaxyQuest C CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_C_STANDARD 11)
set(CMAKE_EXPORT_COMPILE_COMMANDS ON)

set(DECOMP ${CMAKE_SOURCE_DIR}/decomp)

if(ANDROID)
  set(PORT_PLATFORM android)
else()
  set(PORT_PLATFORM desktop)
endif()

# ---------------------------------------------------------------------------
# Decompiled game sources
# ---------------------------------------------------------------------------
file(GLOB_RECURSE GAME_SRCS CONFIGURE_DEPENDS ${DECOMP}/src/Game/*.cpp ${DECOMP}/src/Game/*.c)
file(GLOB_RECURSE JSYSTEM_SRCS CONFIGURE_DEPENDS ${DECOMP}/src/JSystem/*.cpp)
file(GLOB_RECURSE NW4R_SRCS CONFIGURE_DEPENDS ${DECOMP}/src/nw4r/*.cpp)

# SDK libraries that are pure software and are compiled from the decomp as-is.
set(SDK_MODULES gx gd mem arc tpl aralt)
set(SDK_SRCS)
foreach(m ${SDK_MODULES})
  file(GLOB_RECURSE _s CONFIGURE_DEPENDS ${DECOMP}/src/RVL_SDK/${m}/*.c)
  list(APPEND SDK_SRCS ${_s})
endforeach()

list(FILTER SDK_SRCS EXCLUDE REGEX "/gx/GXFifo\\.c$|/gx/GXPerf\\.c$")
# OS pieces that are pure software on top of the thread API.
list(APPEND SDK_SRCS ${DECOMP}/src/RVL_SDK/os/OSMutex.c ${DECOMP}/src/RVL_SDK/os/OSMessage.c)
# THP movie audio is plain C (the video decoder is replaced by platform/src/sdk/thp_video.cpp).
list(APPEND SDK_SRCS ${DECOMP}/src/RVL_SDK/thp/THPAudio.c)

set(DECOMP_INCLUDES
  ${CMAKE_SOURCE_DIR}/platform/include
  ${DECOMP}/include
  ${DECOMP}/libs/JSystem/include
  ${DECOMP}/libs/RVL_SDK/include
  ${DECOMP}/libs/nw4r/include
  ${DECOMP}/libs/RVLFaceLib/include
)

set(PORT_DEFS TARGET_PC=1 NDEBUG=1 VERSION=0)
# Developer tooling in the headset: the settings panel's Dev and Camera
# tabs, the camera editor (its pause and overrides) and the inspector's
# overlay.  On for our builds; -DGQ_DEV_TOOLS=OFF leaves it all out.
option(GQ_DEV_TOOLS "Developer tooling (Dev and Camera tabs, camera editor)" ON)
if(GQ_DEV_TOOLS)
  list(APPEND PORT_DEFS GQ_DEV_TOOLS=1)
endif()

# Paths in the binaries (__FILE__, debug info) relative to the repository
# and the NDK, not the machine that built them.
add_compile_options(-ffile-prefix-map=${CMAKE_SOURCE_DIR}/= -ffile-prefix-map=${CMAKE_SOURCE_DIR}=.)
if(ANDROID)
  add_compile_options(-ffile-prefix-map=${ANDROID_NDK}=ndk)
endif()

set(PORT_COMMON_FLAGS
  -fshort-wchar
  -fsigned-char
  -fno-strict-aliasing
  -fwrapv
  -ffp-contract=on
  -Wno-register
  -Wno-multichar
  -Wno-invalid-offsetof
  -Wno-c++11-narrowing
  -Wno-writable-strings
  -Wno-null-conversion
  -Wno-deprecated-declarations
  -Wno-int-to-pointer-cast
  -Wno-pointer-to-int-cast
  -Wno-invalid-source-encoding
  -Wno-unused-value
  -Wno-return-type
  -Wno-switch
  -Wno-parentheses
  -Wno-dangling-else
  -Wno-tautological-compare
  -Wno-tautological-undefined-compare
  -Wno-undefined-bool-conversion
  -Wno-constant-conversion
  -Wno-shift-negative-value
  -Wno-implicit-function-declaration
  -Wno-int-conversion
  -Wno-incompatible-pointer-types
  -Wno-incompatible-function-pointer-types
  -Wno-pointer-sign
  -Wno-unknown-pragmas
  -Wno-ignored-attributes
  -Wno-microsoft-template
  -fms-extensions
  -Wno-void-pointer-to-int-cast
  -Wno-microsoft-cast
  -Wno-microsoft-anon-tag
  -Wno-microsoft-include
  -Wno-language-extension-token
  -ferror-limit=0
  -include ${CMAKE_SOURCE_DIR}/platform/include/port/compat.h
)
# x86-64: multiply-adds fused as on the headset's ARM (-ffp-contract=on only
# lowers to FMA where the CPU has it), so the game computes the same on the
# desktop as on the headset and a replay recorded there plays back here
# (port/replay.h).  Every x86-64 CPU since 2013 has FMA.
if(CMAKE_SYSTEM_PROCESSOR MATCHES "x86_64|AMD64")
  list(APPEND PORT_COMMON_FLAGS -mfma)
endif()
set(PORT_CXX_FLAGS -fno-exceptions -fno-rtti)
set(PORT_C_FLAGS)

add_library(decomp OBJECT ${GAME_SRCS} ${JSYSTEM_SRCS} ${NW4R_SRCS} ${SDK_SRCS})
target_include_directories(decomp PRIVATE ${DECOMP_INCLUDES})
target_compile_definitions(decomp PRIVATE ${PORT_DEFS})
target_compile_options(decomp PRIVATE ${PORT_COMMON_FLAGS} $<$<COMPILE_LANGUAGE:CXX>:${PORT_CXX_FLAGS}> $<$<COMPILE_LANGUAGE:C>:${PORT_C_FLAGS}>)

# ---------------------------------------------------------------------------
# Port platform layer + final game library
# ---------------------------------------------------------------------------
file(GLOB_RECURSE PLATFORM_SRCS CONFIGURE_DEPENDS
  ${CMAKE_SOURCE_DIR}/platform/src/*.c
  ${CMAKE_SOURCE_DIR}/platform/src/*.cpp)

# The VR camera tweaks' built-in table (platform/data/vr_camera.txt), compiled
# in as a string (platform/src/xr/vr_tweaks.cpp); editing it reconfigures.
set(VR_CAMERA_DATA ${CMAKE_SOURCE_DIR}/platform/data/vr_camera.txt)
set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS ${VR_CAMERA_DATA})
file(READ ${VR_CAMERA_DATA} VR_CAMERA_TEXT)
set(VR_CAMERA_INC "R\"VRCAMERA(${VR_CAMERA_TEXT})VRCAMERA\"\n")
set(VR_CAMERA_INC_PATH ${CMAKE_BINARY_DIR}/generated/vr_camera_default.inc)
if(EXISTS ${VR_CAMERA_INC_PATH})
  file(READ ${VR_CAMERA_INC_PATH} VR_CAMERA_INC_OLD)
else()
  set(VR_CAMERA_INC_OLD "")
endif()
if(NOT VR_CAMERA_INC_OLD STREQUAL VR_CAMERA_INC)
  file(WRITE ${VR_CAMERA_INC_PATH} "${VR_CAMERA_INC}")
endif()

# The first-person gear's models (platform/data/gear/*.glb, built by tools/gear),
# compiled in as byte arrays (platform/src/xr/vr_gear.cpp); a newer GLB
# reconfigures.
set(GEAR_INC "")
foreach(piece collector shooter starbit_small)
  set(GEAR_FILE ${CMAKE_SOURCE_DIR}/platform/data/gear/${piece}.glb)
  set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS ${GEAR_FILE})
  file(READ ${GEAR_FILE} GEAR_HEX HEX)
  string(REGEX REPLACE "([0-9a-f][0-9a-f])" "0x\\1," GEAR_BYTES "${GEAR_HEX}")
  string(APPEND GEAR_INC "const unsigned char kGear_${piece}[] = {${GEAR_BYTES}};\n")
endforeach()
set(GEAR_INC_PATH ${CMAKE_BINARY_DIR}/generated/gear_default.inc)
if(EXISTS ${GEAR_INC_PATH})
  file(READ ${GEAR_INC_PATH} GEAR_INC_OLD)
else()
  set(GEAR_INC_OLD "")
endif()
if(NOT GEAR_INC_OLD STREQUAL GEAR_INC)
  file(WRITE ${GEAR_INC_PATH} "${GEAR_INC}")
endif()

add_library(game SHARED $<TARGET_OBJECTS:decomp> ${PLATFORM_SRCS})
target_include_directories(game PRIVATE ${CMAKE_BINARY_DIR}/generated)
target_include_directories(game PRIVATE ${DECOMP_INCLUDES})
target_include_directories(game PRIVATE ${CMAKE_SOURCE_DIR}/third_party/cgltf)
target_compile_definitions(game PRIVATE ${PORT_DEFS} PORT_PLATFORM_CODE=1)
target_compile_options(game PRIVATE ${PORT_COMMON_FLAGS} $<$<COMPILE_LANGUAGE:CXX>:${PORT_CXX_FLAGS}> $<$<COMPILE_LANGUAGE:C>:${PORT_C_FLAGS}>)
target_link_options(game PRIVATE -Wl,--no-undefined -Wl,--error-limit=0)

# Basis Universal's transcoder and Zstandard's decoder (the controllers'
# KTX2 textures; third_party/basisu), built with their own flags.
add_library(basisu STATIC
  ${CMAKE_SOURCE_DIR}/third_party/basisu/transcoder/basisu_transcoder.cpp
  ${CMAKE_SOURCE_DIR}/third_party/basisu/zstd/zstddeclib.c)
set_target_properties(basisu PROPERTIES POSITION_INDEPENDENT_CODE ON)
target_compile_definitions(basisu PUBLIC BASISD_SUPPORT_KTX2=1 BASISD_SUPPORT_KTX2_ZSTD=1)
target_include_directories(basisu PUBLIC ${CMAKE_SOURCE_DIR}/third_party/basisu/transcoder)
target_compile_options(basisu PRIVATE -O2 -w -ffunction-sections -fdata-sections)
target_link_libraries(game PRIVATE basisu)
if(ANDROID)
  # -Bsymbolic: game code must bind to the port's operator new/delete, not the
  # system C++ runtime's.
  target_link_options(game PRIVATE -Wl,-Bsymbolic -Wl,--gc-sections)
  target_link_libraries(game PRIVATE log android)
endif()

if(ANDROID)
  # The Khronos OpenXR loader (tools/fetch_openxr.sh puts it there).
  set(OPENXR_DIR ${CMAKE_SOURCE_DIR}/third_party/openxr/prefab/modules)
  set(GLUE_DIR ${ANDROID_NDK}/sources/android/native_app_glue)

  add_library(openxr_loader SHARED IMPORTED)
  set_target_properties(openxr_loader PROPERTIES IMPORTED_LOCATION ${OPENXR_DIR}/openxr_loader/libs/android.arm64-v8a/libopenxr_loader.so)

  target_include_directories(game PRIVATE ${OPENXR_DIR}/headers/include ${GLUE_DIR})
  target_link_libraries(game PRIVATE openxr_loader EGL GLESv3 aaudio)

  # Launcher: reserves the 32-bit game window and loads libgame.so into it.
  add_library(main SHARED platform/android/launcher.c ${GLUE_DIR}/android_native_app_glue.c)
  target_include_directories(main PRIVATE ${GLUE_DIR})
  target_link_libraries(main PRIVATE android log dl)
  target_link_options(main PRIVATE -u ANativeActivity_onCreate)

  # Preloaded into the app process by wrap.sh: reserves the game window before
  # ART lays out its heap.
  add_library(reserve SHARED platform/android/reserve.c)
  target_link_libraries(reserve PRIVATE log)

  # Bring-up tool: boots libgame.so from an adb shell without VR.
  add_executable(petari_headless platform/android/headless.c)
  target_link_libraries(petari_headless PRIVATE log dl m)
  target_include_directories(petari_headless PRIVATE platform/include)
else()
  # Desktop (Linux, for development): the same libgame.so, run against the
  # desktop's OpenXR runtime (Monado) by `galaxyquest`, or headless by
  # `petari_headless`.  Build with clang and libc++ (as the NDK does):
  #   cmake -B build-linux -G Ninja -DCMAKE_C_COMPILER=clang -DCMAKE_CXX_COMPILER=clang++
  # libgame.so is linked at 0x98000000 inside the game's 32-bit address
  # window, and the executables that load it are not PIE, so glibc maps it
  # there (platform/desktop/load_game.c).
  find_path(OPENXR_INCLUDE_DIR openxr/openxr.h REQUIRED)
  find_library(OPENXR_LOADER openxr_loader REQUIRED)
  find_library(EGL_LIBRARY EGL REQUIRED)
  find_library(GLES_LIBRARY GLESv2 REQUIRED)
  find_package(SDL2 REQUIRED)

  # The NDK's defaults, which the code is built and linked against there.
  set_target_properties(decomp PROPERTIES POSITION_INDEPENDENT_CODE ON)
  target_compile_options(decomp PRIVATE -ffunction-sections -fdata-sections)
  target_compile_options(game PRIVATE -ffunction-sections -fdata-sections)
  # The game's operator new (JKRHeap) aligns to 4 or 8, not the 16 clang
  # assumes on x86-64, where it then zeroes new objects with aligned SSE
  # stores that fault (AArch64's vector stores don't mind).
  foreach(t decomp game)
    target_compile_options(${t} PRIVATE $<$<COMPILE_LANGUAGE:CXX>:-stdlib=libc++ -fnew-alignment=8>)
  endforeach()
  target_include_directories(game PRIVATE ${OPENXR_INCLUDE_DIR})
  # -Bsymbolic and a static C++ runtime: game code, the C++ runtime's
  # included, must bind to the game's operator new/delete (the JKR heaps).
  target_link_options(game PRIVATE -fuse-ld=lld -stdlib=libc++ -static-libstdc++ -Wl,-Bsymbolic -Wl,--gc-sections
    -Wl,--image-base=0x98000000 -Wl,-z,max-page-size=4096)
  target_link_libraries(game PRIVATE -l:libc++abi.a ${OPENXR_LOADER} ${EGL_LIBRARY} ${GLES_LIBRARY} SDL2::SDL2 dl m pthread)

  add_executable(galaxyquest platform/desktop/main.c platform/desktop/load_game.c)
  add_executable(petari_headless platform/android/headless.c platform/desktop/load_game.c)
  target_include_directories(petari_headless PRIVATE platform/include)
  foreach(t galaxyquest petari_headless)
    set_target_properties(${t} PROPERTIES POSITION_INDEPENDENT_CODE OFF)
    target_compile_options(${t} PRIVATE -fno-pie)
    target_link_options(${t} PRIVATE -no-pie)
    target_link_libraries(${t} PRIVATE dl m)
    add_dependencies(${t} game)
  endforeach()
endif()
