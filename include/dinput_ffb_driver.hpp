#pragma once

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef DIRECTINPUT_VERSION
#define DIRECTINPUT_VERSION 0x0800
#endif

#include <windows.h>
#include <objbase.h>
#include <dinput.h>

// Custom CLSID for the Logitech G27 User-Mode DirectInput FFB Driver:
// {47323700-4646-4200-8000-00000000C29B}
constexpr wchar_t G27_FFB_CLSID_STR[] = L"{47323700-4646-4200-8000-00000000C29B}";
constexpr GUID CLSID_G27FfbDriver = {
    0x47323700, 0x4646, 0x4200, {0x80, 0x00, 0x00, 0x00, 0x00, 0x00, 0xC2, 0x9B}
};

// Standard DirectInput Effect Driver IID: {02538130-898F-11D0-9AD0-00A0C9A06E35}
constexpr GUID IID_IDirectInputEffectDriver_Local = {
    0x02538130, 0x898F, 0x11D0, {0x9A, 0xD0, 0x00, 0xA0, 0xC9, 0xA0, 0x6E, 0x35}
};

#ifndef DISFFC_RESET
#define DISFFC_RESET            0x00000001
#define DISFFC_STOPALL          0x00000002
#define DISFFC_PAUSE            0x00000004
#define DISFFC_CONTINUE         0x00000008
#define DISFFC_SETACTUATORSON   0x00000010
#define DISFFC_SETACTUATORSOFF  0x00000020
#endif

#ifndef DIEGES_PLAYING
#define DIEGES_PLAYING          0x00000001
#define DIEGES_EMULATED         0x00000002
#endif

#ifndef DIGFFS_EMPTY
#define DIGFFS_EMPTY            0x00000001
#define DIGFFS_STOPPED          0x00000002
#define DIGFFS_PAUSED           0x00000004
#define DIGFFS_ACTUATORSON      0x00000010
#define DIGFFS_ACTUATORSOFF     0x00000020
#define DIGFFS_POWERON          0x00000040
#define DIGFFS_POWEROFF         0x00000080
#define DIGFFS_SAFETYSWITCHON   0x00000100
#define DIGFFS_SAFETYSWITCHOFF  0x00000200
#define DIGFFS_USERFFSWITCHON   0x00000400
#define DIGFFS_USERFFSWITCHOFF  0x00000800
#endif

// Effect IDs stored in registry OEMForceFeedback\Effects\{GUID}\Attributes.dwEffectId
// and passed back by DirectInput to IDirectInputEffectDriver::DownloadEffect.
enum G27RegistryEffectId : DWORD {
    G27_EFF_CONSTANT_FORCE = 1,
    G27_EFF_RAMP_FORCE     = 2,
    G27_EFF_SQUARE         = 3,
    G27_EFF_SINE           = 4,
    G27_EFF_TRIANGLE       = 5,
    G27_EFF_SAWTOOTH_UP    = 6,
    G27_EFF_SAWTOOTH_DOWN  = 7,
    G27_EFF_SPRING         = 8,
    G27_EFF_DAMPER         = 9,
    G27_EFF_INERTIA        = 10,
    G27_EFF_FRICTION       = 11,
};

struct DIDEVICESTATE {
    DWORD dwSize;
    DWORD dwState;
    DWORD dwLoad;
};
using LPDIDEVICESTATE = DIDEVICESTATE*;

struct DIDRIVERVERSIONS {
    DWORD dwSize;
    DWORD dwFirmwareRevision;
    DWORD dwHardwareRevision;
    DWORD dwFFDriverVersion;
};
using LPDIDRIVERVERSIONS = DIDRIVERVERSIONS*;

struct DIHIDFFINITINFO {
    DWORD dwSize;
    LPWSTR pwszDeviceInterface;
    GUID GuidInstance;
};
using LPDIHIDFFINITINFO = DIHIDFFINITINFO*;

#ifndef __IDirectInputEffectDriver_INTERFACE_DEFINED__
#define __IDirectInputEffectDriver_INTERFACE_DEFINED__
struct IDirectInputEffectDriver : public IUnknown {
    virtual HRESULT STDMETHODCALLTYPE DeviceID(
        DWORD dwDirectInputVersion,
        DWORD dwExternalID,
        DWORD fBegin,
        DWORD dwInternalID,
        LPVOID lpReserved
    ) = 0;

    virtual HRESULT STDMETHODCALLTYPE GetVersions(
        LPDIDRIVERVERSIONS pvers
    ) = 0;

    virtual HRESULT STDMETHODCALLTYPE Escape(
        DWORD dwDeviceID,
        DWORD dwEffectID,
        LPDIEFFESCAPE pesc
    ) = 0;

    virtual HRESULT STDMETHODCALLTYPE SetGain(
        DWORD dwDeviceID,
        DWORD dwGain
    ) = 0;

    virtual HRESULT STDMETHODCALLTYPE SendForceFeedbackCommand(
        DWORD dwDeviceID,
        DWORD dwState
    ) = 0;

    virtual HRESULT STDMETHODCALLTYPE GetForceFeedbackState(
        DWORD dwDeviceID,
        LPDIDEVICESTATE pdids
    ) = 0;

    virtual HRESULT STDMETHODCALLTYPE DownloadEffect(
        DWORD dwDeviceID,
        DWORD dwEffectID,
        LPDWORD pdwEffect,
        LPCDIEFFECT peff,
        DWORD dwFlags
    ) = 0;

    virtual HRESULT STDMETHODCALLTYPE DestroyEffect(
        DWORD dwDeviceID,
        DWORD dwEffectID
    ) = 0;

    virtual HRESULT STDMETHODCALLTYPE StartEffect(
        DWORD dwDeviceID,
        DWORD dwEffectID,
        DWORD dwMode,
        DWORD dwCount
    ) = 0;

    virtual HRESULT STDMETHODCALLTYPE StopEffect(
        DWORD dwDeviceID,
        DWORD dwEffectID
    ) = 0;

    virtual HRESULT STDMETHODCALLTYPE GetEffectStatus(
        DWORD dwDeviceID,
        DWORD dwEffectID,
        LPDWORD pdwStatus
    ) = 0;
};
#endif
