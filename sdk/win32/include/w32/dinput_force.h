/* DirectInput 5/6/7 effect ABI, published Microsoft SDK facts.
 * SPDX-License-Identifier: LGPL-2.1-or-later */
#ifndef CIUKI_DINPUT_FORCE_H
#define CIUKI_DINPUT_FORCE_H
#define DIDFT_FFACTUATOR 0x01000000u
#define DIDOI_FFACTUATOR 1u
#define DIDC_FORCEFEEDBACK 0x100u
#define DIEDFL_FORCEFEEDBACK 0x100u
#define DIEFF_OBJECTIDS 1u
#define DIEFF_OBJECTOFFSETS 2u
#define DIEFF_CARTESIAN 0x10u
#define DIEFF_POLAR 0x20u
#define DIEFF_SPHERICAL 0x40u
#define DIEFT_ALL 0u
#define DIEFT_CONSTANTFORCE 1u
#define DIEFT_RAMPFORCE 2u
#define DIEFT_PERIODIC 3u
#define DIEFT_CONDITION 4u
#define DIEP_DURATION 1u
#define DIEP_SAMPLEPERIOD 2u
#define DIEP_GAIN 4u
#define DIEP_TRIGGERBUTTON 8u
#define DIEP_TRIGGERREPEATINTERVAL 0x10u
#define DIEP_AXES 0x20u
#define DIEP_DIRECTION 0x40u
#define DIEP_ENVELOPE 0x80u
#define DIEP_TYPESPECIFICPARAMS 0x100u
#define DIEP_STARTDELAY 0x200u
#define DIEP_ALLPARAMS 0x3ffu
#define DIEP_START 0x20000000u
#define DIEP_NORESTART 0x40000000u
#define DIEP_NODOWNLOAD 0x80000000u
#define DIES_SOLO 1u
#define DIES_NODOWNLOAD 0x80000000u
#define DIEGES_PLAYING 1u
#define DISFFC_RESET 1u
#define DISFFC_STOPALL 2u
#define DISFFC_PAUSE 3u
#define DISFFC_CONTINUE 4u
#define DISFFC_SETACTUATORSON 5u
#define DISFFC_SETACTUATORSOFF 6u
#define DIGFFS_EMPTY 1u
#define DIGFFS_STOPPED 2u
#define DIGFFS_PAUSED 4u
#define DIGFFS_ACTUATORSON 0x10u
#define DIGFFS_ACTUATORSOFF 0x20u
#define DI_DOWNLOADSKIPPED ((HRESULT)3)
#define DIERR_DEVICEFULL ((HRESULT)0x80040201u)
#define DIERR_EFFECTPLAYING ((HRESULT)0x80040208u)
#define DIERR_NOTEXCLUSIVEACQUIRED ((HRESULT)0x80040205u)
#define DIERR_INCOMPLETEEFFECT ((HRESULT)0x80040206u)
#define DIERR_NOTDOWNLOADED ((HRESULT)0x80040200u)
#define DIERR_MOREDATA ((HRESULT)0x80040202u)
#define DIPROP_FFGAIN ((const GUID *)(uintptr_t)7)
#define DIPROP_AUTOCENTER ((const GUID *)(uintptr_t)9)
typedef struct { DWORD dwSize; DWORD dwAttackLevel; DWORD dwAttackTime; DWORD dwFadeLevel; DWORD dwFadeTime; } DIENVELOPE;
typedef struct { LONG lMagnitude; } DICONSTANTFORCE;
typedef struct { LONG lStart; LONG lEnd; } DIRAMPFORCE;
typedef struct { DWORD dwMagnitude; LONG lOffset; DWORD dwPhase; DWORD dwPeriod; } DIPERIODIC;
typedef struct { LONG lOffset; LONG lPositiveCoefficient; LONG lNegativeCoefficient; DWORD dwPositiveSaturation; DWORD dwNegativeSaturation; LONG lDeadBand; } DICONDITION;
typedef struct {
    DWORD dwSize;
    DWORD dwFlags;
    DWORD dwDuration;
    DWORD dwSamplePeriod;
    DWORD dwGain;
    DWORD dwTriggerButton;
    DWORD dwTriggerRepeatInterval;
    DWORD cAxes;
    DWORD *rgdwAxes;
    LONG *rglDirection;
    DIENVELOPE *lpEnvelope;
    DWORD cbTypeSpecificParams;
    void *lpvTypeSpecificParams;
    DWORD dwStartDelay;
} DIEFFECT;
typedef struct {
    DWORD dwSize;
    GUID guid;
    DWORD dwEffType;
    DWORD dwStaticParams;
    DWORD dwDynamicParams;
    char tszName[260];
} DIEFFECTINFOA;
typedef struct {
    DWORD dwSize;
    GUID guid;
    DWORD dwEffType;
    DWORD dwStaticParams;
    DWORD dwDynamicParams;
    WCHAR tszName[260];
} DIEFFECTINFOW;
typedef struct IDirectInputEffect IDirectInputEffect;
typedef struct {
    HRESULT (W32API *QueryInterface)(IDirectInputEffect *,const GUID *,void **);
    ULONG (W32API *AddRef)(IDirectInputEffect *);
    ULONG (W32API *Release)(IDirectInputEffect *);
    HRESULT (W32API *Initialize)(IDirectInputEffect *,HINSTANCE,DWORD,const GUID *);
    HRESULT (W32API *GetEffectGuid)(IDirectInputEffect *,GUID *);
    HRESULT (W32API *GetParameters)(IDirectInputEffect *,DIEFFECT *,DWORD);
    HRESULT (W32API *SetParameters)(IDirectInputEffect *,const DIEFFECT *,DWORD);
    HRESULT (W32API *Start)(IDirectInputEffect *,DWORD,DWORD);
    HRESULT (W32API *Stop)(IDirectInputEffect *);
    HRESULT (W32API *GetEffectStatus)(IDirectInputEffect *,DWORD *);
    HRESULT (W32API *Download)(IDirectInputEffect *);
    HRESULT (W32API *Unload)(IDirectInputEffect *);
    HRESULT (W32API *Escape)(IDirectInputEffect *,void *);
} IDirectInputEffectVtbl;
struct IDirectInputEffect { const IDirectInputEffectVtbl *lpVtbl; };
extern const GUID IID_IDirectInputEffect;
extern const GUID GUID_ConstantForce,GUID_RampForce,GUID_Square,GUID_Sine,GUID_Triangle,GUID_SawtoothUp,GUID_SawtoothDown,GUID_Spring,GUID_Damper,GUID_Inertia,GUID_Friction;
#endif
