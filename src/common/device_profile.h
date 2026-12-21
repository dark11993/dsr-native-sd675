#pragma once
// Built-in settings presets for devices the defaults are too heavy for (settings.txt `device_profile`).
// Detection is a pure function of strings read from the system, so it can be tested on the host.

#include <string>
#include <utility>
#include <vector>

namespace dsr::device {

enum class Profile { None, Sd675Adreno612 };

// soc_model: ro.soc.model ("SM6150" for the Snapdragon 675, "SM7150" on the Galaxy A70; empty on Android 11 and older).
// gpu_model: /sys/class/kgsl/kgsl-3d0/gpu_model ("Adreno612"; empty when unreadable).
// setting: settings.txt device_profile: "auto" (detect), "off" (never), "sd675" (force).
// The GPU decides first (Adreno 612 is what the preset is tuned for, whichever driver, system or Turnip, runs it);
// the SoC model is the fallback when the GPU file cannot be read.
Profile Detect(const std::string& soc_model, const std::string& gpu_model, const std::string& setting);

const char* Name(Profile p);

// The settings the profile sets: key / value as written in settings.txt. Only keys settings.txt does not name
// are set (see android_main.cpp ApplyDeviceProfile), once.
const std::vector<std::pair<const char*, const char*>>& Preset(Profile p);

}  // namespace dsr::device
