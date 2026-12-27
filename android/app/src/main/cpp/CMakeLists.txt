# ==============================================================================
# CMakeLists.txt - Android NDK Build Configuration for Minecraft Legacy VR (Quest 3)
# UI Backend: Headless Ruffle (Vulkan/wgpu -> OpenXR GLES UI FBO)
# Scaleform GFx has been archived to: <repo_root>/scaleform_archive/
# ==============================================================================

cmake_minimum_required(VERSION 3.22.1)
project(minecraft_legacy_vr LANGUAGES C CXX)

set(CMAKE_CXX_STANDARD 14)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

# Compiler definitions for Android NDK & Quest 3 VR
add_definitions(
    -D__ANDROID__
    -DANDROID
    -D_ARM64_
    -D_LARGE_WORLDS
    -D_DEBUG_MENUS_ENABLED
    -D_QUEST3_VR
    -D_HAS_STD_BYTE=0
    -D_LIBCPP_NO_STD_BYTE
    -DVK_USE_PLATFORM_ANDROID_KHR
    -DNDEBUG
    # RuffleIggyBridge provides all Iggy API symbols — disable IggyShim.cpp's old version
    -DSCALEFORM_PROVIDES_IGGY_DRAW
)

set(CMAKE_C_FLAGS "${CMAKE_C_FLAGS} -fsigned-char -w -O3 -ffast-math -march=armv8-a+simd")
set(CMAKE_CXX_FLAGS "${CMAKE_CXX_FLAGS} -fexceptions -frtti -fsigned-char -w -O3 -ffast-math -march=armv8-a+simd")
set(CMAKE_SHARED_LINKER_FLAGS "${CMAKE_SHARED_LINKER_FLAGS} -Wl,--no-undefined -Wl,--error-limit=0 -Wl,-u,ANativeActivity_onCreate")

# Build the Android port against the same source tree that provides its SWF assets.
set(REPO_ROOT "${CMAKE_CURRENT_SOURCE_DIR}/../../../../..")
set(NEOLEGACY_DIR "${REPO_ROOT}/neoLegacy")
set(CLIENT_DIR "${NEOLEGACY_DIR}/Minecraft.Client")
set(WORLD_DIR "${NEOLEGACY_DIR}/Minecraft.World")

if(NOT EXISTS "${CLIENT_DIR}/Common/UI/UIScene.cpp" OR NOT EXISTS "${WORLD_DIR}/Level.cpp")
    message(FATAL_ERROR "neoLegacy source tree not found at ${NEOLEGACY_DIR}")
endif()

# Find official Khronos OpenXR loader via Android Prefab
find_package(OpenXR REQUIRED CONFIG)

# Android Native App Glue headers
include_directories(${ANDROID_NDK}/sources/android/native_app_glue)

include_directories(
    ${CMAKE_CURRENT_SOURCE_DIR}
    ${CMAKE_CURRENT_SOURCE_DIR}/stubs
    ${CMAKE_CURRENT_SOURCE_DIR}/openxr
    ${CMAKE_CURRENT_SOURCE_DIR}/openxr/include
    ${CMAKE_CURRENT_SOURCE_DIR}/vr
    ${CMAKE_CURRENT_SOURCE_DIR}/audio
    ${CMAKE_CURRENT_SOURCE_DIR}/network
    ${CMAKE_CURRENT_SOURCE_DIR}/gdraw
    ${CMAKE_CURRENT_SOURCE_DIR}/ruffle
    ${CMAKE_CURRENT_SOURCE_DIR}/ruffle_vr/include
    ${CLIENT_DIR}
    ${CLIENT_DIR}/PSVita/Iggy/include
    ${WORLD_DIR}
    ${WORLD_DIR}/x64headers
    ${NEOLEGACY_DIR}/include
)

# gdraw — GLES3 port of portable-lce Flash/SWF rendering backend
set(GDRAW_SOURCES
    gdraw/gdraw_android.c
)

# Headless Vulkan/wgpu Ruffle static library built via cargo
set(RUFFLE_VR_DIR "${CMAKE_CURRENT_SOURCE_DIR}/ruffle_vr")
set(RUFFLE_VR_LIB "${RUFFLE_VR_DIR}/target/aarch64-linux-android/release/libruffle_vr.a")
add_library(ruffle_vr STATIC IMPORTED GLOBAL)
set_target_properties(ruffle_vr PROPERTIES
    IMPORTED_LOCATION "${RUFFLE_VR_LIB}"
    INTERFACE_INCLUDE_DIRECTORIES "${RUFFLE_VR_DIR}/include"
)

# Native VR Engine Sources
set(VR_SOURCES
    ${ANDROID_NDK}/sources/android/native_app_glue/android_native_app_glue.c
    main.cpp
    openxr/OpenXRContext.cpp
    vr/VRGuiRaycast.cpp
    vr/VRSkybox.cpp
    audio/VRAudioPlayer.cpp
    stubs/AndroidLinkStubs.cpp
    stubs/AndroidPlatformStubs.cpp
    stubs/IggyShim.cpp
    ruffle/RuffleIggyBridge.cpp
    stubs/C4JRender_GLES.cpp
    stubs/stb_image_impl.cpp
    network/AndroidNetLayer.cpp
    ${CLIENT_DIR}/Xbox/Network/NetworkPlayerXbox.cpp
)

