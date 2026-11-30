cmake_minimum_required(VERSION 3.21)

project(Lustre VERSION 0.10.1 LANGUAGES CXX)

# CommonLibSSE-NG 7.2.0, copied from HeavyMagic (plugin/lib).
set(BUILD_TESTS OFF CACHE BOOL "Disable CommonLibSSE tests" FORCE)
set(COMMONLIB_PREBUILT ON CACHE BOOL "Use the pinned CommonLibSSE release build when compatible" FORCE)
add_subdirectory(lib/CommonLibSSE-NG)
if(NOT COMMAND add_commonlibsse_plugin)
    include(lib/CommonLibSSE-NG/cmake/CommonLibSSE.cmake)
endif()

add_commonlibsse_plugin(Lustre
    NAME Lustre
    AUTHOR "Lustre"
    VERSION ${PROJECT_VERSION}
    SOURCES
        src/main.cpp
        src/Dds.cpp
)
target_compile_features(Lustre PRIVATE cxx_std_23)
target_include_directories(Lustre PRIVATE src)
target_precompile_headers(Lustre PRIVATE src/PCH.h)
target_compile_definitions(Lustre PRIVATE LUSTRE_VERSION="${PROJECT_VERSION}")
# DirectXTex: CPU decoding of tint mask DDS files (every BC format, BC7 included); no D3D calls are used from it.
find_package(directxtex CONFIG REQUIRED)
target_link_libraries(Lustre PRIVATE Microsoft::DirectXTex)
# Offline test of the DDS mask reader (not shipped).
add_executable(LustreDdsTest tools/dds_test.cpp src/Dds.cpp)
target_compile_features(LustreDdsTest PRIVATE cxx_std_23)
target_include_directories(LustreDdsTest PRIVATE src)
target_link_libraries(LustreDdsTest PRIVATE Microsoft::DirectXTex)
