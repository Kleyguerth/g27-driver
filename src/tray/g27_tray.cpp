#include "g27_protocol.hpp"
#include "hid_device.hpp"

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#include <dbt.h>
#include <hidsdi.h>
#include <shellapi.h>

#include <algorithm>
#include <cstdint>
#include <filesystem>
#include <string>

namespace {

constexpr UINT WM_TRAYICON = WM_APP + 1;
constexpr UINT_PTR TIMER_DEBOUNCE_INIT = 1;
constexpr UINT TRAY_ICON_ID = 1001;

enum MenuId : UINT {
    IDM_STATUS_HEADER = 2000,
    IDM_RANGE_270     = 2001,
    IDM_RANGE_360     = 2002,
    IDM_RANGE_540     = 2003,
    IDM_RANGE_720     = 2004,
    IDM_RANGE_900     = 2005,
    IDM_AC_OFF        = 2010,
    IDM_AC_LOW        = 2011,
    IDM_AC_MED        = 2012,
    IDM_AC_HIGH       = 2013,
    IDM_SOFTLOCK      = 2015,
    IDM_APPLY_NOW     = 2020,
    IDM_LED_SWEEP     = 2021,
    IDM_STOP_FFB      = 2022,
    IDM_AUTOSTART     = 2030,
    IDM_EXIT          = 2099
};

struct TrayConfig {
    uint16_t range_deg = 900;
    uint8_t autocenter = 0; // 0 = off, 64 = low, 128 = med, 255 = high
    bool softlock = false;
};

TrayConfig g_cfg{};
std::wstring g_ini_path;
std::wstring g_exe_path;
NOTIFYICONDATAW g_nid{};
HDEVNOTIFY g_dev_notify = nullptr;

constexpr wchar_t RUN_REG_PATH[] = L"Software\\Microsoft\\Windows\\CurrentVersion\\Run";
constexpr wchar_t RUN_VAL_NAME[] = L"G27UserModeDriverTray";

void init_paths() {
    wchar_t buf[MAX_PATH] = {};
    GetModuleFileNameW(nullptr, buf, MAX_PATH);
    g_exe_path = buf;
    g_ini_path = (std::filesystem::path(buf).parent_path() / L"g27_settings.ini").wstring();
}

void load_config() {
    const int deg = GetPrivateProfileIntW(L"Wheel", L"RangeDegrees", 900, g_ini_path.c_str());
    const int ac = GetPrivateProfileIntW(L"Wheel", L"AutoCenter", 0, g_ini_path.c_str());
    const int sl = GetPrivateProfileIntW(L"Wheel", L"SoftLock", 0, g_ini_path.c_str());
    g_cfg.range_deg = static_cast<uint16_t>(std::clamp(deg, 40, 900));
    g_cfg.autocenter = static_cast<uint8_t>(std::clamp(ac, 0, 255));
    g_cfg.softlock = (sl != 0);
}

void save_config() {
    WritePrivateProfileStringW(L"Wheel", L"RangeDegrees", std::to_wstring(g_cfg.range_deg).c_str(), g_ini_path.c_str());
    WritePrivateProfileStringW(L"Wheel", L"AutoCenter", std::to_wstring(g_cfg.autocenter).c_str(), g_ini_path.c_str());
    WritePrivateProfileStringW(L"Wheel", L"SoftLock", g_cfg.softlock ? L"1" : L"0", g_ini_path.c_str());
}

bool is_autostart_enabled() {
    HKEY key = nullptr;
    if (RegOpenKeyExW(HKEY_CURRENT_USER, RUN_REG_PATH, 0, KEY_READ, &key) != ERROR_SUCCESS) {
        return false;
    }
    DWORD type = 0;
    const LONG rc = RegQueryValueExW(key, RUN_VAL_NAME, nullptr, &type, nullptr, nullptr);
    RegCloseKey(key);
    return rc == ERROR_SUCCESS;
}

void set_autostart_enabled(bool enable) {
    HKEY key = nullptr;
    if (RegCreateKeyExW(HKEY_CURRENT_USER, RUN_REG_PATH, 0, nullptr, 0, KEY_WRITE, nullptr, &key, nullptr) != ERROR_SUCCESS) {
        return;
    }
    if (enable) {
        const std::wstring quoted = L"\"" + g_exe_path + L"\"";
        const DWORD bytes = static_cast<DWORD>((quoted.size() + 1) * sizeof(wchar_t));
        RegSetValueExW(key, RUN_VAL_NAME, 0, REG_SZ, reinterpret_cast<const BYTE*>(quoted.c_str()), bytes);
    } else {
        RegDeleteValueW(key, RUN_VAL_NAME);
    }
    RegCloseKey(key);
}

void update_tooltip() {
    auto dev = g27::find_first_g27();
    std::wstring tip;
    if (!dev) {
        tip = L"G27 Driver: Disconnected";
    } else if (dev->mode == g27::DeviceMode::Compat200) {
        tip = L"G27 Driver: Switching to 900°...";
    } else {
        tip = L"G27 Driver: Native (" + std::to_wstring(g_cfg.range_deg) + L"°)";
    }
    wcsncpy_s(g_nid.szTip, tip.c_str(), _TRUNCATE);
    Shell_NotifyIconW(NIM_MODIFY, &g_nid);
}

void apply_profile_to_wheel() {
    auto dev = g27::find_first_g27();
    if (!dev) {
        update_tooltip();
        return;
    }

    if (dev->mode == g27::DeviceMode::Compat200) {
        g27::send_report(dev->path, g27::cmd_native_mode_step1());
        Sleep(50);
        g27::send_report(dev->path, g27::cmd_native_mode_step2());
        // Wheel will re-enumerate as 0xC29B and trigger another DBT_DEVICEARRIVAL.
        update_tooltip();
        return;
    }

    if (dev->mode == g27::DeviceMode::Native900) {
        g27::send_report(dev->path, g27::cmd_set_range(g_cfg.range_deg));
        if (g_cfg.autocenter == 0) {
            g27::send_report(dev->path, g27::cmd_autocenter_off());
        } else {
            g27::send_report(dev->path, g27::cmd_autocenter_params(0x07, 0x07, g_cfg.autocenter));
            g27::send_report(dev->path, g27::cmd_autocenter_on());
        }
        if (g_cfg.softlock && g_cfg.range_deg < 900) {
            g27::send_report(dev->path, g27::cmd_softlock_spring(3, g_cfg.range_deg));
        } else {
            g27::send_report(dev->path, g27::cmd_stop_slot(3));
        }
    }
    update_tooltip();
}

void show_context_menu(HWND hwnd) {
    HMENU menu = CreatePopupMenu();
    HMENU range_menu = CreatePopupMenu();
    HMENU ac_menu = CreatePopupMenu();

    auto dev = g27::find_first_g27();
    std::wstring status_str = L"G27: Not connected";
    if (dev) {
        status_str = (dev->mode == g27::DeviceMode::Native900)
            ? L"G27: Native Mode (0xC29B)"
            : L"G27: Compat Mode (0xC294)";
    }

    AppendMenuW(menu, MF_STRING | MF_DISABLED, IDM_STATUS_HEADER, status_str.c_str());
    AppendMenuW(menu, MF_SEPARATOR, 0, nullptr);

    auto add_range = [&](UINT id, uint16_t deg, const wchar_t* label) {
        UINT flags = MF_STRING | (g_cfg.range_deg == deg ? MF_CHECKED : MF_UNCHECKED);
        AppendMenuW(range_menu, flags, id, label);
    };
    add_range(IDM_RANGE_270, 270, L"270°");
    add_range(IDM_RANGE_360, 360, L"360°");
    add_range(IDM_RANGE_540, 540, L"540°");
    add_range(IDM_RANGE_720, 720, L"720°");
    add_range(IDM_RANGE_900, 900, L"900° (Full)");
    AppendMenuW(menu, MF_POPUP, reinterpret_cast<UINT_PTR>(range_menu), L"Rotation Range");

    auto add_ac = [&](UINT id, uint8_t val, const wchar_t* label) {
        UINT flags = MF_STRING | (g_cfg.autocenter == val ? MF_CHECKED : MF_UNCHECKED);
        AppendMenuW(ac_menu, flags, id, label);
    };
    add_ac(IDM_AC_OFF, 0, L"Off (Recommended for sims)");
    add_ac(IDM_AC_LOW, 64, L"Low");
    add_ac(IDM_AC_MED, 128, L"Medium");
    add_ac(IDM_AC_HIGH, 255, L"High");
    AppendMenuW(menu, MF_POPUP, reinterpret_cast<UINT_PTR>(ac_menu), L"Desktop Auto-Center");
    AppendMenuW(menu, MF_STRING | (g_cfg.softlock ? MF_CHECKED : MF_UNCHECKED), IDM_SOFTLOCK, L"Boundary Spring (Soft-Lock)");

    AppendMenuW(menu, MF_SEPARATOR, 0, nullptr);
    AppendMenuW(menu, MF_STRING, IDM_APPLY_NOW, L"Apply / Switch to Native Now");
    AppendMenuW(menu, MF_STRING, IDM_LED_SWEEP, L"Test RPM LEDs");
    AppendMenuW(menu, MF_STRING, IDM_STOP_FFB, L"Stop All Forces");
    AppendMenuW(menu, MF_SEPARATOR, 0, nullptr);
    AppendMenuW(menu, MF_STRING | (is_autostart_enabled() ? MF_CHECKED : MF_UNCHECKED), IDM_AUTOSTART, L"Start with Windows");
    AppendMenuW(menu, MF_SEPARATOR, 0, nullptr);
    AppendMenuW(menu, MF_STRING, IDM_EXIT, L"Exit");

    POINT pt{};
    GetCursorPos(&pt);
    SetForegroundWindow(hwnd);
    TrackPopupMenu(menu, TPM_RIGHTBUTTON, pt.x, pt.y, 0, hwnd, nullptr);
    PostMessageW(hwnd, WM_NULL, 0, 0);

    DestroyMenu(menu);
}

LRESULT CALLBACK wnd_proc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
    switch (msg) {
    case WM_CREATE: {
        GUID hid_guid{};
        HidD_GetHidGuid(&hid_guid);
        DEV_BROADCAST_DEVICEINTERFACE_W filter{};
        filter.dbcc_size = sizeof(filter);
        filter.dbcc_devicetype = DBT_DEVTYP_DEVICEINTERFACE;
        filter.dbcc_classguid = hid_guid;
        g_dev_notify = RegisterDeviceNotificationW(hwnd, &filter, DEVICE_NOTIFY_WINDOW_HANDLE);
        SetTimer(hwnd, TIMER_DEBOUNCE_INIT, 250, nullptr);
        return 0;
    }
    case WM_DEVICECHANGE:
        if (wp == DBT_DEVICEARRIVAL || wp == DBT_DEVICEREMOVECOMPLETE) {
            SetTimer(hwnd, TIMER_DEBOUNCE_INIT, 300, nullptr);
        }
        return TRUE;
    case WM_TIMER:
        if (wp == TIMER_DEBOUNCE_INIT) {
            KillTimer(hwnd, TIMER_DEBOUNCE_INIT);
            apply_profile_to_wheel();
        }
        return 0;
    case WM_TRAYICON:
        if (lp == WM_RBUTTONUP || lp == WM_LBUTTONUP || lp == WM_CONTEXTMENU) {
            show_context_menu(hwnd);
        }
        return 0;
    case WM_COMMAND:
        switch (LOWORD(wp)) {
        case IDM_RANGE_270: g_cfg.range_deg = 270; save_config(); apply_profile_to_wheel(); break;
        case IDM_RANGE_360: g_cfg.range_deg = 360; save_config(); apply_profile_to_wheel(); break;
        case IDM_RANGE_540: g_cfg.range_deg = 540; save_config(); apply_profile_to_wheel(); break;
        case IDM_RANGE_720: g_cfg.range_deg = 720; save_config(); apply_profile_to_wheel(); break;
        case IDM_RANGE_900: g_cfg.range_deg = 900; save_config(); apply_profile_to_wheel(); break;
        case IDM_AC_OFF:    g_cfg.autocenter = 0;   save_config(); apply_profile_to_wheel(); break;
        case IDM_AC_LOW:    g_cfg.autocenter = 64;  save_config(); apply_profile_to_wheel(); break;
        case IDM_AC_MED:    g_cfg.autocenter = 128; save_config(); apply_profile_to_wheel(); break;
        case IDM_AC_HIGH:   g_cfg.autocenter = 255; save_config(); apply_profile_to_wheel(); break;
        case IDM_SOFTLOCK:  g_cfg.softlock = !g_cfg.softlock; save_config(); apply_profile_to_wheel(); break;
        case IDM_APPLY_NOW:
            apply_profile_to_wheel();
            break;
        case IDM_LED_SWEEP:
            if (auto dev = g27::find_first_g27(); dev && dev->mode == g27::DeviceMode::Native900) {
                const uint8_t seq[] = {0x01, 0x03, 0x07, 0x0F, 0x1F, 0x0F, 0x07, 0x03, 0x01, 0x00};
                for (uint8_t m : seq) {
                    g27::send_report(dev->path, g27::cmd_set_leds(m));
                    Sleep(80);
                }
            }
            break;
        case IDM_STOP_FFB:
            if (auto dev = g27::find_first_g27(); dev && dev->mode == g27::DeviceMode::Native900) {
                g27::send_report(dev->path, g27::cmd_stop_all_forces());
                if (g_cfg.softlock && g_cfg.range_deg < 900) {
                    g27::send_report(dev->path, g27::cmd_softlock_spring(3, g_cfg.range_deg));
                }
            }
            break;
        case IDM_AUTOSTART:
            set_autostart_enabled(!is_autostart_enabled());
            break;
        case IDM_EXIT:
            DestroyWindow(hwnd);
            break;
        default:
            break;
        }
        return 0;
    case WM_DESTROY:
        if (g_dev_notify) {
            UnregisterDeviceNotification(g_dev_notify);
            g_dev_notify = nullptr;
        }
        Shell_NotifyIconW(NIM_DELETE, &g_nid);
        PostQuitMessage(0);
        return 0;
    default:
        return DefWindowProcW(hwnd, msg, wp, lp);
    }
}

} // namespace