# Scan available C++ files from neoLegacy source
file(GLOB_RECURSE CLIENT_SOURCES "${CLIENT_DIR}/*.cpp")
file(GLOB_RECURSE WORLD_SOURCES "${WORLD_DIR}/*.cpp")

# Mirror Visual Studio's forced PCH include order
set_source_files_properties(${CLIENT_SOURCES} PROPERTIES
    COMPILE_OPTIONS "-include;${CLIENT_DIR}/stdafx.h"
)
set_source_files_properties(${WORLD_SOURCES} PROPERTIES
    COMPILE_OPTIONS "-include;${WORLD_DIR}/stdafx.h"
)

# Exclude console platform-specific and obsolete legacy screens
list(FILTER CLIENT_SOURCES EXCLUDE REGEX ".*(Extrax64Stubs|Sony|PS3|PSVita|Durango|[/\\\\]Xbox[/\\\\]|XUI|Orbis|Windows64|DemoLevel|CreativeMode|DemoMode|SurvivalMode|SonyCommerce|SonyLeaderboardManager|AbstractProjectileDispenseBehavior|AbstractContainerScreen|AchievementScreen|ConnectScreen|ContainerScreen|CraftingScreen|DisconnectedScreen|FurnaceScreen|InventoryScreen|ReceivingLevelScreen|TextEditScreen|TrapScreen|ConfirmScreen|ErrorScreen|InBedChatScreen|NameEntryScreen).*")
list(FILTER WORLD_SOURCES EXCLUDE REGEX ".*(Sony|PS3|PSVita|Durango|[/\\\\]Xbox[/\\\\]|XUI|Orbis|SkyIslandDimension|ZonedChunkStorage|ZoneFile|ZoneIo|NbtSlotFile|[/\\\\](BossMob(Part)?|ClothTile(Item)?|EntityTile|NetherStalkTile|MemoryLevelStorage(Source)?|Ozelot|OzelotAttackGoal|RecordPlayerTile|RepairMenu)\\.cpp$).*")

# Build native shared library
add_library(minecraft SHARED
    ${GDRAW_SOURCES}
    ${VR_SOURCES}
    ${CLIENT_SOURCES}
    ${WORLD_SOURCES}
)

set(ITEM_NAME_MAP_OUTPUT "${CMAKE_CURRENT_BINARY_DIR}/generated/ItemNameMap.h")
add_custom_command(
    OUTPUT "${ITEM_NAME_MAP_OUTPUT}"
    COMMAND ${CMAKE_COMMAND} -E make_directory "${CMAKE_CURRENT_BINARY_DIR}/generated"
    COMMAND ${CMAKE_COMMAND}
        "-DINPUT_FILE_1=${WORLD_DIR}/Item.h"
        "-DINPUT_FILE_2=${WORLD_DIR}/Tile.h"
        "-DOUTPUT_FILE=${ITEM_NAME_MAP_OUTPUT}"
        -P "${NEOLEGACY_DIR}/cmake/GenerateItemNameMap.cmake"
    DEPENDS
        "${WORLD_DIR}/Item.h"
        "${WORLD_DIR}/Tile.h"
        "${NEOLEGACY_DIR}/cmake/GenerateItemNameMap.cmake"
    VERBATIM
)
add_custom_target(generate_item_name_map DEPENDS "${ITEM_NAME_MAP_OUTPUT}")
add_dependencies(minecraft generate_item_name_map)
target_include_directories(minecraft PRIVATE "${CMAKE_CURRENT_BINARY_DIR}/generated")

file(GLOB_RECURSE ANDROID_STRING_XML CONFIGURE_DEPENDS "${CLIENT_DIR}/Windows64Media/loc/*.xml")
set(ANDROID_STRINGS_HEADER "${CMAKE_CURRENT_BINARY_DIR}/generated/Windows64Media/strings.h")
set(ANDROID_STRING_BASE_HEADER "${CLIENT_DIR}/PSVitaMedia/strings.h")
add_custom_command(
    OUTPUT "${ANDROID_STRINGS_HEADER}"
    COMMAND ${CMAKE_COMMAND} -E make_directory "${CMAKE_CURRENT_BINARY_DIR}/generated/Windows64Media"
    COMMAND ${CMAKE_COMMAND}
        "-DXML_ROOT=${CLIENT_DIR}/Windows64Media/loc"
        "-DBASE_HEADER=${ANDROID_STRING_BASE_HEADER}"
        "-DOUTPUT_FILE=${ANDROID_STRINGS_HEADER}"
        -P "${NEOLEGACY_DIR}/cmake/GenerateStringsHeaderFromXml.cmake"
    DEPENDS ${ANDROID_STRING_XML} "${ANDROID_STRING_BASE_HEADER}" "${NEOLEGACY_DIR}/cmake/GenerateStringsHeaderFromXml.cmake"
    VERBATIM
)
add_custom_target(generate_android_strings DEPENDS "${ANDROID_STRINGS_HEADER}")
add_dependencies(minecraft generate_android_strings)

# System, Ruffle, and VR Libraries
target_link_libraries(minecraft
    ruffle_vr
    OpenXR::openxr_loader
    android
    log
    EGL
    GLESv3
    vulkan
    dl
    m
    z
)
