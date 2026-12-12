#include "dinput_ffb_driver.hpp"
#include "g27_protocol.hpp"
#include "hid_device.hpp"

#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstring>
#include <filesystem>
#include <mutex>
#include <string>
#include <unordered_map>

namespace {

std::atomic<long> g_dll_ref_count{0};

enum class EffectKind {
    Unknown,
    Constant,
    Spring,
    Damper,
    Periodic,
    Ramp
};

struct StoredEffect {
    DWORD id = 0;
    EffectKind kind = EffectKind::Unknown;
    DWORD gain = 10000;      // 0..10000
    LONG constant_mag = 0;   // -10000..10000
    LONG start_mag = 0;      // for ramp
    LONG end_mag = 0;        // for ramp
    DICONDITION cond{};      // for spring / damper / friction
    DIPERIODIC periodic{};   // for sine / square / triangle / sawtooth
    bool playing = false;
    int hw_slot = -1;        // 0..3 when assigned to a G27 hardware slot
};

EffectKind classify_by_registry_id(DWORD dwEffectID) {
    switch (dwEffectID) {
    case G27_EFF_CONSTANT_FORCE: return EffectKind::Constant;
    case G27_EFF_RAMP_FORCE:     return EffectKind::Ramp;
    case G27_EFF_SQUARE:
    case G27_EFF_SINE:
    case G27_EFF_TRIANGLE:
    case G27_EFF_SAWTOOTH_UP:
    case G27_EFF_SAWTOOTH_DOWN:  return EffectKind::Periodic;
    case G27_EFF_SPRING:         return EffectKind::Spring;
    case G27_EFF_DAMPER:
    case G27_EFF_INERTIA:
    case G27_EFF_FRICTION:       return EffectKind::Damper;
    default:                     return EffectKind::Unknown;
    }
}

uint8_t scale_signed_to_u8(LONG value, DWORD effect_gain, DWORD device_gain) {
    const double norm = static_cast<double>(value) / 10000.0;
    const double eg = static_cast<double>(std::clamp<DWORD>(effect_gain, 0, 10000)) / 10000.0;
    const double dg = static_cast<double>(std::clamp<DWORD>(device_gain, 0, 10000)) / 10000.0;
    const double combined = std::clamp(norm * eg * dg, -1.0, 1.0);
    const int mapped = static_cast<int>(std::lround(128.0 + combined * 127.0));
    return static_cast<uint8_t>(std::clamp(mapped, 0, 255));
}

uint8_t scale_coeff_to_nibble(LONG coeff, DWORD effect_gain, DWORD device_gain) {
    const double norm = static_cast<double>(std::abs(coeff)) / 10000.0;
    const double eg = static_cast<double>(std::clamp<DWORD>(effect_gain, 0, 10000)) / 10000.0;
    const double dg = static_cast<double>(std::clamp<DWORD>(device_gain, 0, 10000)) / 10000.0;
    const int nibble = static_cast<int>(std::lround(std::clamp(norm * eg * dg, 0.0, 1.0) * 15.0));
    return static_cast<uint8_t>(std::clamp(nibble, 0, 15));
}

uint8_t scale_saturation_to_u8(DWORD sat, DWORD effect_gain, DWORD device_gain) {
    const double norm = static_cast<double>(std::clamp<DWORD>(sat, 0, 10000)) / 10000.0;
    const double eg = static_cast<double>(std::clamp<DWORD>(effect_gain, 0, 10000)) / 10000.0;
    const double dg = static_cast<double>(std::clamp<DWORD>(device_gain, 0, 10000)) / 10000.0;
    const int val = static_cast<int>(std::lround(std::clamp(norm * eg * dg, 0.0, 1.0) * 255.0));
    return static_cast<uint8_t>(std::clamp(val, 0, 255));
}

class G27EffectDriver final : public IDirectInputEffectDriver {
public:
    G27EffectDriver() {
        g_dll_ref_count.fetch_add(1, std::memory_order_relaxed);
    }

    ~G27EffectDriver() {
        stop_all_locked();
        g_dll_ref_count.fetch_sub(1, std::memory_order_relaxed);
    }

