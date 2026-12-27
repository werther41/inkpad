# The device's Muse connection code, built for the Mac with the same encryption library.
cmake_minimum_required(VERSION 3.22)
project(inkpad_link C CXX)
set(CMAKE_CXX_STANDARD 20)
set(IDF "$ENV{HOME}/esp/esp-idf-v6" CACHE PATH "ESP-IDF folder")
set(ROOT ${CMAKE_CURRENT_SOURCE_DIR}/../..)
set(COMPAT ${CMAKE_BINARY_DIR}/compat)
foreach(name bignum ecp)  # ESP-IDF moved these two headers
    file(WRITE ${COMPAT}/mbedtls/${name}.h "#pragma once\n#define MBEDTLS_DECLARE_PRIVATE_IDENTIFIERS\n#include \"mbedtls/private/${name}.h\"\n")
endforeach()
file(WRITE ${COMPAT}/sdkconfig.h "")
include_directories(${COMPAT})
foreach(off ENABLE_TESTING ENABLE_PROGRAMS GEN_FILES MBEDTLS_FATAL_WARNINGS)
    set(${off} OFF CACHE BOOL "" FORCE)
endforeach()
set(DISABLE_PACKAGE_CONFIG_AND_INSTALL ON CACHE BOOL "" FORCE)
add_subdirectory(${IDF}/components/mbedtls/mbedtls mbedtls EXCLUDE_FROM_ALL)
set(N ${ROOT}/components/noise_core/src)
add_executable(link link_main.cpp ${ROOT}/main/muse_link.cpp ${ROOT}/components/voice/wav.cpp ${ROOT}/components/muse/protocol.cpp ${ROOT}/components/cjson/cJSON.c
    ${N}/ClientSession.cpp ${N}/DeviceAuthInitiator.cpp ${N}/InitiatorHandshake.cpp ${N}/PrivateAuth.cpp ${N}/PsaCryptoBackend.cpp
    ${N}/ServiceCodec.cpp ${N}/Status.cpp ${N}/Transport.cpp ${N}/TransportFrameCodec.cpp)
target_include_directories(link PRIVATE shims ${ROOT}/main ${ROOT}/components/core/include ${ROOT}/components/muse/include
    ${ROOT}/components/cjson ${ROOT}/components/noise_core/include ${ROOT}/components/voice/include
    ${ROOT}/components/notes/include ${ROOT}/components/books/include)
target_compile_options(link PRIVATE -g -Wall -Wextra -fsanitize=address,undefined -fno-sanitize-recover=all)
target_link_options(link PRIVATE -fsanitize=address,undefined)
target_link_libraries(link PRIVATE tfpsacrypto)

file(GLOB MGLS ${ROOT}/components/mg_link_setup/src/*.c ${ROOT}/components/mg_link_setup/src/crypto/*.c)
foreach(kind address,undefined thread)
    string(REGEX REPLACE ",.*" "" name ${kind})
    add_executable(pair_${name} pair_main.cpp ${ROOT}/main/muse_pair.cpp ${MGLS})
    target_include_directories(pair_${name} PRIVATE ${ROOT}/components/voice/include ${ROOT}/components/notes/include ${ROOT}/components/books/include
        ${ROOT}/components/cjson shims ${ROOT}/main ${ROOT}/components/core/include ${ROOT}/components/muse/include
        ${ROOT}/components/mg_link_setup ${ROOT}/components/mg_link_setup/include ${ROOT}/components/mg_link_setup/src
        ${ROOT}/components/mg_link_setup/src/crypto ${ROOT}/components/secure_random/include)
    target_compile_options(pair_${name} PRIVATE -g -fsanitize=${kind})
    target_link_options(pair_${name} PRIVATE -fsanitize=${kind})
endforeach()
