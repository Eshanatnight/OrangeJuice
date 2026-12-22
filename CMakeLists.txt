cmake_minimum_required(VERSION 3.24)

project(
    OrangeJuice
    VERSION 1.4.1.0
    LANGUAGES C CXX
    DESCRIPTION "Decrypt, Encrypt & Re-sign files encrypted with the Mandarin encryption."
)

# Project-wide C++20 policy (no compiler extensions).
set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

if(APPLE)
    enable_language(OBJC OBJCXX)
endif()

option(ORANGE_BUILD_GUI "Build the ImGui desktop applications (OrangeJuice GUI and GameProfile Editor)" ON)
option(ORANGE_BUILD_TESTS "Build the Catch2 unit test suite" ON)
option(ORANGE_WARNINGS_AS_ERRORS "Treat compiler warnings as errors on project targets" ON)
option(ORANGE_ENABLE_SANITIZERS "Enable AddressSanitizer and UndefinedBehaviorSanitizer" OFF)
option(ORANGE_ENABLE_TSAN "Enable ThreadSanitizer" OFF)
option(ORANGE_ENABLE_LTO "Enable Link-Time Optimization with fat LTO objects on Release builds" ON)

list(APPEND CMAKE_MODULE_PATH "${CMAKE_CURRENT_SOURCE_DIR}/cmake")

include(CompilerWarnings)
include(Dependencies)

# --- LTO (fat objects on Release builds when supported) ---
set(ORANGE_IPO_SUPPORTED OFF)
if(ORANGE_ENABLE_LTO)
    include(CheckIPOSupported)
    check_ipo_supported(RESULT ORANGE_IPO_SUPPORTED OUTPUT ORANGE_IPO_ERROR)
    if(ORANGE_IPO_SUPPORTED)
        if(CMAKE_CXX_COMPILER_ID STREQUAL "GNU")
            foreach(lang C CXX)
                string(REPLACE "-fno-fat-lto-objects" "-ffat-lto-objects"
                    CMAKE_${lang}_COMPILE_OPTIONS_IPO "${CMAKE_${lang}_COMPILE_OPTIONS_IPO}")
                if(NOT "-ffat-lto-objects" IN_LIST CMAKE_${lang}_COMPILE_OPTIONS_IPO)
                    list(APPEND CMAKE_${lang}_COMPILE_OPTIONS_IPO "-ffat-lto-objects")
                endif()
            endforeach()
        elseif(NOT MSVC)
            include(CheckCXXCompilerFlag)
            string(REPLACE ";" " " CMAKE_REQUIRED_FLAGS "${CMAKE_CXX_COMPILE_OPTIONS_IPO}")
            check_cxx_compiler_flag("-ffat-lto-objects" ORANGE_HAS_FAT_LTO_OBJECTS)
            unset(CMAKE_REQUIRED_FLAGS)
            if(ORANGE_HAS_FAT_LTO_OBJECTS)
                foreach(lang C CXX)
                    list(APPEND CMAKE_${lang}_COMPILE_OPTIONS_IPO "-ffat-lto-objects")
                endforeach()
            endif()
        endif()
    else()
        message(WARNING "ORANGE_ENABLE_LTO is ON, but LTO is not supported: ${ORANGE_IPO_ERROR}")
    endif()
endif()

function(orange_configure_lto target_name)
    if(ORANGE_ENABLE_LTO AND ORANGE_IPO_SUPPORTED)
        set_property(TARGET ${target_name} PROPERTY INTERPROCEDURAL_OPTIMIZATION_RELEASE ON)
    endif()
endfunction()

