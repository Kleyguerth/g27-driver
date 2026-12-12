#include "g27_protocol.hpp"
#include "hid_device.hpp"
#include "registry_setup.hpp"

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>

#include <cmath>
#include <cstdlib>
#include <iomanip>
#include <iostream>
#include <string>

namespace {

void print_usage() {
    std::cout
        << "g27_ctl - Logitech G27 User-Mode Control Utility\n\n"
        << "Usage:\n"
        << "  g27_ctl status              Show connected G27 status and mode\n"
        << "  g27_ctl native              Switch G27 from 200-deg compat mode to 900-deg native mode\n"
        << "  g27_ctl range <40..900> [--softlock]     Set range (optional boundary spring)\n"
        << "  g27_ctl softlock <40..900|off>             Enable/disable boundary spring on slot 3\n"
        << "  g27_ctl leds <0..31>        Set RPM shift LEDs bitmask (0=off, 31=all on)\n"
        << "  g27_ctl led-sweep           Run a quick RPM LED sweep animation\n"
        << "  g27_ctl autocenter <0..255> Set hardware centering spring strength (0=off)\n"
        << "  g27_ctl ffb-test            Pulse a gentle left/right constant force and stop\n"
        << "  g27_ctl spring-diag         Test 0x01 vs 0x0B spring commands interactively\n"
        << "  g27_ctl stop                Stop all Force Feedback forces\n"
        << "  g27_ctl register            Register 64/32-bit DirectInput FFB DLLs (Admin)\n"
        << "  g27_ctl unregister          Unregister DirectInput FFB DLLs (Admin)\n";
}

const char* mode_name(g27::DeviceMode mode) {
    switch (mode) {
    case g27::DeviceMode::Native900:
        return "Native G27 (PID 0xC29B, 900-deg capable)";
    case g27::DeviceMode::Compat200:
        return "Compatibility Mode (PID 0xC294, 200-deg)";
    default:
        return "Unknown";
    }
}

bool send_or_report_error(const g27::DetectedDevice& dev, const g27::Report7& rep) {
    std::string err;
    if (!g27::send_report(dev.path, rep, &err)) {
        std::cerr << "Error sending HID report: " << err << "\n";
        return false;
    }
    return true;
}

} // namespace