    // IUnknown
    HRESULT STDMETHODCALLTYPE QueryInterface(REFIID riid, void** ppv) override {
        if (!ppv) return E_POINTER;
        if (IsEqualIID(riid, IID_IUnknown) || IsEqualIID(riid, IID_IDirectInputEffectDriver_Local)) {
            *ppv = static_cast<IDirectInputEffectDriver*>(this);
            AddRef();
            return S_OK;
        }
        *ppv = nullptr;
        return E_NOINTERFACE;
    }

    ULONG STDMETHODCALLTYPE AddRef() override {
        return static_cast<ULONG>(ref_count_.fetch_add(1, std::memory_order_relaxed) + 1);
    }

    ULONG STDMETHODCALLTYPE Release() override {
        const long next = ref_count_.fetch_sub(1, std::memory_order_acq_rel) - 1;
        if (next == 0) {
            delete this;
            return 0;
        }
        return static_cast<ULONG>(next);
    }

    // IDirectInputEffectDriver
    HRESULT STDMETHODCALLTYPE DeviceID(
        DWORD /*dwDirectInputVersion*/,
        DWORD /*dwExternalID*/,
        DWORD /*fBegin*/,
        DWORD /*dwInternalID*/,
        LPVOID lpReserved
    ) override {
        std::lock_guard<std::mutex> lock(mu_);
        if (lpReserved) {
            const auto* info = reinterpret_cast<const DIHIDFFINITINFO*>(lpReserved);
            if (info->dwSize >= sizeof(DIHIDFFINITINFO) && info->pwszDeviceInterface) {
                device_path_ = info->pwszDeviceInterface;
            }
        }
        if (device_path_.empty()) {
            if (auto dev = g27::find_first_g27()) {
                device_path_ = dev->path;
            }
        }
        load_ini_profile_locked();
        if (!device_path_.empty()) {
            if (autocenter_ == 0) {
                g27::send_report(device_path_, g27::cmd_autocenter_off());
            }
            apply_softlock_locked();
        }
        return S_OK;
    }

    HRESULT STDMETHODCALLTYPE GetVersions(LPDIDRIVERVERSIONS pvers) override {
        if (!pvers || pvers->dwSize < sizeof(DIDRIVERVERSIONS)) {
            return E_INVALIDARG;
        }
        pvers->dwFirmwareRevision = 0x0100;
        pvers->dwHardwareRevision = 0x0100;
        pvers->dwFFDriverVersion = 0x0100;
        return S_OK;
    }

    HRESULT STDMETHODCALLTYPE Escape(DWORD /*dwDeviceID*/, DWORD /*dwEffectID*/, LPDIEFFESCAPE /*pesc*/) override {
        return DIERR_UNSUPPORTED;
    }

    HRESULT STDMETHODCALLTYPE SetGain(DWORD /*dwDeviceID*/, DWORD dwGain) override {
        std::lock_guard<std::mutex> lock(mu_);
        device_gain_ = std::clamp<DWORD>(dwGain, 0, 10000);
        for (auto& [id, eff] : effects_) {
            if (eff.playing && eff.hw_slot >= 0) {
                send_effect_locked(eff);
            }
        }
        return S_OK;
    }

    HRESULT STDMETHODCALLTYPE SendForceFeedbackCommand(DWORD /*dwDeviceID*/, DWORD dwState) override {
        std::lock_guard<std::mutex> lock(mu_);
        switch (dwState) {
        case DISFFC_RESET:
            load_ini_profile_locked();
            stop_all_locked();
            effects_.clear();
            slot_owner_.fill(0);
            paused_ = false;
            apply_softlock_locked();
            return S_OK;
        case DISFFC_STOPALL:
            stop_all_locked();
            for (auto& [id, eff] : effects_) {
                eff.playing = false;
                eff.hw_slot = -1;
            }
            slot_owner_.fill(0);
            apply_softlock_locked();
            return S_OK;
        case DISFFC_PAUSE:
            paused_ = true;
            stop_all_locked();
            return S_OK;
        case DISFFC_CONTINUE:
            paused_ = false;
            for (auto& [id, eff] : effects_) {
                if (eff.playing && eff.hw_slot >= 0) {
                    send_effect_locked(eff);
                }
            }
            apply_softlock_locked();
            return S_OK;
        case DISFFC_SETACTUATORSON:
            actuators_on_ = true;
            apply_softlock_locked();
            return S_OK;
        case DISFFC_SETACTUATORSOFF:
            actuators_on_ = false;
            stop_all_locked();
            return S_OK;
        default:
            return E_INVALIDARG;
        }
    }

