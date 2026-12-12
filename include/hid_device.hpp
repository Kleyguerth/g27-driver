#pragma once

#include "g27_protocol.hpp"

#include <cstdint>
#include <optional>
#include <string>
#include <vector>

namespace g27 {

enum class DeviceMode {
    Unknown,
    Compat200, // PID 0xC294
    Native900  // PID 0xC29B
};

struct DetectedDevice {
    std::wstring path;
    uint16_t vid = 0;
    uint16_t pid = 0;
    DeviceMode mode = DeviceMode::Unknown;
    uint16_t output_report_len = 0;
    uint16_t input_report_len = 0;
};

// Enumerate connected Logitech G27 HID interfaces (both 0xC294 and 0xC29B).
std::vector<DetectedDevice> enumerate_g27_devices();

// Open a specific HID device path and send a 7-byte G27 command report.
bool send_report(const std::wstring& device_path, const Report7& report, std::string* error_out = nullptr);

// Convenience: find the first G27 (native or compat) and return its info.
std::optional<DetectedDevice> find_first_g27();

} // namespace g27
