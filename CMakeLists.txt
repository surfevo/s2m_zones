cmake_minimum_required(VERSION 3.18)

if (CMAKE_SOURCE_DIR STREQUAL CMAKE_CURRENT_SOURCE_DIR)
    project(s2m_zones CXX)
    set(CMAKE_CXX_STANDARD 20)
    set(CMAKE_CXX_STANDARD_REQUIRED ON)
    set(CMAKE_MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")

    if (DEFINED ENV{SOURCE2MOD_SDK} AND EXISTS "$ENV{SOURCE2MOD_SDK}/CMakeLists.txt")
        file(TO_CMAKE_PATH "$ENV{SOURCE2MOD_SDK}" _s2m_sdk_dir)
        add_subdirectory("${_s2m_sdk_dir}" "${CMAKE_BINARY_DIR}/source2mod-sdk")
    elseif (EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/vendor/source2mod-sdk/CMakeLists.txt")
        add_subdirectory("${CMAKE_CURRENT_SOURCE_DIR}/vendor/source2mod-sdk" "${CMAKE_BINARY_DIR}/source2mod-sdk")
    else ()
        include(FetchContent)
        FetchContent_Declare(
            source2mod_sdk
            GIT_REPOSITORY https://github.com/Source2Mod/source2mod-sdk.git
            GIT_TAG main
            GIT_SHALLOW TRUE
        )
        FetchContent_MakeAvailable(source2mod_sdk)
    endif ()
endif()

add_source2mod_plugin(s2m_zones
    src/plugin.cpp
    src/core/zone_geometry.cpp
    src/core/spatial_index.cpp
    src/core/rule_resolver.cpp
    src/core/condition_engine.cpp
    src/core/race_engine.cpp
    src/core/zone_links.cpp
    src/core/zone_validator.cpp
    src/core/mini_json.cpp
    src/core/json_codec.cpp
    src/storage/zone_store.cpp
    src/studio/aim_tracer.cpp
    src/studio/drawing_studio.cpp
    src/runtime/push_service.cpp
    src/runtime/loadout_service.cpp
    src/runtime/zone_renderer.cpp
    src/runtime/combat_hooks.cpp
    src/runtime/mode_services.cpp
    src/runtime/zone_engine.cpp
    src/ui/hud_bridge.cpp
    src/ui/zone_menus.cpp
    src/ui/command_handler.cpp
    src/api/public_api.cpp
)

target_include_directories(s2m_zones PRIVATE
    ${CMAKE_CURRENT_SOURCE_DIR}/src
    ${CMAKE_CURRENT_SOURCE_DIR}/public
)

if (EXISTS "${CMAKE_SOURCE_DIR}/s2m/CustomhudManager_s2m/public/customhudmanager/ICustomhudManager.h")
    target_include_directories(s2m_zones PRIVATE "${CMAKE_SOURCE_DIR}/s2m/CustomhudManager_s2m/public")
    target_compile_definitions(s2m_zones PRIVATE S2M_ZONES_HAS_CUSTOMHUD=1)
elseif (EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/../../s2m/CustomhudManager_s2m/public/customhudmanager/ICustomhudManager.h")
    target_include_directories(s2m_zones PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/../../s2m/CustomhudManager_s2m/public")
    target_compile_definitions(s2m_zones PRIVATE S2M_ZONES_HAS_CUSTOMHUD=1)
elseif (EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/third_party/customhudmanager/ICustomhudManager.h")
    target_include_directories(s2m_zones PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/third_party")
    target_compile_definitions(s2m_zones PRIVATE S2M_ZONES_HAS_CUSTOMHUD=1)
else()
    target_compile_definitions(s2m_zones PRIVATE S2M_ZONES_HAS_CUSTOMHUD=0)
endif()

if (MSVC)
    target_compile_options(s2m_zones PRIVATE /utf-8)
    target_compile_definitions(s2m_zones PRIVATE NOMINMAX)
endif()

# Standalone pure C++20 unit tests (no CS2 server / no SDK required)
add_executable(s2m_zones_tests
    tests/test_zones_core.cpp
    src/core/zone_geometry.cpp
    src/core/spatial_index.cpp
    src/core/rule_resolver.cpp
    src/core/condition_engine.cpp
    src/core/race_engine.cpp
    src/core/zone_links.cpp
    src/core/zone_validator.cpp
    src/core/mini_json.cpp
    src/core/json_codec.cpp
    src/storage/zone_store.cpp
)

target_include_directories(s2m_zones_tests PRIVATE
    ${CMAKE_CURRENT_SOURCE_DIR}/src
    ${CMAKE_CURRENT_SOURCE_DIR}/public
)

set_target_properties(s2m_zones_tests PROPERTIES
    CXX_STANDARD 20
    CXX_STANDARD_REQUIRED ON
)

if (MSVC)
    target_compile_options(s2m_zones_tests PRIVATE /utf-8)
    target_compile_definitions(s2m_zones_tests PRIVATE NOMINMAX)
endif()
