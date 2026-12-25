# libsm64 (CC0) for the MARIO mod: a shared library of its own, symbols hidden, so SM64's
# names never meet Crash's. No Nintendo data is built in: the ROM is read on the phone.
include(FetchContent)
set(NW_LIBSM64_REF "master" CACHE STRING "libsm64 commit or branch; put a commit hash here to freeze it")
FetchContent_Declare(libsm64
  GIT_REPOSITORY https://github.com/libsm64/libsm64.git
  GIT_TAG ${NW_LIBSM64_REF}
  SOURCE_SUBDIR none)
FetchContent_MakeAvailable(libsm64)
if(NOT EXISTS ${libsm64_SOURCE_DIR}/src/decomp/mario/geo.inc.c)
  file(MAKE_DIRECTORY ${libsm64_SOURCE_DIR}/src/decomp/mario)
  execute_process(COMMAND ${Python3_EXECUTABLE} import-mario-geo.py
    WORKING_DIRECTORY ${libsm64_SOURCE_DIR} COMMAND_ERROR_IS_FATAL ANY)
endif()
set(nw_sm64_sources)
foreach(dir src src/decomp src/decomp/engine src/decomp/include/PR src/decomp/game src/decomp/pc
    src/decomp/pc/audio src/decomp/mario src/decomp/tools src/decomp/audio)
  file(GLOB found ${libsm64_SOURCE_DIR}/${dir}/*.c)
  list(APPEND nw_sm64_sources ${found})
endforeach()
add_library(sm64 SHARED ${nw_sm64_sources})
target_include_directories(sm64 PRIVATE ${libsm64_SOURCE_DIR}/src/decomp/include)
target_include_directories(sm64 INTERFACE ${libsm64_SOURCE_DIR}/src)
target_compile_definitions(sm64 PRIVATE SM64_LIB_EXPORT GBI_FLOATS VERSION_US NO_SEGMENTED_MEMORY)
target_compile_options(sm64 PRIVATE -fno-strict-aliasing -fvisibility=hidden -w
  -Wno-error=implicit-function-declaration -Wno-error=int-conversion -Wno-error=incompatible-function-pointer-types)
if(NOT WIN32)
  target_link_libraries(sm64 PRIVATE m)
endif()