    HRESULT STDMETHODCALLTYPE GetForceFeedbackState(DWORD /*dwDeviceID*/, LPDIDEVICESTATE pdids) override {
        if (!pdids || pdids->dwSize < sizeof(DIDEVICESTATE)) {
            return E_INVALIDARG;
        }
        std::lock_guard<std::mutex> lock(mu_);
        DWORD state = DIGFFS_POWERON | DIGFFS_SAFETYSWITCHON | DIGFFS_USERFFSWITCHON;
        state |= actuators_on_ ? DIGFFS_ACTUATORSON : DIGFFS_ACTUATORSOFF;
        if (paused_) {
            state |= DIGFFS_PAUSED;
        }
        bool any_playing = false;
        for (const auto& [id, eff] : effects_) {
            if (eff.playing) {
                any_playing = true;
                break;
            }
        }
        if (effects_.empty()) {
            state |= DIGFFS_EMPTY;
        } else if (!any_playing) {
            state |= DIGFFS_STOPPED;
        }
        pdids->dwState = state;
        pdids->dwLoad = 0;
        return S_OK;
    }

    HRESULT STDMETHODCALLTYPE DownloadEffect(
        DWORD /*dwDeviceID*/,
        DWORD dwEffectID,
        LPDWORD pdwEffect,
        LPCDIEFFECT peff,
        DWORD dwFlags
    ) override {
        if (!pdwEffect || !peff) {
            return E_POINTER;
        }

        std::lock_guard<std::mutex> lock(mu_);
        if (device_path_.empty()) {
            if (auto dev = g27::find_first_g27()) {
                device_path_ = dev->path;
            }
        }

        DWORD id = *pdwEffect;
        if (id == 0) {
            id = next_effect_id_++;
            *pdwEffect = id;
        }

        StoredEffect& eff = effects_[id];
        eff.id = id;
        const EffectKind reg_kind = classify_by_registry_id(dwEffectID);
        if (reg_kind != EffectKind::Unknown) {
            eff.kind = reg_kind;
        } else if (eff.kind == EffectKind::Unknown) {
            eff.kind = EffectKind::Constant;
        }

        if (dwFlags & DIEP_GAIN) {
            eff.gain = std::clamp<DWORD>(peff->dwGain, 0, 10000);
        }

        if ((dwFlags & DIEP_TYPESPECIFICPARAMS) && peff->lpvTypeSpecificParams) {
            if (peff->cbTypeSpecificParams == sizeof(DICONSTANTFORCE)) {
                const auto* cf = reinterpret_cast<const DICONSTANTFORCE*>(peff->lpvTypeSpecificParams);
                eff.kind = EffectKind::Constant;
                eff.constant_mag = cf->lMagnitude;
            } else if (peff->cbTypeSpecificParams == sizeof(DICONDITION)) {
                const auto* cond = reinterpret_cast<const DICONDITION*>(peff->lpvTypeSpecificParams);
                // Keep existing kind if already Spring/Damper; default to Spring if unknown
                if (eff.kind != EffectKind::Damper && eff.kind != EffectKind::Spring) {
                    eff.kind = EffectKind::Spring;
                }
                eff.cond = *cond;
            } else if (peff->cbTypeSpecificParams == sizeof(DIPERIODIC)) {
                const auto* per = reinterpret_cast<const DIPERIODIC*>(peff->lpvTypeSpecificParams);
                eff.kind = EffectKind::Periodic;
                eff.periodic = *per;
            } else if (peff->cbTypeSpecificParams == sizeof(DIRAMPFORCE)) {
                const auto* ramp = reinterpret_cast<const DIRAMPFORCE*>(peff->lpvTypeSpecificParams);
                eff.kind = EffectKind::Ramp;
                eff.start_mag = ramp->lStart;
                eff.end_mag = ramp->lEnd;
            }
        }

        if (dwFlags & DIEP_START) {
            start_effect_locked(eff);
        } else if (eff.playing && eff.hw_slot >= 0 && !(dwFlags & DIEP_NODOWNLOAD)) {
            send_effect_locked(eff);
        }

        return S_OK;
    }

