cmake_minimum_required(VERSION 3.18.1)
project(CustomAI LANGUAGES C CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

# ── Dobby (inline hook engine; static archive) ─────────────────────────────
set(DOBBY_DIR ${CMAKE_SOURCE_DIR}/third_party/Dobby)
set(DOBBY_GENERATE_SHARED OFF CACHE BOOL "" FORCE)
add_subdirectory(${DOBBY_DIR} dobby_build)

# ── KittyMemory (module base + /proc/self/maps validation) ─────────────────
set(KITTY_DIR ${CMAKE_SOURCE_DIR}/third_party/KittyMemory/KittyMemory)

# ── llama.cpp (on-device inference; CPU-only for mobile) ────────────────────
set(LLAMA_DIR ${CMAKE_SOURCE_DIR}/third_party/llama.cpp)
set(GGML_OPENMP          OFF CACHE BOOL "" FORCE)
set(GGML_LLAMAFILE       OFF CACHE BOOL "" FORCE)
set(GGML_NATIVE          OFF CACHE BOOL "" FORCE)   # never -march=native when cross-compiling
set(LLAMA_CURL           OFF CACHE BOOL "" FORCE)
set(LLAMA_BUILD_TESTS    OFF CACHE BOOL "" FORCE)
set(LLAMA_BUILD_EXAMPLES OFF CACHE BOOL "" FORCE)
set(LLAMA_BUILD_TOOLS    OFF CACHE BOOL "" FORCE)
add_subdirectory(${LLAMA_DIR} llama_build)

# ── Our library ─────────────────────────────────────────────────────────────
add_library(CustomAI SHARED
    src/CustomAI.cpp
    src/LlamaBridge.cpp
    ${KITTY_DIR}/KittyMemory.cpp
    ${KITTY_DIR}/MemoryPatch.cpp
    ${KITTY_DIR}/MemoryBackup.cpp
)

target_include_directories(CustomAI PRIVATE
    ${CMAKE_SOURCE_DIR}/src
    ${CMAKE_SOURCE_DIR}/third_party
    ${CMAKE_SOURCE_DIR}/third_party/KittyMemory
    ${DOBBY_DIR}/include
    ${LLAMA_DIR}/include
    ${LLAMA_DIR}/ggml/include
)

target_link_libraries(CustomAI dobby llama ggml log)

target_compile_options(CustomAI PRIVATE -O2 -fvisibility=hidden)
target_link_options(CustomAI PRIVATE -Wl,--gc-sections)
