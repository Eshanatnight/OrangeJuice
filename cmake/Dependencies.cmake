include(FetchContent)

find_package(Threads REQUIRED)

# Silence warnings inside third-party headers when included by project targets.
set(FETCHCONTENT_QUIET OFF)

# --- nlohmann/json (GameProfile & AppSettings JSON) ---
FetchContent_Declare(
    nlohmann_json
    GIT_REPOSITORY https://github.com/nlohmann/json.git
    GIT_TAG v3.12.0
    GIT_SHALLOW TRUE
    SYSTEM
)
set(JSON_BuildTests OFF CACHE BOOL "" FORCE)
set(JSON_Install OFF CACHE BOOL "" FORCE)

# --- zlib (Mandarin compressible Deflate flavor) ---
FetchContent_Declare(
    zlib
    GIT_REPOSITORY https://github.com/madler/zlib.git
    GIT_TAG v1.4
    GIT_SHALLOW TRUE
    SYSTEM
)
set(ZLIB_BUILD_TESTING OFF CACHE BOOL "" FORCE)
set(ZLIB_BUILD_SHARED OFF CACHE BOOL "" FORCE)
set(ZLIB_BUILD_STATIC ON CACHE BOOL "" FORCE)
set(ZLIB_INSTALL OFF CACHE BOOL "" FORCE)

# --- Brotli (Mi5hmasH.AesCrypto container compression) ---
FetchContent_Declare(
    brotli
    GIT_REPOSITORY https://github.com/google/brotli.git
    GIT_TAG v1.2.1
    GIT_SHALLOW TRUE
    SYSTEM
)
set(BROTLI_DISABLE_TESTS ON CACHE BOOL "" FORCE)
set(BROTLI_BUNDLED_MODE ON CACHE BOOL "" FORCE)
set(BUILD_SHARED_LIBS OFF CACHE BOOL "" FORCE)

# --- Mbed TLS (AES-128/256, CBC, MD5, CTR_DRBG CSPRNG) ---
FetchContent_Declare(
    mbedtls
    URL https://github.com/Mbed-TLS/mbedtls/releases/download/mbedtls-3.6.8/mbedtls-3.6.8.tar.bz2
    DOWNLOAD_EXTRACT_TIMESTAMP TRUE
    SYSTEM
)
set(ENABLE_TESTING OFF CACHE BOOL "" FORCE)
set(ENABLE_PROGRAMS OFF CACHE BOOL "" FORCE)
set(USE_SHARED_MBEDTLS_LIBRARY OFF CACHE BOOL "" FORCE)
set(USE_STATIC_MBEDTLS_LIBRARY ON CACHE BOOL "" FORCE)
set(MBEDTLS_FATAL_WARNINGS OFF CACHE BOOL "" FORCE)
set(DISABLE_PACKAGE_CONFIG_AND_INSTALL ON CACHE BOOL "" FORCE)

FetchContent_MakeAvailable(nlohmann_json zlib brotli mbedtls)

# Export zlib headers as SYSTEM for consumers.
if(TARGET zlibstatic)
    target_include_directories(zlibstatic SYSTEM PUBLIC "${zlib_SOURCE_DIR}" "${zlib_BINARY_DIR}")
endif()
if(TARGET brotlienc)
    target_include_directories(brotlienc SYSTEM PUBLIC "${brotli_SOURCE_DIR}/c/include")
endif()
if(TARGET brotlidec)
    target_include_directories(brotlidec SYSTEM PUBLIC "${brotli_SOURCE_DIR}/c/include")
endif()
if(TARGET mbedcrypto)
    target_include_directories(mbedcrypto SYSTEM PUBLIC "${mbedtls_SOURCE_DIR}/include")
endif()

if(ORANGE_BUILD_GUI)
    find_package(OpenGL REQUIRED)

    # --- GLFW ---
    FetchContent_Declare(
        glfw
        GIT_REPOSITORY https://github.com/glfw/glfw.git
        GIT_TAG 3.5.1
        GIT_SHALLOW TRUE
        SYSTEM
    )
    set(GLFW_BUILD_DOCS OFF CACHE BOOL "" FORCE)
    set(GLFW_BUILD_TESTS OFF CACHE BOOL "" FORCE)
    set(GLFW_BUILD_EXAMPLES OFF CACHE BOOL "" FORCE)
    set(GLFW_INSTALL OFF CACHE BOOL "" FORCE)

    # --- Dear ImGui ---
    FetchContent_Declare(
        imgui
        GIT_REPOSITORY https://github.com/ocornut/imgui.git
        GIT_TAG v1.93.1
        GIT_SHALLOW TRUE
        SYSTEM
    )

    # --- nativefiledialog-extended ---
    FetchContent_Declare(
        nfd
        GIT_REPOSITORY https://github.com/btzy/nativefiledialog-extended.git
        GIT_TAG v1.4.1
        GIT_SHALLOW TRUE
        SYSTEM
    )
    set(NFD_BUILD_TESTS OFF CACHE BOOL "" FORCE)
    set(NFD_INSTALL OFF CACHE BOOL "" FORCE)

    # --- stb (stb_image for PNG/JPG/BMP decoding) ---
    FetchContent_Declare(
        stb
        GIT_REPOSITORY https://github.com/nothings/stb.git
        GIT_TAG 21866938dc8288aec83f31bb02e655a0d3847cd7
        GIT_SHALLOW TRUE
        SYSTEM
    )

    # --- miniaudio (WAV completion sound playback) ---
    FetchContent_Declare(
        miniaudio
        GIT_REPOSITORY https://github.com/mackron/miniaudio.git
        GIT_TAG 0.11.26
        GIT_SHALLOW TRUE
        SYSTEM
    )

    FetchContent_MakeAvailable(glfw imgui nfd stb miniaudio)

    # Build Dear ImGui + GLFW + OpenGL3 backends as a static library (no project warnings).
    add_library(imgui_lib STATIC
        "${imgui_SOURCE_DIR}/imgui.cpp"
        "${imgui_SOURCE_DIR}/imgui_draw.cpp"
        "${imgui_SOURCE_DIR}/imgui_tables.cpp"
        "${imgui_SOURCE_DIR}/imgui_widgets.cpp"
        "${imgui_SOURCE_DIR}/backends/imgui_impl_glfw.cpp"
        "${imgui_SOURCE_DIR}/backends/imgui_impl_opengl3.cpp"
    )
    target_include_directories(imgui_lib
        SYSTEM PUBLIC
            "${imgui_SOURCE_DIR}"
            "${imgui_SOURCE_DIR}/backends"
    )
    target_link_libraries(imgui_lib
        PUBLIC
            glfw
            OpenGL::GL
    )
    if(APPLE)
        target_compile_definitions(imgui_lib PUBLIC GL_SILENCE_DEPRECATION)
    endif()

    add_library(stb_headers INTERFACE)
    target_include_directories(stb_headers SYSTEM INTERFACE "${stb_SOURCE_DIR}")

    add_library(miniaudio_headers INTERFACE)
    target_include_directories(miniaudio_headers SYSTEM INTERFACE "${miniaudio_SOURCE_DIR}")
endif()

if(ORANGE_BUILD_TESTS)
    FetchContent_Declare(
        Catch2
        GIT_REPOSITORY https://github.com/catchorg/Catch2.git
        GIT_TAG v3.16.1
        GIT_SHALLOW TRUE
        SYSTEM
    )
    FetchContent_MakeAvailable(Catch2)
endif()
