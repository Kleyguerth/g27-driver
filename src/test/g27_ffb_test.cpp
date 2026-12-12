#include "dinput_ffb_driver.hpp"
#include "g27_protocol.hpp"

#include <cassert>
#include <filesystem>
#include <iostream>
#include <string>

namespace {

using FnDllGetClassObject = HRESULT(STDAPICALLTYPE*)(REFCLSID, REFIID, LPVOID*);
using FnDllCanUnloadNow = HRESULT(STDAPICALLTYPE*)();

#define CHECK(expr)                                                                 \
    do {                                                                            \
        if (!(expr)) {                                                              \
            std::cerr << "FAIL: " #expr " (line " << __LINE__ << ")\n";             \
            return 1;                                                               \
        }                                                                           \
    } while (0)

#define CHECK_HR(hr)                                                                \
    do {                                                                            \
        const HRESULT _hr = (hr);                                                   \
        if (FAILED(_hr)) {                                                          \
            std::cerr << "FAIL HR=0x" << std::hex << _hr << std::dec                \
                      << " at line " << __LINE__ << "\n";                           \
            return 1;                                                               \
        }                                                                           \
    } while (0)

} // namespace

int main() {
    // 1. Verify protocol report builders
    CHECK(g27::cmd_native_mode_step1() == (g27::Report7{0xF8, 0x0A, 0x00, 0x00, 0x00, 0x00, 0x00}));
    CHECK(g27::cmd_native_mode_step2() == (g27::Report7{0xF8, 0x09, 0x04, 0x01, 0x00, 0x00, 0x00}));
    CHECK(g27::cmd_set_range(900) == (g27::Report7{0xF8, 0x81, 0x84, 0x03, 0x00, 0x00, 0x00}));
    CHECK(g27::cmd_set_range(10) == (g27::Report7{0xF8, 0x81, 0x28, 0x00, 0x00, 0x00, 0x00}));
    CHECK(g27::cmd_set_range(1500) == (g27::Report7{0xF8, 0x81, 0x84, 0x03, 0x00, 0x00, 0x00}));
    CHECK(g27::cmd_set_leds(0x1F) == (g27::Report7{0xF8, 0x12, 0x1F, 0x00, 0x00, 0x00, 0x00}));
    CHECK(g27::cmd_constant_force(0, 0x80) == (g27::Report7{0x11, 0x00, 0x80, 0x00, 0x00, 0x00, 0x00}));
    CHECK(g27::cmd_constant_force(3, 0xFF) == (g27::Report7{0x81, 0x00, 0xFF, 0x00, 0x00, 0x00, 0x00}));
    CHECK(g27::cmd_hires_spring_force(3, 77, 179, 15, 15, 0, 0, 255) == (g27::Report7{0x81, 0x0B, 77, 179, 0xFF, 0x00, 255}));
    CHECK(g27::cmd_softlock_spring(3, 360) == (g27::Report7{0x81, 0x0B, 77, 179, 0xFF, 0x00, 255}));
    CHECK(g27::cmd_softlock_spring(3, 900) == g27::cmd_stop_slot(3));

    // 2. Load the matching architecture FFB DLL from the same directory as this test exe
    wchar_t exe_buf[MAX_PATH] = {};
    GetModuleFileNameW(nullptr, exe_buf, MAX_PATH);
#ifdef _WIN64
    const wchar_t* dll_name = L"g27_ffb_x64.dll";
    const char* arch = "x64";
#else
    const wchar_t* dll_name = L"g27_ffb_x86.dll";
    const char* arch = "x86";
#endif
    const std::wstring dll_path = (std::filesystem::path(exe_buf).parent_path() / dll_name).wstring();

    HMODULE mod = LoadLibraryW(dll_path.c_str());
    CHECK(mod != nullptr);

    auto pGetClassObject = reinterpret_cast<FnDllGetClassObject>(
        reinterpret_cast<void*>(GetProcAddress(mod, "DllGetClassObject")));
    auto pCanUnloadNow = reinterpret_cast<FnDllCanUnloadNow>(
        reinterpret_cast<void*>(GetProcAddress(mod, "DllCanUnloadNow")));
    CHECK(pGetClassObject != nullptr);
    CHECK(pCanUnloadNow != nullptr);
    CHECK(pCanUnloadNow() == S_OK);

    // 3. Instantiate IClassFactory and IDirectInputEffectDriver
    IClassFactory* factory = nullptr;
    CHECK_HR(pGetClassObject(CLSID_G27FfbDriver, IID_IClassFactory, reinterpret_cast<void**>(&factory)));
    CHECK(factory != nullptr);
    CHECK(pCanUnloadNow() == S_FALSE);

    IDirectInputEffectDriver* drv = nullptr;
    CHECK_HR(factory->CreateInstance(nullptr, IID_IDirectInputEffectDriver_Local, reinterpret_cast<void**>(&drv)));
    factory->Release();
    CHECK(drv != nullptr);

    // 4. Exercise COM lifecycle & effect commands (safe without physical wheel attached)
    DIDRIVERVERSIONS vers{};
    vers.dwSize = sizeof(vers);
    CHECK_HR(drv->GetVersions(&vers));
    CHECK(vers.dwFFDriverVersion == 0x0100);

    DIDEVICESTATE state{};
    state.dwSize = sizeof(state);
    CHECK_HR(drv->GetForceFeedbackState(0, &state));
    CHECK((state.dwState & DIGFFS_EMPTY) != 0);
    CHECK((state.dwState & DIGFFS_ACTUATORSON) != 0);

    CHECK_HR(drv->SetGain(0, 8000));

    // Download and start ConstantForce, Spring, Damper, Periodic, Ramp (>4 effects to test slot eviction)
    DICONSTANTFORCE cf{5000};
    DIEFFECT eff{};
    eff.dwSize = sizeof(eff);
    eff.dwGain = 10000;
    eff.cbTypeSpecificParams = sizeof(cf);
    eff.lpvTypeSpecificParams = &cf;

    DWORD id1 = 0;
    CHECK_HR(drv->DownloadEffect(0, G27_EFF_CONSTANT_FORCE, &id1, &eff, DIEP_GAIN | DIEP_TYPESPECIFICPARAMS | DIEP_START));
    CHECK(id1 != 0);

    DWORD status = 0;
    CHECK_HR(drv->GetEffectStatus(0, id1, &status));
    CHECK((status & DIEGES_PLAYING) != 0);

    DICONDITION cond{};
    cond.lPositiveCoefficient = 5000;
    cond.lNegativeCoefficient = 5000;
    cond.dwPositiveSaturation = 8000;
    cond.dwNegativeSaturation = 8000;
    eff.cbTypeSpecificParams = sizeof(cond);
    eff.lpvTypeSpecificParams = &cond;

    DWORD id2 = 0, id3 = 0;
    CHECK_HR(drv->DownloadEffect(0, G27_EFF_SPRING, &id2, &eff, DIEP_GAIN | DIEP_TYPESPECIFICPARAMS | DIEP_START));
    CHECK_HR(drv->DownloadEffect(0, G27_EFF_DAMPER, &id3, &eff, DIEP_GAIN | DIEP_TYPESPECIFICPARAMS | DIEP_START));

    DIPERIODIC per{3000, 0, 0, 20000};
    eff.cbTypeSpecificParams = sizeof(per);
    eff.lpvTypeSpecificParams = &per;
    DWORD id4 = 0;
    CHECK_HR(drv->DownloadEffect(0, G27_EFF_SINE, &id4, &eff, DIEP_GAIN | DIEP_TYPESPECIFICPARAMS | DIEP_START));

    DIRAMPFORCE ramp{-4000, 4000};
    eff.cbTypeSpecificParams = sizeof(ramp);
    eff.lpvTypeSpecificParams = &ramp;
    DWORD id5 = 0;
    CHECK_HR(drv->DownloadEffect(0, G27_EFF_RAMP_FORCE, &id5, &eff, DIEP_GAIN | DIEP_TYPESPECIFICPARAMS | DIEP_START));

    CHECK_HR(drv->StopEffect(0, id5));
    CHECK_HR(drv->GetEffectStatus(0, id5, &status));
    CHECK((status & DIEGES_PLAYING) == 0);

    CHECK_HR(drv->SendForceFeedbackCommand(0, DISFFC_PAUSE));
    CHECK_HR(drv->GetForceFeedbackState(0, &state));
    CHECK((state.dwState & DIGFFS_PAUSED) != 0);

    CHECK_HR(drv->SendForceFeedbackCommand(0, DISFFC_CONTINUE));
    CHECK_HR(drv->SendForceFeedbackCommand(0, DISFFC_RESET));
    CHECK_HR(drv->GetForceFeedbackState(0, &state));
    CHECK((state.dwState & DIGFFS_EMPTY) != 0);

    drv->Release();
    CHECK(pCanUnloadNow() == S_OK);
    FreeLibrary(mod);

    std::cout << "PASS (" << arch << "): Protocol, COM exports, and IDirectInputEffectDriver self-test succeeded!\n";
    return 0;
}