    HRESULT STDMETHODCALLTYPE DestroyEffect(DWORD /*dwDeviceID*/, DWORD dwEffectID) override {
        std::lock_guard<std::mutex> lock(mu_);
        auto it = effects_.find(dwEffectID);
        if (it == effects_.end()) {
            return DIERR_OBJECTNOTFOUND;
        }
        stop_effect_locked(it->second);
        effects_.erase(it);
        return S_OK;
    }

    HRESULT STDMETHODCALLTYPE StartEffect(DWORD /*dwDeviceID*/, DWORD dwEffectID, DWORD dwMode, DWORD /*dwCount*/) override {
        std::lock_guard<std::mutex> lock(mu_);
        if (dwMode & DIES_SOLO) {
            stop_all_locked();
            for (auto& [id, e] : effects_) {
                e.playing = false;
                e.hw_slot = -1;
            }
            slot_owner_.fill(0);
        }
        auto it = effects_.find(dwEffectID);
        if (it == effects_.end()) {
            return DIERR_OBJECTNOTFOUND;
        }
        start_effect_locked(it->second);
        return S_OK;
    }

    HRESULT STDMETHODCALLTYPE StopEffect(DWORD /*dwDeviceID*/, DWORD dwEffectID) override {
        std::lock_guard<std::mutex> lock(mu_);
        auto it = effects_.find(dwEffectID);
        if (it == effects_.end()) {
            return DIERR_OBJECTNOTFOUND;
        }
        stop_effect_locked(it->second);
        return S_OK;
    }

    HRESULT STDMETHODCALLTYPE GetEffectStatus(DWORD /*dwDeviceID*/, DWORD dwEffectID, LPDWORD pdwStatus) override {
        if (!pdwStatus) return E_POINTER;
        std::lock_guard<std::mutex> lock(mu_);
        auto it = effects_.find(dwEffectID);
        if (it == effects_.end()) {
            return DIERR_OBJECTNOTFOUND;
        }
        *pdwStatus = it->second.playing ? DIEGES_PLAYING : 0;
        return S_OK;
    }

private:
    int max_game_slots_locked() const {
        return (softlock_enabled_ && range_deg_ < g27::MAX_RANGE_DEG) ? 3 : 4;
    }

    void load_ini_profile_locked() {
        HMODULE self_mod = nullptr;
        if (!GetModuleHandleExW(
                GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
                reinterpret_cast<LPCWSTR>(&g_dll_ref_count),
                &self_mod)) {
            return;
        }
        wchar_t mod_path[MAX_PATH] = {};
        if (GetModuleFileNameW(self_mod, mod_path, MAX_PATH) == 0) {
            return;
        }
        const std::wstring ini_path = (std::filesystem::path(mod_path).parent_path() / L"g27_settings.ini").wstring();
        const int deg = GetPrivateProfileIntW(L"Wheel", L"RangeDegrees", 900, ini_path.c_str());
        const int ac = GetPrivateProfileIntW(L"Wheel", L"AutoCenter", 0, ini_path.c_str());
        const int sl = GetPrivateProfileIntW(L"Wheel", L"SoftLock", 0, ini_path.c_str());
        range_deg_ = static_cast<uint16_t>(std::clamp(deg, 40, 900));
        autocenter_ = static_cast<uint8_t>(std::clamp(ac, 0, 255));
        softlock_enabled_ = (sl != 0);
    }

    void apply_softlock_locked() {
        if (device_path_.empty() || paused_ || !actuators_on_) {
            return;
        }
        if (softlock_enabled_ && range_deg_ < g27::MAX_RANGE_DEG) {
            g27::send_report(device_path_, g27::cmd_softlock_spring(3, range_deg_));
        }
    }

    int alloc_slot_locked(DWORD effect_id) {
        const int max_slots = max_game_slots_locked();
        for (int i = 0; i < max_slots; ++i) {
            if (slot_owner_[i] == effect_id) return i;
        }
        for (int i = 0; i < max_slots; ++i) {
            if (slot_owner_[i] == 0) {
                slot_owner_[i] = effect_id;
                return i;
            }
        }
        // Evict the last game slot if all allowed slots are occupied
        const int evict_slot = max_slots - 1;
        const DWORD old_id = slot_owner_[evict_slot];
        if (auto it = effects_.find(old_id); it != effects_.end()) {
            it->second.hw_slot = -1;
            it->second.playing = false;
        }
        slot_owner_[evict_slot] = effect_id;
        return evict_slot;
    }

