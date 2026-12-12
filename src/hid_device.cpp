#include "hid_device.hpp"

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#include <hidsdi.h>
#include <hidpi.h>
#include <setupapi.h>

#include <cstring>

namespace g27 {

namespace {

std::string format_win32_error(DWORD err) {
    char buf[256] = {};
    const DWORD len = FormatMessageA(
        FORMAT_MESSAGE_FROM_SYSTEM | FORMAT_MESSAGE_IGNORE_INSERTS,
        nullptr,
        err,
        MAKELANGID(LANG_NEUTRAL, SUBLANG_DEFAULT),
        buf,
        sizeof(buf),
        nullptr
    );
    if (len == 0) {
        return "Win32 error " + std::to_string(err);
    }
    return std::string(buf, len);
}

} // namespace

std::vector<DetectedDevice> enumerate_g27_devices() {
    std::vector<DetectedDevice> result;

    GUID hid_guid{};
    HidD_GetHidGuid(&hid_guid);

    HDEVINFO dev_info = SetupDiGetClassDevsW(
        &hid_guid,
        nullptr,
        nullptr,
        DIGCF_PRESENT | DIGCF_DEVICEINTERFACE
    );
    if (dev_info == INVALID_HANDLE_VALUE) {
        return result;
    }

    SP_DEVICE_INTERFACE_DATA iface_data{};
    iface_data.cbSize = sizeof(iface_data);

    for (DWORD idx = 0; SetupDiEnumDeviceInterfaces(dev_info, nullptr, &hid_guid, idx, &iface_data); ++idx) {
        DWORD required_size = 0;
        SetupDiGetDeviceInterfaceDetailW(dev_info, &iface_data, nullptr, 0, &required_size, nullptr);
        if (required_size == 0) {
            continue;
        }

        std::vector<uint8_t> detail_buf(required_size);
        auto* detail = reinterpret_cast<SP_DEVICE_INTERFACE_DETAIL_DATA_W*>(detail_buf.data());
        detail->cbSize = sizeof(SP_DEVICE_INTERFACE_DETAIL_DATA_W);

        if (!SetupDiGetDeviceInterfaceDetailW(dev_info, &iface_data, detail, required_size, nullptr, nullptr)) {
            continue;
        }

        HANDLE h = CreateFileW(
            detail->DevicePath,
            0, // Query attributes only; no read/write access required for enumeration
            FILE_SHARE_READ | FILE_SHARE_WRITE,
            nullptr,
            OPEN_EXISTING,
            0,
            nullptr
        );
        if (h == INVALID_HANDLE_VALUE) {
            continue;
        }

        HIDD_ATTRIBUTES attrs{};
        attrs.Size = sizeof(attrs);
        if (HidD_GetAttributes(h, &attrs) && attrs.VendorID == LOGITECH_VID) {
            if (attrs.ProductID == G27_COMPAT_PID || attrs.ProductID == G27_NATIVE_PID) {
                DetectedDevice dev;
                dev.path = detail->DevicePath;
                dev.vid = attrs.VendorID;
                dev.pid = attrs.ProductID;
                dev.mode = (attrs.ProductID == G27_NATIVE_PID) ? DeviceMode::Native900 : DeviceMode::Compat200;

                PHIDP_PREPARSED_DATA preparsed = nullptr;
                if (HidD_GetPreparsedData(h, &preparsed)) {
                    HIDP_CAPS caps{};
                    if (HidP_GetCaps(preparsed, &caps) == HIDP_STATUS_SUCCESS) {
                        dev.output_report_len = caps.OutputReportByteLength;
                        dev.input_report_len = caps.InputReportByteLength;
                    }
                    HidD_FreePreparsedData(preparsed);
                }

                // Only keep interfaces that actually accept output reports (the wheel interface).
                if (dev.output_report_len >= 8) {
                    result.push_back(std::move(dev));
                }
            }
        }

        CloseHandle(h);
    }

    SetupDiDestroyDeviceInfoList(dev_info);
    return result;
}

bool send_report(const std::wstring& device_path, const Report7& report, std::string* error_out) {
    HANDLE h = CreateFileW(
        device_path.c_str(),
        GENERIC_WRITE | GENERIC_READ,
        FILE_SHARE_READ | FILE_SHARE_WRITE,
        nullptr,
        OPEN_EXISTING,
        0,
        nullptr
    );
    if (h == INVALID_HANDLE_VALUE) {
        if (error_out) {
            *error_out = "CreateFileW failed: " + format_win32_error(GetLastError());
        }
        return false;
    }

    // Windows HID WriteFile requires a leading Report ID byte (0x00).
    uint8_t packet[8] = {};
    packet[0] = 0x00;
    std::memcpy(&packet[1], report.data(), report.size());

    DWORD bytes_written = 0;
    const BOOL ok = WriteFile(h, packet, sizeof(packet), &bytes_written, nullptr);
    if (!ok) {
        if (error_out) {
            *error_out = "WriteFile failed: " + format_win32_error(GetLastError());
        }
        CloseHandle(h);
        return false;
    }

    CloseHandle(h);
    return bytes_written == sizeof(packet);
}

std::optional<DetectedDevice> find_first_g27() {
    auto devices = enumerate_g27_devices();
    if (devices.empty()) {
        return std::nullopt;
    }
    return devices.front();
}

} // namespace g27
