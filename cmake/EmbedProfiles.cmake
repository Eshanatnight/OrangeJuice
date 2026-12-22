if(NOT DEFINED PROFILES_DIR OR NOT DEFINED OUTPUT_FILE)
    message(FATAL_ERROR "PROFILES_DIR and OUTPUT_FILE must be defined.")
endif()

file(GLOB profile_paths "${PROFILES_DIR}/*.bin")
list(SORT profile_paths)

set(entries "")
set(entry_count 0)

foreach(profile_path IN LISTS profile_paths)
    get_filename_component(profile_name "${profile_path}" NAME_WLE)
    file(READ "${profile_path}" profile_data)
    string(REPLACE "\r" "" profile_data "${profile_data}")
    string(REPLACE "\n" "" profile_data "${profile_data}")

    # Escape backslashes and double quotes for the profile display name literal.
    string(REPLACE "\\" "\\\\" escaped_name "${profile_name}")
    string(REPLACE "\"" "\\\"" escaped_name "${escaped_name}")

    if(profile_data MATCHES "\\)ojp\"")
        message(FATAL_ERROR "Embedded profile '${profile_name}' contains forbidden raw-string delimiter.")
    endif()

    string(APPEND entries "    EmbeddedProfile{.name = \"${escaped_name}\", .data = R\"ojp(${profile_data})ojp\"},\n")
    math(EXPR entry_count "${entry_count} + 1")
endforeach()

if(entry_count EQUAL 0)
    set(array_decl "constexpr std::array<EmbeddedProfile, 0> EMBEDDED_PROFILES{};")
else()
    set(array_decl "constexpr std::array<EmbeddedProfile, ${entry_count}> EMBEDDED_PROFILES{{\n${entries}}};")
endif()

get_filename_component(output_dir "${OUTPUT_FILE}" DIRECTORY)
file(MAKE_DIRECTORY "${output_dir}")

file(WRITE "${OUTPUT_FILE}" "#include \"orange/embedded_profiles.hpp\"

#include <array>
#include <optional>
#include <span>
#include <string_view>

namespace orange {
namespace {

${array_decl}

} // namespace

std::span<const EmbeddedProfile> embedded_profiles() noexcept {
    return EMBEDDED_PROFILES;
}

std::optional<EmbeddedProfile> find_embedded_profile(std::string_view name) noexcept {
    if (name.ends_with(\".bin\")) {
        name.remove_suffix(4);
    }
    for (const auto& entry : EMBEDDED_PROFILES) {
        if (entry.name == name) {
            return entry;
        }
    }
    return std::nullopt;
}

} // namespace orange
")