    void start_effect_locked(StoredEffect& eff) {
        eff.playing = true;
        if (eff.hw_slot < 0) {
            eff.hw_slot = alloc_slot_locked(eff.id);
        }
        send_effect_locked(eff);
    }

    void stop_effect_locked(StoredEffect& eff) {
        eff.playing = false;
        if (eff.hw_slot >= 0 && eff.hw_slot < 4) {
            if (!device_path_.empty()) {
                g27::send_report(device_path_, g27::cmd_stop_slot(static_cast<uint8_t>(eff.hw_slot)));
            }
            slot_owner_[eff.hw_slot] = 0;
            eff.hw_slot = -1;
        }
    }

    void stop_all_locked() {
        if (device_path_.empty()) {
            return;
        }
        if (softlock_enabled_ && range_deg_ < g27::MAX_RANGE_DEG) {
            for (uint8_t s = 0; s < 3; ++s) {
                g27::send_report(device_path_, g27::cmd_stop_slot(s));
            }
        } else {
            g27::send_report(device_path_, g27::cmd_stop_all_forces());
        }
    }

    void send_effect_locked(const StoredEffect& eff) {
        if (device_path_.empty() || paused_ || !actuators_on_ || eff.hw_slot < 0 || eff.hw_slot >= 4) {
            return;
        }
        const uint8_t slot = static_cast<uint8_t>(eff.hw_slot);
        switch (eff.kind) {
        case EffectKind::Constant: {
            const uint8_t force = scale_signed_to_u8(eff.constant_mag, eff.gain, device_gain_);
            g27::send_report(device_path_, g27::cmd_constant_force(slot, force));
            break;
        }
        case EffectKind::Ramp: {
            const LONG mid = (eff.start_mag + eff.end_mag) / 2;
            const uint8_t force = scale_signed_to_u8(mid, eff.gain, device_gain_);
            g27::send_report(device_path_, g27::cmd_constant_force(slot, force));
            break;
        }
        case EffectKind::Spring: {
            const double range_scale = static_cast<double>(range_deg_) / static_cast<double>(g27::MAX_RANGE_DEG);
            auto to_raw_u8 = [range_scale](LONG pos) -> uint8_t {
                const double norm = std::clamp(static_cast<double>(pos) / 10000.0, -1.0, 1.0);
                const int mapped = static_cast<int>(std::lround(128.0 + norm * 127.0 * range_scale));
                return static_cast<uint8_t>(std::clamp(mapped, 0, 255));
            };
            const uint8_t d1 = to_raw_u8(eff.cond.lOffset - eff.cond.lDeadBand);
            const uint8_t d2 = to_raw_u8(eff.cond.lOffset + eff.cond.lDeadBand);
            const uint8_t k1 = scale_coeff_to_nibble(eff.cond.lNegativeCoefficient, eff.gain, device_gain_);
            const uint8_t k2 = scale_coeff_to_nibble(eff.cond.lPositiveCoefficient, eff.gain, device_gain_);
            const uint8_t s1 = (eff.cond.lNegativeCoefficient < 0) ? 1 : 0;
            const uint8_t s2 = (eff.cond.lPositiveCoefficient < 0) ? 1 : 0;
            const uint8_t clip = scale_saturation_to_u8(
                std::max(eff.cond.dwPositiveSaturation, eff.cond.dwNegativeSaturation),
                eff.gain,
                device_gain_
            );
            g27::send_report(device_path_, g27::cmd_hires_spring_force(slot, d1, d2, k1, k2, s1, s2, clip));
            break;
        }
        case EffectKind::Damper: {
            const uint8_t k1 = scale_coeff_to_nibble(eff.cond.lNegativeCoefficient, eff.gain, device_gain_);
            const uint8_t k2 = scale_coeff_to_nibble(eff.cond.lPositiveCoefficient, eff.gain, device_gain_);
            const uint8_t s1 = (eff.cond.lNegativeCoefficient < 0) ? 1 : 0;
            const uint8_t s2 = (eff.cond.lPositiveCoefficient < 0) ? 1 : 0;
            const uint8_t clip = scale_saturation_to_u8(
                std::max(eff.cond.dwPositiveSaturation, eff.cond.dwNegativeSaturation),
                eff.gain,
                device_gain_
            );
            g27::send_report(device_path_, g27::cmd_damper_force(slot, k1, s1, k2, s2, clip));
            break;
        }
        case EffectKind::Periodic: {
            const LONG amp = static_cast<LONG>(std::clamp<DWORD>(eff.periodic.dwMagnitude, 0, 10000));
            const uint8_t l1 = scale_signed_to_u8(eff.periodic.lOffset + amp, eff.gain, device_gain_);
            const uint8_t l2 = scale_signed_to_u8(eff.periodic.lOffset - amp, eff.gain, device_gain_);
            const uint8_t half_ms = static_cast<uint8_t>(std::clamp<DWORD>(eff.periodic.dwPeriod / 2000u, 1, 15));
            g27::send_report(device_path_, g27::cmd_trapezoid_force(slot, l1, l2, half_ms, half_ms, half_ms, 0x0F, 0x0F));
            break;
        }
        default:
            break;
        }
    }

