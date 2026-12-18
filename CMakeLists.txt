cmake_minimum_required(VERSION 3.20)
project(phenex VERSION 0.1.0 LANGUAGES C CXX)

find_package(Threads REQUIRED)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
set(CMAKE_POSITION_INDEPENDENT_CODE ON)
set(CMAKE_RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}")
set(CMAKE_LIBRARY_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}")
set(CMAKE_ARCHIVE_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}")
set(CMAKE_EXPORT_COMPILE_COMMANDS ON)

if(DEFINED ENV{ROCM_PATH} AND NOT "$ENV{ROCM_PATH}" STREQUAL "")
    set(CMAKE_BUILD_RPATH "$ENV{ROCM_PATH}/lib")
    set(CMAKE_INSTALL_RPATH "$ORIGIN;$ENV{ROCM_PATH}/lib")
endif()

add_compile_definitions(GGML_MAX_NAME=128)

execute_process(
    COMMAND git -C "${CMAKE_SOURCE_DIR}" rev-parse --short HEAD
    OUTPUT_VARIABLE PHENEX_GIT_HASH
    OUTPUT_STRIP_TRAILING_WHITESPACE
    ERROR_QUIET
    RESULT_VARIABLE PHENEX_GIT_RESULT
)
if(NOT PHENEX_GIT_RESULT EQUAL 0 OR PHENEX_GIT_HASH STREQUAL "")
    set(PHENEX_GIT_HASH "unknown")
endif()
file(MAKE_DIRECTORY "${CMAKE_BINARY_DIR}/generated")
file(WRITE "${CMAKE_BINARY_DIR}/generated/version.h"
    "#pragma once\n#define QWEN_VERSION \"${PHENEX_GIT_HASH}\"\n")

set(PHENEX_CXX_FLAGS_SAVED "${CMAKE_CXX_FLAGS}")
set(CMAKE_CXX_FLAGS "${CMAKE_CXX_FLAGS} -w")
add_subdirectory(third_party/qwentts.cpp/ggml ggml)
set(CMAKE_CXX_FLAGS "${PHENEX_CXX_FLAGS_SAVED}")

add_library(httplib STATIC third_party/qwentts.cpp/vendor/cpp-httplib/httplib.cpp)
target_include_directories(httplib SYSTEM PUBLIC "${CMAKE_SOURCE_DIR}/third_party/qwentts.cpp/vendor/cpp-httplib")
target_compile_options(httplib PRIVATE -w)
target_link_libraries(httplib PUBLIC Threads::Threads)
if(WIN32)
    target_link_libraries(httplib PRIVATE ws2_32)
endif()

add_library(yyjson STATIC third_party/qwentts.cpp/vendor/yyjson/yyjson.c)
target_include_directories(yyjson SYSTEM PUBLIC "${CMAKE_SOURCE_DIR}/third_party/qwentts.cpp/vendor/yyjson")
target_compile_options(yyjson PRIVATE -w)

add_library(qwen-core STATIC
    third_party/qwentts.cpp/src/qwen.cpp
    third_party/qwentts.cpp/src/pipeline-tts.cpp
    third_party/qwentts.cpp/src/pipeline-codec.cpp
)
set_target_properties(qwen-core PROPERTIES
    CXX_STANDARD 17
    CXX_STANDARD_REQUIRED ON
    CXX_EXTENSIONS OFF
)
target_compile_definitions(qwen-core PUBLIC QWEN_STATIC)
target_include_directories(qwen-core SYSTEM PUBLIC
    "${CMAKE_SOURCE_DIR}/third_party/qwentts.cpp/src"
    "${CMAKE_BINARY_DIR}/generated"
)
target_compile_options(qwen-core PRIVATE -w)
target_link_libraries(qwen-core PUBLIC ggml Threads::Threads)

add_library(phenex_core STATIC
    src/audio.cpp
    src/auth.cpp
    src/config.cpp
    src/http_server.cpp
    src/model.cpp
    src/protocol.cpp
)
target_compile_options(phenex_core PRIVATE -Wall -Wextra -Wpedantic -Werror)
target_include_directories(phenex_core PUBLIC "${CMAKE_SOURCE_DIR}/src")
target_link_libraries(phenex_core PRIVATE qwen-core httplib yyjson Threads::Threads)

add_executable(phenex src/main.cpp)
target_compile_options(phenex PRIVATE -Wall -Wextra -Wpedantic -Werror)
target_link_libraries(phenex PRIVATE phenex_core)

enable_testing()

add_executable(phenex_tests tests/test_contract.cpp)
target_compile_options(phenex_tests PRIVATE -Wall -Wextra -Wpedantic -Werror)
target_include_directories(phenex_tests SYSTEM PRIVATE "${CMAKE_SOURCE_DIR}/third_party/qwentts.cpp/src")
target_link_libraries(phenex_tests PRIVATE phenex_core)
add_test(NAME phenex_tests COMMAND phenex_tests)
