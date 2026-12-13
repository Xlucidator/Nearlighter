#ifndef NEARLIGHTER_APP_OPTIONS_H
#define NEARLIGHTER_APP_OPTIONS_H

#include <nearlighter/render/render_settings.h>

#include <filesystem>

namespace app {

struct SamplingPreset {
    const char* name;
    PathSamplingMode mode;
};

inline constexpr SamplingPreset sampling_presets[] = {
    {"path-scattering", PathSamplingMode::PathScattering},
    {"path-mixture", PathSamplingMode::PathMixture},
    {"direct-nee", PathSamplingMode::DirectNEE},
    {"direct-mis", PathSamplingMode::DirectMIS},
};

inline constexpr const char* samplingName(PathSamplingMode mode) {
    for (const auto& preset : sampling_presets) {
        if (preset.mode == mode) return preset.name;
    }
    return "unknown";
}

inline std::filesystem::path sceneDirectory(const std::filesystem::path& executable) {
    return std::filesystem::absolute(executable).parent_path() / "assets" / "scenes";
}

/** Only bare names are relative to the bundled scene directory. */
inline std::filesystem::path resolveScenePath(std::filesystem::path path,
                                              const std::filesystem::path& executable) {
    if (path.is_absolute() || path.has_parent_path()) return path;
    if (!path.has_extension()) path.replace_extension(".json");
    return sceneDirectory(executable) / path;
}

}  // namespace app

#endif  // NEARLIGHTER_APP_OPTIONS_H