int main(int argc, char** argv) {
    if (argc < 2) {
        print_usage();
        return 1;
    }

    const std::string cmd = argv[1];

    if (cmd == "register") {
        std::string err;
        if (!g27::register_ffb_driver(&err)) {
            std::cerr << "Failed to register FFB driver: " << err << "\n";
            return 1;
        }
        std::cout << "Registered 64-bit and 32-bit G27 DirectInput FFB driver.\n";
        return 0;
    }

    if (cmd == "unregister") {
        std::string err;
        if (!g27::unregister_ffb_driver(&err)) {
            std::cerr << "Failed to unregister FFB driver: " << err << "\n";
            return 1;
        }
        std::cout << "Unregistered G27 DirectInput FFB driver.\n";
        return 0;
    }

    auto dev_opt = g27::find_first_g27();

    if (cmd == "status") {
        auto devs = g27::enumerate_g27_devices();
        if (devs.empty()) {
            std::cout << "No Logitech G27 detected (VID 0x046D, PID 0xC294 or 0xC29B).\n";
            return 1;
        }
        for (size_t i = 0; i < devs.size(); ++i) {
            const auto& d = devs[i];
            std::cout << "Device #" << i << ":\n"
                      << "  VID/PID: 0x" << std::hex << std::uppercase << std::setw(4) << std::setfill('0') << d.vid
                      << ":0x" << std::setw(4) << d.pid << std::dec << "\n"
                      << "  Mode:    " << mode_name(d.mode) << "\n"
                      << "  Reports: in=" << d.input_report_len << "B, out=" << d.output_report_len << "B\n";
        }
        return 0;
    }

    if (!dev_opt) {
        std::cerr << "No Logitech G27 detected. Plug in the wheel and try again.\n";
        return 1;
    }

    const auto dev = *dev_opt;

    if (cmd == "native") {
        if (dev.mode == g27::DeviceMode::Native900) {
            std::cout << "Wheel is already in Native G27 mode (0xC29B).\n";
            return 0;
        }
        std::cout << "Sending native mode switch to 0xC294...\n";
        if (!send_or_report_error(dev, g27::cmd_native_mode_step1())) return 1;
        Sleep(50);
        if (!send_or_report_error(dev, g27::cmd_native_mode_step2())) return 1;

        std::cout << "Waiting for USB re-enumeration as 0xC29B...\n";
        for (int i = 0; i < 30; ++i) {
            Sleep(200);
            auto next = g27::find_first_g27();
            if (next && next->mode == g27::DeviceMode::Native900) {
                send_or_report_error(*next, g27::cmd_autocenter_off());
                send_or_report_error(*next, g27::cmd_set_range(900));
                std::cout << "Switched to Native G27 mode (0xC29B, 900 deg)!\n";
                return 0;
            }
        }
        std::cerr << "Timed out waiting for 0xC29B. Run 'g27_ctl status' in a moment to check.\n";
        return 1;
    }

    if (dev.mode != g27::DeviceMode::Native900) {
        std::cerr << "Wheel is in 200-deg compatibility mode (0xC294). Run 'g27_ctl native' first.\n";
        return 1;
    }

    if (cmd == "range") {
        if (argc < 3) {
            std::cerr << "Usage: g27_ctl range <40..900> [--softlock]\n";
            return 1;
        }
        const int deg = std::clamp(std::atoi(argv[2]), 40, 900);
        const bool with_softlock = (argc >= 4 && std::string(argv[3]) == "--softlock");
        if (!send_or_report_error(dev, g27::cmd_set_range(static_cast<uint16_t>(deg)))) return 1;
        if (!send_or_report_error(dev, g27::cmd_autocenter_off())) return 1;
        if (with_softlock) {
            if (!send_or_report_error(dev, g27::cmd_softlock_spring(3, static_cast<uint16_t>(deg)))) return 1;
        }
        std::cout << "Set wheel rotation range to " << deg << " degrees"
                  << (with_softlock && deg < 900 ? " (with boundary spring)." : ".") << "\n";
        return 0;
    }

    if (cmd == "softlock") {
        if (argc < 3) {
            std::cerr << "Usage: g27_ctl softlock <40..900|off>\n";
            return 1;
        }
        const std::string arg = argv[2];
        if (arg == "off") {
            if (!send_or_report_error(dev, g27::cmd_stop_slot(3))) return 1;
            std::cout << "Soft-lock boundary spring disabled (slot 3 stopped).\n";
            return 0;
        }
        const int deg = std::clamp(std::atoi(arg.c_str()), 40, 900);
        if (!send_or_report_error(dev, g27::cmd_autocenter_off())) return 1;
        if (!send_or_report_error(dev, g27::cmd_softlock_spring(3, static_cast<uint16_t>(deg)))) return 1;
        if (deg >= 900) {
            std::cout << "Soft-lock boundary spring disabled (900 deg uses physical stop).\n";
        } else {
            std::cout << "Enabled boundary spring (0x0B) for " << deg << " deg on slot 3.\n";
        }
        return 0;
    }

    if (cmd == "leds") {
        if (argc < 3) {
            std::cerr << "Usage: g27_ctl leds <0..31>\n";
            return 1;
        }
        const int mask = std::atoi(argv[2]);
        if (!send_or_report_error(dev, g27::cmd_set_leds(static_cast<uint8_t>(mask)))) return 1;
        std::cout << "Set RPM LEDs mask to " << (mask & 0x1F) << ".\n";
        return 0;
    }

    if (cmd == "led-sweep") {
        const uint8_t seq[] = {0x00, 0x01, 0x03, 0x07, 0x0F, 0x1F, 0x0F, 0x07, 0x03, 0x01, 0x00};
        for (uint8_t mask : seq) {
            if (!send_or_report_error(dev, g27::cmd_set_leds(mask))) return 1;
            Sleep(120);
        }
        std::cout << "LED sweep complete.\n";
        return 0;
    }

    if (cmd == "autocenter") {
        if (argc < 3) {
            std::cerr << "Usage: g27_ctl autocenter <0..255>\n";
            return 1;
        }
        const int val = std::clamp(std::atoi(argv[2]), 0, 255);
        if (val == 0) {
            if (!send_or_report_error(dev, g27::cmd_autocenter_off())) return 1;
            std::cout << "Auto-center spring disabled.\n";
        } else {
            const uint8_t clip = static_cast<uint8_t>(val);
            if (!send_or_report_error(dev, g27::cmd_autocenter_params(0x07, 0x07, clip))) return 1;
            if (!send_or_report_error(dev, g27::cmd_autocenter_on())) return 1;
            std::cout << "Auto-center spring enabled (clip=" << val << ").\n";
        }
        return 0;
    }

    if (cmd == "ffb-test") {
        std::cout << "Pulsing gentle left force...\n";
        if (!send_or_report_error(dev, g27::cmd_constant_force(0, 0x60))) return 1;
        Sleep(350);
        std::cout << "Pulsing gentle right force...\n";
        if (!send_or_report_error(dev, g27::cmd_constant_force(0, 0xA0))) return 1;
        Sleep(350);
        if (!send_or_report_error(dev, g27::cmd_stop_all_forces())) return 1;
        std::cout << "FFB pulse test complete.\n";
        return 0;
    }

    if (cmd == "spring-diag") {
        auto wait_step = [](const char* label) {
            std::cout << label << " -> Try turning wheel, then press Enter...";
            std::string line;
            std::getline(std::cin, line);
        };
        send_or_report_error(dev, g27::cmd_stop_all_forces());
        send_or_report_error(dev, g27::cmd_spring_force(0, 0x80, 0x80, 7, 7, 0, 0, 255));
        wait_step("[1/4] Standard Spring (0x01) slot 0, center deadband (0x80), k=7");
        send_or_report_error(dev, g27::cmd_stop_all_forces());

        send_or_report_error(dev, g27::cmd_hires_spring_force(0, 0x80, 0x80, 15, 15, 0, 0, 255));
        wait_step("[2/4] Hi-Res Spring (0x0B) slot 0, center deadband (0x80), k=15");
        send_or_report_error(dev, g27::cmd_stop_all_forces());

        send_or_report_error(dev, g27::cmd_hires_spring_force(3, 0x80, 0x80, 15, 15, 0, 0, 255));
        wait_step("[3/4] Hi-Res Spring (0x0B) slot 3, center deadband (0x80), k=15");
        send_or_report_error(dev, g27::cmd_stop_all_forces());

        send_or_report_error(dev, g27::cmd_hires_spring_force(3, 77, 179, 15, 15, 0, 0, 255));
        wait_step("[4/4] Hi-Res Spring (0x0B) slot 3, 360-deg bounds (d1=77, d2=179), k=15");
        send_or_report_error(dev, g27::cmd_stop_all_forces());
        return 0;
    }

    if (cmd == "stop") {
        if (!send_or_report_error(dev, g27::cmd_stop_all_forces())) return 1;
        std::cout << "Stopped all FFB forces.\n";
        return 0;
    }

    print_usage();
    return 1;
}
