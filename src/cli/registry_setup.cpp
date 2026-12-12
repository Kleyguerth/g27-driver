#include "registry_setup.hpp"
#include "dinput_ffb_driver.hpp"

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>

#include <cstdint>
#include <filesystem>
#include <vector>

namespace g27 {

namespace {

struct DiEffectAttributes {
    DWORD dwEffectId;
    DWORD dwEffType;
    DWORD dwStaticParams;
    DWORD dwDynamicParams;
};

struct EffectRegEntry {
    DWORD id;
    const wchar_t* guid;
    const wchar_t* name;
    DWORD eff_type;
};

// Standard DirectInput effect types (from dinput.h)
constexpr DWORD EFF_CONSTANT = 0x00000001; // DIEFT_CONSTANTFORCE
constexpr DWORD EFF_RAMP     = 0x00000002; // DIEFT_RAMPFORCE
constexpr DWORD EFF_PERIODIC = 0x00000003; // DIEFT_PERIODIC
constexpr DWORD EFF_COND     = 0x00000004; // DIEFT_CONDITION

constexpr DWORD PARAMS_ALL = 0x000003FF;   // DIEP_ALLPARAMS_DX5

const EffectRegEntry kEffects[] = {
    {G27_EFF_CONSTANT_FORCE, L"{13541C20-8E33-11D0-9AD0-00A0C9A06E35}", L"Constant Force", EFF_CONSTANT},
    {G27_EFF_RAMP_FORCE,     L"{13541C21-8E33-11D0-9AD0-00A0C9A06E35}", L"Ramp Force",     EFF_RAMP},
    {G27_EFF_SQUARE,         L"{13541C22-8E33-11D0-9AD0-00A0C9A06E35}", L"Square",         EFF_PERIODIC},
    {G27_EFF_SINE,           L"{13541C23-8E33-11D0-9AD0-00A0C9A06E35}", L"Sine",           EFF_PERIODIC},
    {G27_EFF_TRIANGLE,       L"{13541C24-8E33-11D0-9AD0-00A0C9A06E35}", L"Triangle",       EFF_PERIODIC},
    {G27_EFF_SAWTOOTH_UP,    L"{13541C25-8E33-11D0-9AD0-00A0C9A06E35}", L"Sawtooth Up",    EFF_PERIODIC},
    {G27_EFF_SAWTOOTH_DOWN,  L"{13541C26-8E33-11D0-9AD0-00A0C9A06E35}", L"Sawtooth Down",  EFF_PERIODIC},
    {G27_EFF_SPRING,         L"{13541C27-8E33-11D0-9AD0-00A0C9A06E35}", L"Spring",         EFF_COND},
    {G27_EFF_DAMPER,         L"{13541C28-8E33-11D0-9AD0-00A0C9A06E35}", L"Damper",         EFF_COND},
    {G27_EFF_INERTIA,        L"{13541C29-8E33-11D0-9AD0-00A0C9A06E35}", L"Inertia",        EFF_COND},
    {G27_EFF_FRICTION,       L"{13541C2A-8E33-11D0-9AD0-00A0C9A06E35}", L"Friction",       EFF_COND},
};

constexpr wchar_t OEM_FFB_PATH[] =
    L"SYSTEM\\CurrentControlSet\\Control\\MediaProperties\\PrivateProperties\\Joystick\\OEM\\VID_046D&PID_C29B\\OEMForceFeedback";

std::wstring get_exe_dir() {
    wchar_t buf[MAX_PATH] = {};
    GetModuleFileNameW(nullptr, buf, MAX_PATH);
    return std::filesystem::path(buf).parent_path().wstring();
}

bool set_reg_sz(HKEY root, const wchar_t* subkey, const wchar_t* value_name, const std::wstring& val, REGSAM sam_extra, std::string* err) {
    HKEY key = nullptr;
    const LONG rc = RegCreateKeyExW(root, subkey, 0, nullptr, 0, KEY_WRITE | sam_extra, nullptr, &key, nullptr);
    if (rc != ERROR_SUCCESS) {
        if (err) *err = "RegCreateKeyExW failed (code " + std::to_string(rc) + "). Try running as Administrator.";
        return false;
    }
    const DWORD bytes = static_cast<DWORD>((val.size() + 1) * sizeof(wchar_t));
    const LONG wrc = RegSetValueExW(key, value_name, 0, REG_SZ, reinterpret_cast<const BYTE*>(val.c_str()), bytes);
    RegCloseKey(key);
    if (wrc != ERROR_SUCCESS) {
        if (err) *err = "RegSetValueExW failed (code " + std::to_string(wrc) + ").";
        return false;
    }
    return true;
}

bool set_reg_bin(HKEY root, const wchar_t* subkey, const wchar_t* value_name, const void* data, DWORD size, REGSAM sam_extra, std::string* err) {
    HKEY key = nullptr;
    const LONG rc = RegCreateKeyExW(root, subkey, 0, nullptr, 0, KEY_WRITE | sam_extra, nullptr, &key, nullptr);
    if (rc != ERROR_SUCCESS) {
        if (err) *err = "RegCreateKeyExW failed (code " + std::to_string(rc) + ").";
        return false;
    }
    const LONG wrc = RegSetValueExW(key, value_name, 0, REG_BINARY, reinterpret_cast<const BYTE*>(data), size);
    RegCloseKey(key);
    if (wrc != ERROR_SUCCESS) {
        if (err) *err = "RegSetValueExW failed (code " + std::to_string(wrc) + ").";
        return false;
    }
    return true;
}

bool register_com_server(const std::wstring& dll_path, REGSAM wow_flag, std::string* err) {
    if (!std::filesystem::exists(dll_path)) {
        if (err) *err = "Missing DLL: " + std::filesystem::path(dll_path).string();
        return false;
    }
    const std::wstring clsid_key = std::wstring(L"SOFTWARE\\Classes\\CLSID\\") + G27_FFB_CLSID_STR;
    const std::wstring inproc_key = clsid_key + L"\\InprocServer32";

    if (!set_reg_sz(HKEY_LOCAL_MACHINE, clsid_key.c_str(), nullptr, L"Logitech G27 User-Mode FFB Driver", wow_flag, err)) {
        return false;
    }
    if (!set_reg_sz(HKEY_LOCAL_MACHINE, inproc_key.c_str(), nullptr, dll_path, wow_flag, err)) {
        return false;
    }
    if (!set_reg_sz(HKEY_LOCAL_MACHINE, inproc_key.c_str(), L"ThreadingModel", L"Both", wow_flag, err)) {
        return false;
    }
    return true;
}

} // namespace

bool register_ffb_driver(std::string* error_out) {
    const std::wstring dir = get_exe_dir();
    const std::wstring dll64 = (std::filesystem::path(dir) / L"g27_ffb_x64.dll").wstring();
    const std::wstring dll32 = (std::filesystem::path(dir) / L"g27_ffb_x86.dll").wstring();

    if (!register_com_server(dll64, KEY_WOW64_64KEY, error_out)) return false;
    if (!register_com_server(dll32, KEY_WOW64_32KEY, error_out)) return false;

    if (!set_reg_sz(HKEY_LOCAL_MACHINE, OEM_FFB_PATH, L"CLSID", G27_FFB_CLSID_STR, 0, error_out)) {
        return false;
    }

    const DiEffectAttributes root_attrs{0, 0x000000FF, PARAMS_ALL, PARAMS_ALL};
    if (!set_reg_bin(HKEY_LOCAL_MACHINE, OEM_FFB_PATH, L"Attributes", &root_attrs, sizeof(root_attrs), 0, error_out)) {
        return false;
    }

    for (const auto& e : kEffects) {
        const std::wstring eff_key = std::wstring(OEM_FFB_PATH) + L"\\Effects\\" + e.guid;
        if (!set_reg_sz(HKEY_LOCAL_MACHINE, eff_key.c_str(), nullptr, e.name, 0, error_out)) {
            return false;
        }
        const DiEffectAttributes attrs{e.id, e.eff_type, PARAMS_ALL, PARAMS_ALL};
        if (!set_reg_bin(HKEY_LOCAL_MACHINE, eff_key.c_str(), L"Attributes", &attrs, sizeof(attrs), 0, error_out)) {
            return false;
        }
    }

    return true;
}

bool unregister_ffb_driver(std::string* error_out) {
    const std::wstring clsid_key = std::wstring(L"SOFTWARE\\Classes\\CLSID\\") + G27_FFB_CLSID_STR;
    RegDeleteTreeW(HKEY_LOCAL_MACHINE, OEM_FFB_PATH);

    const LONG rc64 = RegDeleteTreeW(HKEY_LOCAL_MACHINE, clsid_key.c_str());
    HKEY classes32 = nullptr;
    if (RegOpenKeyExW(HKEY_LOCAL_MACHINE, L"SOFTWARE\\Classes\\CLSID", 0, DELETE | KEY_WOW64_32KEY | KEY_READ, &classes32) == ERROR_SUCCESS) {
        RegDeleteTreeW(classes32, G27_FFB_CLSID_STR);
        RegCloseKey(classes32);
    }

    if (rc64 != ERROR_SUCCESS && rc64 != ERROR_FILE_NOT_FOUND) {
        if (error_out) *error_out = "RegDeleteTreeW failed (code " + std::to_string(rc64) + "). Try running as Administrator.";
        return false;
    }
    return true;
}

} // namespace g27