int WINAPI WinMain(HINSTANCE hInst, HINSTANCE, LPSTR, int) {
    HANDLE mutex = CreateMutexW(nullptr, TRUE, L"Local\\G27UserModeDriverTrayMutex");
    if (mutex && GetLastError() == ERROR_ALREADY_EXISTS) {
        CloseHandle(mutex);
        return 0;
    }

    init_paths();
    load_config();

    constexpr wchar_t CLASS_NAME[] = L"G27DriverTrayWindow";
    WNDCLASSW wc{};
    wc.lpfnWndProc = wnd_proc;
    wc.hInstance = hInst;
    wc.lpszClassName = CLASS_NAME;
    RegisterClassW(&wc);

    HWND hwnd = CreateWindowExW(0, CLASS_NAME, L"G27 Driver Tray", 0, 0, 0, 0, 0, nullptr, nullptr, hInst, nullptr);
    if (!hwnd) {
        if (mutex) CloseHandle(mutex);
        return 1;
    }

    g_nid.cbSize = sizeof(g_nid);
    g_nid.hWnd = hwnd;
    g_nid.uID = TRAY_ICON_ID;
    g_nid.uFlags = NIF_ICON | NIF_MESSAGE | NIF_TIP;
    g_nid.uCallbackMessage = WM_TRAYICON;
    g_nid.hIcon = LoadIconW(nullptr, MAKEINTRESOURCEW(32512)); // IDI_APPLICATION
    wcsncpy_s(g_nid.szTip, L"G27 Driver: Initializing...", _TRUNCATE);
    Shell_NotifyIconW(NIM_ADD, &g_nid);

    MSG msg{};
    while (GetMessageW(&msg, nullptr, 0, 0) > 0) {
        TranslateMessage(&msg);
        DispatchMessageW(&msg);
    }

    if (mutex) CloseHandle(mutex);
    return static_cast<int>(msg.wParam);
}
