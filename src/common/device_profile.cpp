#include "common/device_profile.h"

#include <algorithm>
#include <cctype>

namespace dsr::device {
namespace {
std::string Lower(std::string s) {
    for (char& c : s) c = char(std::tolower(static_cast<unsigned char>(c)));
    return s;
}
}  // namespace

Profile Detect(const std::string& soc_model, const std::string& gpu_model, const std::string& setting) {
    const std::string mode = Lower(setting);
    if (mode == "off") return Profile::None;
    if (mode == "sd675") return Profile::Sd675Adreno612;
    const std::string gpu = Lower(gpu_model), soc = Lower(soc_model);
    // "Adreno612", "Adreno (TM) 612", "Turnip Adreno (TM) 612": the 612 must not start a longer number.
    if (gpu.find("adreno") != std::string::npos) {
        const size_t at = gpu.find("612");
        if (at != std::string::npos && (at + 3 >= gpu.size() || !std::isdigit(static_cast<unsigned char>(gpu[at + 3]))))
            return Profile::Sd675Adreno612;
        return Profile::None;  // a different Adreno: the GPU file is authoritative
    }
    // GPU file unreadable. Samsung's Galaxy A70 (Snapdragon 675) reports ro.soc.model "SM7150" (the Snapdragon 730's
    // id), other phones "SM6150": both. A Snapdragon 730 with an unreadable GPU file would get the preset too;
    // device_profile = off in settings.txt turns it off.
    if (gpu.empty() && (soc == "sm6150" || soc == "sm7150")) return Profile::Sd675Adreno612;
    return Profile::None;
}

const char* Name(Profile p) { return p == Profile::Sd675Adreno612 ? "Snapdragon 675 / Adreno 612" : "none"; }

const std::vector<std::pair<const char*, const char*>>& Preset(Profile p) {
    // 396 lines (render_scale 0.48: about 464x260), the engine's own low-quality
    // switches, no bloom / AO / DoF / motion blur / light shafts, no shadow map pass (the vertex-bound 512 map still cost 4-18 ms), no anisotropic filtering, big
    // textures without their top mip level, a 96 MB geometry cache, and the thread placement for two fast cores
    // (platform.cpp DualFastTuning). fps stays auto (60 / 30 / 20): a fixed 30 on a GPU that renders 15-28 fps shows
    // frames for two, three or four refreshes in an uneven mix (judder); auto moves between rates with even spacing.
    static const std::vector<std::pair<const char*, const char*>> kSd675 = {
        {"render_scale", "0.36"},    {"performance_mode", "1"}, {"lighter_post_fx", "1"},
        {"shadow_quality", "0"},     {"anisotropy", "0"},       {"texture_mip_skip", "1"},
        {"geo_cache_mb", "96"},      {"fps", "auto"},           {"min_fps", "20"},
        {"dual_fast_tuning", "1"},   {"depth_discard", "0"},    {"split_submit", "1"},
        {"fsr_half", "0"},      {"fsr", "1"},             {"fsr_sharpness", "70"},
        {"relaxed_fp", "1"},      {"prepass_small", "600"},
        {"skip_lowres_fx", "1"},  {"skip_prepass", "0"},
    };
    static const std::vector<std::pair<const char*, const char*>> kNone;
    return p == Profile::Sd675Adreno612 ? kSd675 : kNone;
}

}  // namespace dsr::device