# --- Embedded Game Profiles ---
file(GLOB ORANGE_EMBEDDED_PROFILE_FILES CONFIGURE_DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/_profiles/*.bin")
set(ORANGE_EMBEDDED_PROFILES_CPP "${CMAKE_CURRENT_BINARY_DIR}/generated/embedded_profiles.cpp")
add_custom_command(
    OUTPUT "${ORANGE_EMBEDDED_PROFILES_CPP}"
    COMMAND ${CMAKE_COMMAND}
        "-DPROFILES_DIR=${CMAKE_CURRENT_SOURCE_DIR}/_profiles"
        "-DOUTPUT_FILE=${ORANGE_EMBEDDED_PROFILES_CPP}"
        -P "${CMAKE_CURRENT_SOURCE_DIR}/cmake/EmbedProfiles.cmake"
    DEPENDS
        "${CMAKE_CURRENT_SOURCE_DIR}/cmake/EmbedProfiles.cmake"
        ${ORANGE_EMBEDDED_PROFILE_FILES}
    COMMENT "Embedding game profiles from _profiles/"
    VERBATIM
)

# --- Core Library ---
add_library(orange_juice_core STATIC
    "${ORANGE_EMBEDDED_PROFILES_CPP}"
    src/core/base64.cpp
    src/core/compression.cpp
    src/core/core.cpp
    src/core/crypto.cpp
    src/core/directories.cpp
    src/core/game_profile.cpp
    src/core/gaming_platform.cpp
    src/core/logger.cpp
    src/core/mandarin_deencryptor.cpp
    src/core/mandarin_file.cpp
    src/core/steam_epic_id.cpp
    src/core/urls.cpp
)
target_include_directories(orange_juice_core
    PUBLIC
        "${CMAKE_CURRENT_SOURCE_DIR}/src/core/include"
)
target_compile_definitions(orange_juice_core
    PUBLIC
        ORANGE_APP_VERSION="${PROJECT_VERSION}"
        ORANGE_APP_AUTHOR="Eshanatnight"
)
target_link_libraries(orange_juice_core
    PUBLIC
        Threads::Threads
    PRIVATE
        nlohmann_json::nlohmann_json
        zlibstatic
        brotlienc
        brotlidec
        brotlicommon
        mbedcrypto
)
orange_set_project_warnings(orange_juice_core)
orange_configure_sanitizers(orange_juice_core)
orange_configure_lto(orange_juice_core)

# --- CLI Application ---
add_executable(orange_juice_cli
    src/cli/main.cpp
)
target_link_libraries(orange_juice_cli
    PRIVATE
        orange_juice_core
)
orange_set_project_warnings(orange_juice_cli)
orange_configure_sanitizers(orange_juice_cli)
orange_configure_lto(orange_juice_cli)

# --- GUI Applications (ImGui + GLFW + OpenGL3) ---
if(ORANGE_BUILD_GUI)
    add_library(orange_gui_common STATIC
        src/gui_common/app_window.cpp
        src/gui_common/file_dialogs.cpp
        src/gui_common/image_texture.cpp
    )
    target_include_directories(orange_gui_common
        PUBLIC
            "${CMAKE_CURRENT_SOURCE_DIR}/src/gui_common"
    )
    target_link_libraries(orange_gui_common
        PUBLIC
            orange_juice_core
            imgui_lib
            glfw
            nfd
            stb_headers
            OpenGL::GL
    )
    if(APPLE)
        target_link_libraries(orange_gui_common
            PUBLIC
                "-framework Cocoa"
                "-framework IOKit"
                "-framework CoreVideo"
                "-framework UniformTypeIdentifiers"
        )
    endif()
    orange_set_project_warnings(orange_gui_common)
    orange_configure_sanitizers(orange_gui_common)
    orange_configure_lto(orange_gui_common)

    # OrangeJuice GUI
    add_executable(orange_juice_gui
        src/gui/app_settings.cpp
        src/gui/main.cpp
        src/gui/sound_player.cpp
    )
    target_include_directories(orange_juice_gui
        PRIVATE
            "${CMAKE_CURRENT_SOURCE_DIR}/src/gui"
    )
    target_link_libraries(orange_juice_gui
        PRIVATE
            orange_gui_common
            nlohmann_json::nlohmann_json
            miniaudio_headers
    )
    if(APPLE)
        target_link_libraries(orange_juice_gui
            PRIVATE
                "-framework AudioToolbox"
                "-framework CoreAudio"
                "-framework CoreFoundation"
        )
    endif()
    target_compile_definitions(orange_juice_gui
        PRIVATE
            ORANGE_GUI_ASSETS_DIR="${CMAKE_CURRENT_SOURCE_DIR}/assets"
    )
    orange_set_project_warnings(orange_juice_gui)
    orange_configure_sanitizers(orange_juice_gui)
    orange_configure_lto(orange_juice_gui)

    # GameProfile Editor GUI
    add_executable(game_profile_editor
        src/profile_editor/main.cpp
    )
    target_link_libraries(game_profile_editor
        PRIVATE
            orange_gui_common
    )
    target_compile_definitions(game_profile_editor
        PRIVATE
            ORANGE_PROFILE_EDITOR_ASSETS_DIR="${CMAKE_CURRENT_SOURCE_DIR}/assets"
    )
    orange_set_project_warnings(game_profile_editor)
    orange_configure_sanitizers(game_profile_editor)
    orange_configure_lto(game_profile_editor)

    # Copy runtime assets next to GUI binaries for portable execution.
    add_custom_command(TARGET orange_juice_gui POST_BUILD
        COMMAND ${CMAKE_COMMAND} -E make_directory "$<TARGET_FILE_DIR:orange_juice_gui>/assets"
        COMMAND ${CMAKE_COMMAND} -E copy_if_different
            "${CMAKE_CURRENT_SOURCE_DIR}/assets/IconFont.otf"
            "${CMAKE_CURRENT_SOURCE_DIR}/assets/AppLogo.png"
            "${CMAKE_CURRENT_SOURCE_DIR}/assets/typewriter-machine.wav"
            "$<TARGET_FILE_DIR:orange_juice_gui>/assets"
        COMMENT "Copying OrangeJuice GUI runtime assets"
    )
    add_custom_command(TARGET game_profile_editor POST_BUILD
        COMMAND ${CMAKE_COMMAND} -E make_directory "$<TARGET_FILE_DIR:game_profile_editor>/assets"
        COMMAND ${CMAKE_COMMAND} -E copy_if_different
            "${CMAKE_CURRENT_SOURCE_DIR}/assets/IconFont.otf"
            "$<TARGET_FILE_DIR:game_profile_editor>/assets"
        COMMENT "Copying GameProfile Editor runtime assets"
    )
endif()

# --- Unit Tests ---
if(ORANGE_BUILD_TESTS)
    enable_testing()
    add_subdirectory(tests)
endif()