    std::atomic<long> ref_count_{1};
    std::mutex mu_;
    std::wstring device_path_;
    DWORD device_gain_ = 10000;
    uint16_t range_deg_ = g27::MAX_RANGE_DEG;
    uint8_t autocenter_ = 0;
    bool softlock_enabled_ = false;
    bool paused_ = false;
    bool actuators_on_ = true;
    DWORD next_effect_id_ = 1;
    std::unordered_map<DWORD, StoredEffect> effects_;
    std::array<DWORD, 4> slot_owner_{};
};

class G27ClassFactory final : public IClassFactory {
public:
    G27ClassFactory() {
        g_dll_ref_count.fetch_add(1, std::memory_order_relaxed);
    }

    ~G27ClassFactory() {
        g_dll_ref_count.fetch_sub(1, std::memory_order_relaxed);
    }

    HRESULT STDMETHODCALLTYPE QueryInterface(REFIID riid, void** ppv) override {
        if (!ppv) return E_POINTER;
        if (IsEqualIID(riid, IID_IUnknown) || IsEqualIID(riid, IID_IClassFactory)) {
            *ppv = static_cast<IClassFactory*>(this);
            AddRef();
            return S_OK;
        }
        *ppv = nullptr;
        return E_NOINTERFACE;
    }

    ULONG STDMETHODCALLTYPE AddRef() override {
        return static_cast<ULONG>(ref_count_.fetch_add(1, std::memory_order_relaxed) + 1);
    }

    ULONG STDMETHODCALLTYPE Release() override {
        const long next = ref_count_.fetch_sub(1, std::memory_order_acq_rel) - 1;
        if (next == 0) {
            delete this;
            return 0;
        }
        return static_cast<ULONG>(next);
    }

    HRESULT STDMETHODCALLTYPE CreateInstance(IUnknown* pUnkOuter, REFIID riid, void** ppv) override {
        if (!ppv) return E_POINTER;
        if (pUnkOuter) return CLASS_E_NOAGGREGATION;
        auto* drv = new G27EffectDriver();
        const HRESULT hr = drv->QueryInterface(riid, ppv);
        drv->Release();
        return hr;
    }

    HRESULT STDMETHODCALLTYPE LockServer(BOOL fLock) override {
        if (fLock) {
            g_dll_ref_count.fetch_add(1, std::memory_order_relaxed);
        } else {
            g_dll_ref_count.fetch_sub(1, std::memory_order_relaxed);
        }
        return S_OK;
    }

private:
    std::atomic<long> ref_count_{1};
};

} // namespace

extern "C" HRESULT STDAPICALLTYPE DllCanUnloadNow() {
    return (g_dll_ref_count.load(std::memory_order_acquire) == 0) ? S_OK : S_FALSE;
}

extern "C" HRESULT STDAPICALLTYPE DllGetClassObject(REFCLSID rclsid, REFIID riid, LPVOID* ppv) {
    if (!ppv) return E_POINTER;
    if (!IsEqualCLSID(rclsid, CLSID_G27FfbDriver)) {
        *ppv = nullptr;
        return CLASS_E_CLASSNOTAVAILABLE;
    }
    auto* factory = new G27ClassFactory();
    const HRESULT hr = factory->QueryInterface(riid, ppv);
    factory->Release();
    return hr;
}
