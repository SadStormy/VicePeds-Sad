cmake_minimum_required(VERSION 3.21)
project(VicePeds C CXX RC)

if(NOT CMAKE_SIZEOF_VOID_P EQUAL 8)
  message(FATAL_ERROR "ViceHook plugins are x64 only")
endif()

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")  # no VC++ redist needed

# The SDK folder of a ViceHook release (inc/ and lib/). By default the one in ViceHook's plugin template.
set(VICEHOOK_SDK "${CMAKE_SOURCE_DIR}/external/vicehook/template/SDK" CACHE PATH "ViceHook SDK folder (inc/ and lib/)")
if(NOT EXISTS "${VICEHOOK_SDK}/lib/ViceHook.lib")
  message(FATAL_ERROR "No ViceHook SDK at ${VICEHOOK_SDK}: git clone https://github.com/0x000NULL/vicehook external/vicehook")
endif()

# Resident Shared Library: ViceMaterials.dll (direct .character Materials & Character Config Loader C-ABI v1).
add_library(ViceMaterials SHARED
  materials/src/dll_main.cpp
  materials/src/character_reader.cpp
  materials/src/materials_registry.cpp)
target_include_directories(ViceMaterials PRIVATE materials/include materials/src)
target_link_libraries(ViceMaterials PRIVATE windowscodecs ole32)
target_compile_definitions(ViceMaterials PRIVATE NOMINMAX WIN32_LEAN_AND_MEAN _WIN32_WINNT=0x0A00)
target_compile_options(ViceMaterials PRIVATE /W4 /WX /utf-8)

# ViceHook ASI Plugin: ViceMaterials.asi (shadow-copied hot-reload watcher & standalone .character material driver).
# Distinct ARCHIVE_OUTPUT_NAME and PDB_NAME prevent MSVC .lib/.exp/.pdb collisions with ViceMaterials.dll.
add_library(ViceMaterialsAsi SHARED
  materials/src/asi_main.cpp
  celshading/src/cel_params.cpp)
set_target_properties(ViceMaterialsAsi PROPERTIES
  OUTPUT_NAME "ViceMaterials"
  SUFFIX ".asi"
  ARCHIVE_OUTPUT_NAME "ViceMaterialsAsi"
  PDB_NAME "ViceMaterialsAsi")
target_include_directories(ViceMaterialsAsi PRIVATE "${VICEHOOK_SDK}/inc" materials/include materials/src celshading/include celshading/src)
target_link_libraries(ViceMaterialsAsi PRIVATE "${VICEHOOK_SDK}/lib/ViceHook.lib")
target_compile_definitions(ViceMaterialsAsi PRIVATE NOMINMAX WIN32_LEAN_AND_MEAN _WIN32_WINNT=0x0A00)
target_compile_options(ViceMaterialsAsi PRIVATE /W4 /WX /utf-8)

# Standalone Core Mod: ViceCel.asi (Cel Shading / Toon-Anime, Skin SSS, Emissive Bloom, Alpha Edge Refinement).
# Required by VicePeds.asi before launching GTA VI.
add_library(ViceCel SHARED
  celshading/src/main.cpp
  celshading/src/cel_params.cpp
  celshading/src/material_loader.cpp
  celshading/src/d3d12_pass.cpp
  materials/src/character_reader.cpp)
set_target_properties(ViceCel PROPERTIES SUFFIX ".asi")
target_include_directories(ViceCel PRIVATE "${VICEHOOK_SDK}/inc" celshading/include celshading/src materials/include materials/src)
target_link_libraries(ViceCel PRIVATE "${VICEHOOK_SDK}/lib/ViceHook.lib" d3d12 dxgi windowscodecs ole32)
target_compile_definitions(ViceCel PRIVATE NOMINMAX WIN32_LEAN_AND_MEAN _WIN32_WINNT=0x0A00)
target_compile_options(ViceCel PRIVATE /W4 /WX /utf-8)

add_library(VicePeds SHARED
  plugin/src/main.cpp
  plugin/src/swap.cpp
  plugin/src/phone.cpp
  plugin/src/lead.cpp
  plugin/src/places.cpp
 
  plugin/src/preview.cpp
  plugin/src/follow.cpp
  plugin/src/movement.cpp
  plugin/src/clearance.cpp
  plugin/src/probe.cpp
  plugin/src/custom.cpp
  plugin/src/people.cpp
  plugin/src/welcome.cpp
  plugin/src/style.cpp
  plugin/src/mouse.cpp
  plugin/src/search.cpp
  plugin/src/vh_ext.cpp
  plugin/src/jiggle.cpp
  plugin/src/facial.cpp
  plugin/src/ik.cpp
  plugin/src/firstperson.cpp
  plugin/src/char_config.cpp
  plugin/src/cel_bridge.cpp
  celshading/src/cel_params.cpp
  celshading/src/material_loader.cpp
  materials/src/character_reader.cpp
  materials/src/materials_registry.cpp
  plugin/src/art.rc)
set_target_properties(VicePeds PROPERTIES SUFFIX ".asi")
target_include_directories(VicePeds PRIVATE "${VICEHOOK_SDK}/inc" celshading/include celshading/src materials/include materials/src)
# MinHook, for lead.cpp: the same release vicerpf_mods uses.
include(FetchContent)
FetchContent_Declare(minhook GIT_REPOSITORY https://github.com/TsudaKageyu/minhook.git GIT_TAG v1.3.3)
FetchContent_GetProperties(minhook)
if(NOT minhook_POPULATED)
  FetchContent_Populate(minhook)  # v1.3.3 has no CMake build of its own
endif()
add_library(minhook STATIC ${minhook_SOURCE_DIR}/src/buffer.c ${minhook_SOURCE_DIR}/src/hook.c
  ${minhook_SOURCE_DIR}/src/trampoline.c ${minhook_SOURCE_DIR}/src/hde/hde64.c)
target_include_directories(minhook PUBLIC ${minhook_SOURCE_DIR}/include)
target_link_libraries(VicePeds PRIVATE "${VICEHOOK_SDK}/lib/ViceHook.lib" windowscodecs ole32)
target_link_libraries(VicePeds PRIVATE minhook)
target_compile_definitions(VicePeds PRIVATE NOMINMAX WIN32_LEAN_AND_MEAN _WIN32_WINNT=0x0A00)
target_compile_options(VicePeds PRIVATE /W4 /WX /utf-8)

# Checks the model key hash against every key in the ped list.
enable_testing()
add_executable(searchtest tests/searchtest.cpp plugin/src/search.cpp)
target_compile_options(searchtest PRIVATE /W4 /WX /utf-8)
add_test(NAME search COMMAND searchtest)
add_executable(keytest tests/keytest.cpp)
target_compile_options(keytest PRIVATE /W4 /WX /utf-8)
add_test(NAME modelkeys COMMAND keytest)

# Checks the Custom Characters names (average_man.glb -> Average Man).
add_executable(nametest tests/nametest.cpp plugin/src/custom.cpp)
target_include_directories(nametest PRIVATE plugin/src)
target_compile_definitions(nametest PRIVATE NOMINMAX WIN32_LEAN_AND_MEAN)
target_compile_options(nametest PRIVATE /W4 /WX /utf-8)
add_test(NAME customnames COMMAND nametest)

add_executable(cameratest tests/cameratest.cpp)
target_include_directories(cameratest PRIVATE plugin/src "${VICEHOOK_SDK}/inc")
target_compile_definitions(cameratest PRIVATE NOMINMAX WIN32_LEAN_AND_MEAN)
target_compile_options(cameratest PRIVATE /W4 /WX /utf-8)
add_test(NAME camera_framing COMMAND cameratest)

# Checks the sums behind walk speed and jump height.
add_executable(pacetest tests/pacetest.cpp)
target_include_directories(pacetest PRIVATE plugin/src)
target_compile_definitions(pacetest PRIVATE NOMINMAX)
target_compile_options(pacetest PRIVATE /W4 /WX /utf-8)
add_test(NAME pace COMMAND pacetest)

# Checks the ViceCloth & VicePhysics solver (Bone Cloth, Mesh Cloth, Spring Bone, tapered colliders, constraints, and 64-slot budget).
add_executable(jiggletest tests/jiggletest.cpp plugin/src/jiggle.cpp)
target_include_directories(jiggletest PRIVATE plugin/src)
target_compile_definitions(jiggletest PRIVATE VP_UNIT_TEST NOMINMAX)
target_compile_options(jiggletest PRIVATE /W4 /WX /utf-8)
add_test(NAME jiggle COMMAND jiggletest)

# Checks the ARKit 52 FACS facial animation, blinking, clamped eye gaze, lip-sync, and 19-bone budget arbitration.
add_executable(facialtest tests/facialtest.cpp plugin/src/facial.cpp)
target_include_directories(facialtest PRIVATE plugin/src)
target_compile_definitions(facialtest PRIVATE VP_UNIT_TEST NOMINMAX)
target_compile_options(facialtest PRIVATE /W4 /WX /utf-8)
add_test(NAME facial COMMAND facialtest)

# Checks First-Person profile JSON parsing and eye-height / near-clip camera evaluation.
add_executable(fptest tests/fptest.cpp plugin/src/firstperson.cpp)
target_include_directories(fptest PRIVATE plugin/src)
target_compile_definitions(fptest PRIVATE VP_UNIT_TEST NOMINMAX)
target_compile_options(fptest PRIVATE /W4 /WX /utf-8)
add_test(NAME firstperson COMMAND fptest)

# Checks ViceCel Core presets, INI roundtrip, MaterialLoader, PSO spec, HDR10/scRGB, partial ped projection, CB packer, and API v1/v2 gate.
add_executable(celtest tests/celtest.cpp celshading/src/cel_params.cpp celshading/src/material_loader.cpp)
target_include_directories(celtest PRIVATE celshading/include celshading/src)
target_compile_definitions(celtest PRIVATE VP_UNIT_TEST NOMINMAX)
target_compile_options(celtest PRIVATE /W4 /WX /utf-8)
add_test(NAME celshading COMMAND celtest)

# Checks ViceMaterials GTA6CHAR .character binary reader, SHA-256 blob verification, multi-source priority merge, and C-ABI data conversion.
add_executable(materialstest tests/materialstest.cpp materials/src/character_reader.cpp materials/src/materials_registry.cpp)
target_include_directories(materialstest PRIVATE materials/include materials/src)
target_compile_definitions(materialstest PRIVATE VP_UNIT_TEST NOMINMAX)
target_compile_options(materialstest PRIVATE /W4 /WX /utf-8)
add_test(NAME materials COMMAND materialstest)

# Checks per-character Hand & Foot IK calibration JSON parsing from .character headers & legacy firstperson.json.
add_executable(iktest tests/iktest.cpp plugin/src/ik.cpp)
target_include_directories(iktest PRIVATE plugin/src)
target_compile_definitions(iktest PRIVATE VP_UNIT_TEST NOMINMAX)
target_compile_options(iktest PRIVATE /W4 /WX /utf-8)
add_test(NAME ik COMMAND iktest)

# mods\CustomCharacters.dll: runs the loader of mods\Custom Characters before the game starts (tools/characters/loader;
# the program it runs is built there with cargo build --release), and verifies ViceCel.asi is installed before launch.
add_library(CustomCharacters SHARED tools/characters/loader/CustomCharacters.cpp plugin/src/custom.cpp)
target_include_directories(CustomCharacters PRIVATE plugin/src)
target_link_libraries(CustomCharacters PRIVATE user32)
target_compile_definitions(CustomCharacters PRIVATE NOMINMAX WIN32_LEAN_AND_MEAN _WIN32_WINNT=0x0A00)
target_compile_options(CustomCharacters PRIVATE /W4 /WX /utf-8)

# Drives the built plugin through its menu in a pretend game: a stand-in ViceHook.dll with a small world.
add_library(fakehook SHARED tests/fakehook/fakehook.cpp)
set_target_properties(fakehook PROPERTIES OUTPUT_NAME ViceHook RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/fakehook/$<CONFIG>"
  ARCHIVE_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/fakehook/$<CONFIG>")
target_include_directories(fakehook PRIVATE "${VICEHOOK_SDK}/inc" tests/fakehook)
target_compile_definitions(fakehook PRIVATE NOMINMAX WIN32_LEAN_AND_MEAN _WIN32_WINNT=0x0A00)
target_compile_options(fakehook PRIVATE /utf-8)
add_executable(menutest tests/fakehook/menutest.cpp)
set_target_properties(menutest PROPERTIES RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/fakehook/$<CONFIG>")
target_include_directories(menutest PRIVATE "${VICEHOOK_SDK}/inc" tests/fakehook)
target_compile_definitions(menutest PRIVATE NOMINMAX WIN32_LEAN_AND_MEAN)
target_compile_options(menutest PRIVATE /utf-8)
target_link_libraries(menutest PRIVATE fakehook)
add_test(NAME menu COMMAND menutest $<TARGET_FILE:VicePeds>)
add_test(NAME preview COMMAND menutest $<TARGET_FILE:VicePeds> preview)

# Pictures of the menu without the game: menushot drives the plugin in the pretend game and writes down what it draws,
# overlaypaint paints that with ViceHook's own overlay code. tests/menushot.sh runs both.
add_executable(menushot tests/fakehook/menushot.cpp)
set_target_properties(menushot PROPERTIES RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/fakehook/$<CONFIG>")
target_include_directories(menushot PRIVATE "${VICEHOOK_SDK}/inc" tests/fakehook)
target_compile_definitions(menushot PRIVATE NOMINMAX WIN32_LEAN_AND_MEAN)
target_link_libraries(menushot PRIVATE fakehook)
add_executable(overlaypaint tests/overlaypaint.cpp)
target_include_directories(overlaypaint PRIVATE external/vicehook/src "${VICEHOOK_SDK}/inc")
target_compile_definitions(overlaypaint PRIVATE NOMINMAX _WIN32_WINNT=0x0A00)
target_compile_options(overlaypaint PRIVATE /EHa /utf-8)
