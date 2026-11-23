"""Windows 98 SE export obligations of the CiukiOS system DLLs (fx-w32exports).

Every name below is an export of the Windows 98 SE DLL (or, where marked, one
that period games and installers import) which the CiukiOS DLL lacked when
the directive's inventory ran (docs/validation/fx-w32exports.md). The DLL
builders add these names to the set they must export: a name the CiukiOS
sources implement is exported as that implementation; any other name becomes
a W21 stub with the failure convention given here, the convention Windows 98
itself returns for an API it exports but does not implement
(ERROR_CALL_NOT_IMPLEMENTED, 120, with the API's documented failure value).

Sources:
* KERNEL32 4.10 and ADVAPI32 4.80 export sets: Geoff Chappell, "KERNEL32
  Functions" https://www.geoffchappell.com/studies/windows/win32/kernel32/api/
  and "ADVAPI32 Functions" .../win32/advapi32/api/ (version columns 4.10 and
  4.80 on the Windows line); ordinal-only KERNEL32 exports: Chappell
  .../kernel32/history/ords410.htm and Wine 10.0 dlls/kernel32/kernel32.spec
  ("win95 dlls import kernel32.dll by ordinal").
* USER32, GDI32 and WINMM 4.10.2222 (fx-gap61 g61w32r3): names and ordinals
  read from the export directories of the real Windows 98 SE DLLs by the
  rust-dos project's tools/win98_ordinals.py (https://github.com/dividebysandwich/
  rust-dos/tree/2a302ff/src/win32/ordinals, retrieved 2026-11-19), frozen in
  config/win98-exports.json; see docs/validation/fx-gap61-w32exports.md.
* ABI widths: the pinned Wine 10.0 .spec files (stub_signatures.CATALOG).
* DirectX 5 DSETUP.DLL ordinals: export directory of the DirectX 5
  redistributable (metadata only, read from the private acceptance media).

Conventions (stub_signatures): 0 FALSE/NULL/zero, 1 E_NOTIMPL,
2 MMSYSERR_NOTSUPPORTED, 3 the error code 120 itself (LSTATUS/DWORD-error
APIs), 4 -1 (INVALID_HANDLE_VALUE, INVALID_FILE_SIZE, HFILE_ERROR),
None no defined failure value (the stub stops the program with
STATUS_NOT_IMPLEMENTED when called; loading still succeeds).
IMPL marks a name a CiukiOS source must implement; a build without it fails.
"""
# SPDX-License-Identifier: LGPL-2.1-or-later
IMPL = 'impl'


def _table(spec):
    out = {}
    for convention, names in spec:
        for name in names.split():
            if name in out:
                raise ValueError('duplicate Windows 98 export obligation ' + name)
            out[name] = convention
    return out


# Windows 95/98 KERNEL32 ordinal-only exports (no name in the export table).
# Ordinals from Wine 10.0 kernel32.spec 1-100 and Chappell's 4.10 table
# (101-122); names are Wine's where Wine has the entry (ABI widths).
KERNEL32_ORDINALS = {
    'VxDCall0': 1, 'VxDCall1': 2, 'VxDCall2': 3, 'VxDCall3': 4, 'VxDCall4': 5, 'VxDCall5': 6,
    'VxDCall6': 7, 'VxDCall7': 8, 'VxDCall8': 9,
    'k32CharToOemA': 10, 'k32CharToOemBuffA': 11, 'k32OemToCharA': 12, 'k32OemToCharBuffA': 13,
    'k32LoadStringA': 14, 'k32wsprintfA': 15, 'k32wvsprintfA': 16, 'CommonUnimpStub': 17,
    'GetProcessDword': 18, 'ThunkTheTemplateHandle': 19, 'DosFileHandleToWin32Handle': 20,
    'Win32HandleToDosFileHandle': 21, 'DisposeLZ32Handle': 22, 'GDIReallyCares': 23,
    'GlobalAlloc16': 24, 'GlobalLock16': 25, 'GlobalUnlock16': 26, 'GlobalFix16': 27,
    'GlobalUnfix16': 28, 'GlobalWire16': 29, 'GlobalUnWire16': 30, 'GlobalFree16': 31,
    'GlobalSize16': 32, 'HouseCleanLogicallyDeadHandles': 33, 'GetWin16DOSEnv': 34,
    'LoadLibrary16': 35, 'FreeLibrary16': 36, 'GetProcAddress16': 37, 'AllocMappedBuffer': 38,
    'FreeMappedBuffer': 39, 'OT_32ThkLSF': 40, 'ThunkInitLSF': 41, 'LogApiThkLSF': 42,
    'ThunkInitLS': 43, 'LogApiThkSL': 44, 'Common32ThkLS': 45, 'ThunkInitSL': 46,
    'LogCBThkSL': 47, 'ReleaseThunkLock': 48, 'RestoreThunkLock': 49, 'W32S_BackTo32': 51,
    'GetThunkBuff': 52, 'GetThunkStuff': 53, 'K32WOWCallback16': 54, 'K32WOWCallback16Ex': 55,
    'K32WOWGetVDMPointer': 56, 'K32WOWHandle32': 57, 'K32WOWHandle16': 58,
    'K32WOWGlobalAlloc16': 59, 'K32WOWGlobalLock16': 60, 'K32WOWGlobalUnlock16': 61,
    'K32WOWGlobalFree16': 62, 'K32WOWGlobalAllocLock16': 63, 'K32WOWGlobalUnlockFree16': 64,
    'K32WOWGlobalLockSize16': 65, 'K32WOWYield16': 66, 'K32WOWDirectedYield16': 67,
    'K32WOWGetVDMPointerFix': 68, 'K32WOWGetVDMPointerUnfix': 69, 'K32WOWGetDescriptor': 70,
    'IsThreadId': 71, 'K32RtlLargeIntegerAdd': 72, 'K32RtlEnlargedIntegerMultiply': 73,
    'K32RtlEnlargedUnsignedMultiply': 74, 'K32RtlEnlargedUnsignedDivide': 75,
    'K32RtlExtendedLargeIntegerDivide': 76, 'K32RtlExtendedMagicDivide': 77,
    'K32RtlExtendedIntegerMultiply': 78, 'K32RtlLargeIntegerShiftLeft': 79,
    'K32RtlLargeIntegerShiftRight': 80, 'K32RtlLargeIntegerArithmeticShift': 81,
    'K32RtlLargeIntegerNegate': 82, 'K32RtlLargeIntegerSubtract': 83,
    'K32RtlConvertLongToLargeInteger': 84, 'K32RtlConvertUlongToLargeInteger': 85,
    '_LeaveSysLevel_NoThk': 86, 'SSOnBigStack': 87, 'SSCall': 88, 'FT_PrologPrime': 89,
    'QT_ThunkPrime': 90, 'PK16FNF': 91, 'GetPK16SysVar': 92, 'GetpWin16Lock': 93,
    '_CheckNotSysLevel': 94, '_ConfirmSysLevel': 95, '_ConfirmWin16Lock': 96,
    '_EnterSysLevel': 97, '_LeaveSysLevel': 98, 'RefreshDaylightInformation': 99,
    'TerminateThreadEx': 100, 'BoostFileCache': 101, 'TlsAllocGlobal': 102, 'TlsFreeGlobal': 103,
    'RPCHACKORAMA': 104, 'lstrtolW': 105, 'k32wcsicmp': 106, 'k32wcsupr': 107, 'lstrchrA': 108,
    'lstrcspnA': 109, 'lstrncpyA': 110, 'lstrrchrA': 111, 'lstrstrA': 112, 'lstrchrW': 113,
    'k32wcscmp': 114, 'k32wcsncmp': 115, 'lstrncpyW': 116, 'k32iswctype': 117, 'k32towupper': 118,
    'GetCryptApiExponentValue': 120, 'ThunkConnect32NonLocking': 121, 'SetTaskmonControl': 122,
}

# Windows 98 exports these undecorated names as the ANSI functions (Chappell:
# lstrcat, lstrcmp, ... "4.0 to 4.90 (Windows only)"); IsBadHuge*Ptr are the
# 32-bit IsBad*Ptr (Wine kernel32.spec forwards them the same way).
KERNEL32_ALIASES = {'lstrcat': 'lstrcatA', 'lstrcmp': 'lstrcmpA', 'lstrcmpi': 'lstrcmpiA',
                    'lstrcpy': 'lstrcpyA', 'lstrcpyn': 'lstrcpynA', 'lstrlen': 'lstrlenA',
                    'IsBadHugeReadPtr': 'IsBadReadPtr', 'IsBadHugeWritePtr': 'IsBadWritePtr',
                    # fx-gap61 w32r4: Wine 10.0 kernel32.spec `TlsAllocInternal() TlsAlloc`,
                    # `TlsFreeInternal(long) TlsFree`, `GetBinaryType(str ptr) GetBinaryTypeA`;
                    # UnMapLSFixArray is the Chappell spelling of UnMapSLFixArray (same entry).
                    'TlsAllocInternal': 'TlsAlloc', 'TlsFreeInternal': 'TlsFree',
                    'GetBinaryType': 'GetBinaryTypeA', 'UnMapLSFixArray': 'UnMapSLFixArray'}

KERNEL32 = _table([
    (IMPL, '''AddAtomA AddAtomW FindAtomA FindAtomW GetAtomNameA GetAtomNameW DeleteAtom InitAtomTable
        AreFileApisANSI SetFileApisToANSI SetFileApisToOEM FlushInstructionCache IsDebuggerPresent
        FatalExit FatalAppExitA FatalAppExitW OpenMutexA OpenMutexW GetConsoleCP GetConsoleOutputCP
        GetErrorMode ConvertToGlobalHandle MakeCriticalSectionGlobal ReinitializeCriticalSection
        UninitializeCriticalSection RegisterServiceProcess GetProcessFlags OpenVxDHandle
        VirtualQueryEx VirtualProtectEx CreateDirectoryExA CreateDirectoryExW
        GetProfileIntW GetProfileSectionW GetPrivateProfileSectionW GetPrivateProfileSectionNamesW
        WriteProfileStringW WriteProfileSectionW WritePrivateProfileSectionW
        EnumResourceTypesA EnumResourceTypesW EnumResourceLanguagesA EnumResourceLanguagesW
        GetProcessHeaps GetProcessShutdownParameters SetProcessShutdownParameters
        SetThreadExecutionState GetSystemTimeAdjustment GetDaylightFlag IsSystemResumeAutomatic
        OpenProfileUserMapping CloseProfileUserMapping GetCommProperties
        DosFileHandleToWin32Handle Win32HandleToDosFileHandle
        GetpWin16Lock _EnterSysLevel _LeaveSysLevel _LeaveSysLevel_NoThk _CheckNotSysLevel
        _ConfirmSysLevel _ConfirmWin16Lock ReleaseThunkLock RestoreThunkLock
        K32RtlLargeIntegerAdd K32RtlEnlargedIntegerMultiply K32RtlEnlargedUnsignedMultiply
        K32RtlEnlargedUnsignedDivide K32RtlExtendedLargeIntegerDivide K32RtlExtendedMagicDivide
        K32RtlExtendedIntegerMultiply K32RtlLargeIntegerShiftLeft K32RtlLargeIntegerShiftRight
        K32RtlLargeIntegerArithmeticShift K32RtlLargeIntegerNegate K32RtlLargeIntegerSubtract
        K32RtlConvertLongToLargeInteger K32RtlConvertUlongToLargeInteger
        k32CharToOemA k32CharToOemBuffA k32OemToCharA k32OemToCharBuffA
        OpenWaitableTimerA OpenWaitableTimerW InterlockedExchangeAdd SetCriticalSectionSpinCount
        CreateConsoleScreenBuffer ReadConsoleOutputA ReadConsoleOutputAttribute ReadConsoleOutputCharacterW
        ReadConsoleOutputW ScrollConsoleScreenBufferA ScrollConsoleScreenBufferW SetConsoleActiveScreenBuffer
        EnumCalendarInfoA EnumCalendarInfoExA EnumCalendarInfoExW EnumCalendarInfoW EnumDateFormatsA
        EnumDateFormatsExA EnumDateFormatsExW EnumDateFormatsW EnumSystemCodePagesA EnumSystemCodePagesW
        EnumSystemLocalesW EnumTimeFormatsA EnumTimeFormatsW GetCPInfoExA GetCalendarInfoA GetCalendarInfoW
        BuildCommDCBA BuildCommDCBAndTimeoutsA BuildCommDCBAndTimeoutsW BuildCommDCBW CommConfigDialogA
        CommConfigDialogW GetCommConfig GetDefaultCommConfigA GetDefaultCommConfigW SetCommConfig
        SetDefaultCommConfigA SetDefaultCommConfigW PurgeComm TransmitCommChar WaitCommEvent
        SetTimeZoneInformation
        SetLocaleInfoA SetLocaleInfoW SetComputerNameA SetComputerNameW
        Heap32First Heap32ListFirst Heap32ListNext Heap32Next'''),
    # Windows 95/98/Me export these but do not support them (Microsoft Learn:
    # "Windows 95/98/Me: Unsupported"); same Windows 98 result.
    (0, '''CopyFileExA CopyFileExW GetProcessPriorityBoost GetThreadPriorityBoost ReadFileScatter
        SetProcessPriorityBoost SetThreadPriorityBoost VirtualAllocEx VirtualFreeEx WriteFileGather'''),
    (4, 'FindFirstFileExA FindFirstFileExW SetThreadIdealProcessor'),
    # Windows 98 exports these, but implements them as ERROR_CALL_NOT_IMPLEMENTED
    # stubs (NT-only features) or CiukiOS lacks the backing service: FALSE/NULL/0.
    # FoldStringA/W: Windows 98 does not implement them (Platform SDK, January
    # 1999, FoldString QuickInfo: "Windows: Unsupported"; fx-gap61 w32r2).
    (0, '''BackupRead BackupSeek BackupWrite BeginUpdateResourceA BeginUpdateResourceW
        ContinueDebugEvent CreateIoCompletionPort CreateRemoteThread DebugActiveProcess
        DefineDosDeviceA DefineDosDeviceW EndUpdateResourceA EndUpdateResourceW
        FoldStringA FoldStringW
        GenerateConsoleCtrlEvent GetDevicePowerState GetNumberOfConsoleMouseButtons
        GetProcessTimes GetProcessWorkingSetSize GetQueuedCompletionStatus GetThreadSelectorEntry
        GetThreadTimes
        QueryDosDeviceA QueryDosDeviceW ReadDirectoryChangesW RequestDeviceWakeup
        RequestWakeupLatency CancelDeviceWakeupRequest SetCalendarInfoA SetCalendarInfoW
        SetConsoleCP SetConsoleOutputCP
        SetVolumeLabelW SetProcessWorkingSetSize SetSystemPowerState
        SetSystemTimeAdjustment SetThreadAffinityMask SetThreadLocale
        Toolhelp32ReadProcessMemory UpdateResourceA UpdateResourceW
        WaitForDebugEvent WriteConsoleInputW InvalidateNLSCache GetHandleContext SetHandleContext
        CreateSocketHandle GetProcessDword GlobalAlloc16 GlobalLock16 GlobalUnlock16 GlobalFix16
        GlobalWire16 GlobalUnWire16 GlobalSize16 LoadLibrary16 GetProcAddress16 GetThunkBuff
        GetThunkStuff GetPK16SysVar GetWin16DOSEnv ThunkInitLSF ThunkInitLS SSOnBigStack
        K32WOWGetVDMPointer K32WOWGetVDMPointerFix K32WOWGlobalAlloc16 K32WOWGlobalLock16
        K32WOWGlobalAllocLock16 K32WOWGlobalLockSize16 K32WOWHandle16 K32WOWHandle32
        K32WOWGlobalUnlock16  '''),
    (3, '''CreateTapePartition EraseTape GetTapeParameters GetTapePosition GetTapeStatus PrepareTape
        SetTapeParameters SetTapePosition WriteTapemark GetWriteWatch ResetWriteWatch'''),
    # fx-gap61 w32r3: directory change notifications (notify.c over the VFS
    # watch service, W32_F_WATCH) and mailslots (mailslot.c over call 105).
    # fx-ntfswrite round 4: GetCompressedFileSize (files.c, wide.c over
    # W32_F_COMPRESSED_SIZE), formerly a stub returning INVALID_FILE_SIZE.
    (IMPL, '''FindFirstChangeNotificationA FindFirstChangeNotificationW FindNextChangeNotification
        FindCloseChangeNotification CreateMailslotA CreateMailslotW GetMailslotInfo SetMailslotInfo
        GetCompressedFileSizeA GetCompressedFileSizeW'''),
    # Windows 95/98 internals (VxD, 16-bit thunks, Win32s, private string and
    # callback helpers) without a failure value: exported so that an importer
    # loads; a call stops with STATUS_NOT_IMPLEMENTED and one diagnostic.
    (None, '''        
            ThunkTheTemplateHandle
         GDIReallyCares   
           
          IsThreadId   
           BoostFileCache TlsAllocGlobal
        TlsFreeGlobal RPCHACKORAMA lstrtolW k32wcsicmp k32wcsupr lstrchrA lstrcspnA lstrncpyA
        lstrrchrA lstrstrA lstrchrW k32wcscmp k32wcsncmp lstrncpyW k32iswctype k32towupper
        GetCryptApiExponentValue ThunkConnect32NonLocking SetTaskmonControl
        AllocLSCallback  FreeLSCallback  GetLSCallbackTarget
        GetLSCallbackTemplate GetSLCallbackTarget GetSLCallbackTemplate IsLSCallback IsSLCallback
        Callback4 Callback8 Callback12 Callback16 Callback20 Callback24 Callback28 Callback32
        Callback36 Callback40 Callback44 Callback48 Callback52 Callback56 Callback60 Callback64
             CloseSystemHandle
        CreateKernelThread  GetProductName HeapSetFlags 
         NotifyNLSUserCache ResetNLSUserInfoCache RegisterSysMsgHandler
        SignalSysMsgHandlers  SetDaylightFlag QueryNumberOfEventLogRecords
        QueryOldestEventLogRecord     '''),
    # fx-gap61 w32r4: the Windows 9x internals ported from Wine 10.0 krnl386.exe16 (sdk/win32/kernel32/
    # w9xint.c, FT_PrologPrime/QT_ThunkPrime in thunk.c); table in docs/validation/fx-gap61-w32r4.md.
    (IMPL, '''CommonUnimpStub HouseCleanLogicallyDeadHandles DisposeLZ32Handle TerminateThreadEx RefreshDaylightInformation K32_RtlNtStatusToDosError _DebugOut _DebugPrintf dprintf GlobalFree16 GlobalUnfix16 FreeLibrary16 K32WOWGlobalFree16 K32WOWGlobalUnlockFree16 K32WOWGetVDMPointerUnfix K32WOWYield16 K32WOWDirectedYield16 K32WOWGetDescriptor MapHModuleLS MapHModuleSL K32WOWCallback16Ex K32WOWCallback16 ThunkInitSL AllocSLCallback FreeSLCallback PK16FNF AllocMappedBuffer FreeMappedBuffer VxDCall0 VxDCall1 VxDCall2 VxDCall3 VxDCall4 VxDCall5 VxDCall6 VxDCall7 VxDCall8 LogApiThkLSF LogApiThkSL LogCBThkSL MapHInstLS MapHInstLS_PN MapHInstSL MapHInstSL_PN W32S_BackTo32 SSCall FT_PrologPrime QT_ThunkPrime k32LoadStringA k32wsprintfA k32wvsprintfA K32_NtCreateFile
        Common32ThkLS OT_32ThkLSF'''),
    # winbase.h BOOL SetMessageWaitingIndicator(HANDLE, ULONG) (KERNEL32 4.10 and later): not backed.
    (0, 'SetMessageWaitingIndicator'),
])

# ADVAPI32 4.80 (Windows 98 SE): NT security, event log and service APIs that
# Windows 98 exports as ERROR_CALL_NOT_IMPLEMENTED stubs.
ADVAPI32 = _table([
    (IMPL, '''BuildExplicitAccessWithNameA BuildExplicitAccessWithNameW BuildTrusteeWithNameA
        BuildTrusteeWithNameW BuildTrusteeWithSidA BuildTrusteeWithSidW
        BuildImpersonateTrusteeA BuildImpersonateTrusteeW
        BuildImpersonateExplicitAccessWithNameA BuildImpersonateExplicitAccessWithNameW
        GetTrusteeNameA GetTrusteeNameW GetTrusteeTypeA GetTrusteeTypeW
        GetMultipleTrusteeA GetMultipleTrusteeW GetMultipleTrusteeOperationA
        GetMultipleTrusteeOperationW MapGenericMask'''),
    # fx-xf5: the Windows 9x hive calls over the registry service (sdk/win32/advapi32/registry_hive.c).
    # RegRestoreKeyA/W stay ERROR_CALL_NOT_IMPLEMENTED: the Win32 SDK lists RegRestoreKey as
    # "Windows: Unsupported" (Windows 95/98).
    (IMPL, '''RegLoadKeyA RegLoadKeyW RegSaveKeyA RegSaveKeyW RegUnLoadKeyA RegUnLoadKeyW
        RegReplaceKeyA RegReplaceKeyW'''),
    (0, '''AccessCheckAndAuditAlarmA AccessCheckAndAuditAlarmW AddAce AddAuditAccessAce
        AdjustTokenGroups AllocateLocallyUniqueId AreAllAccessesGranted AreAnyAccessesGranted
        BackupEventLogA BackupEventLogW CancelOverlappedAccess ClearEventLogA ClearEventLogW
        CloseEventLog
       
       
        CreatePrivateObjectSecurity CreateProcessAsUserA
        DeleteAce DeregisterEventSource DestroyPrivateObjectSecurity
        DuplicateToken DuplicateTokenEx EnumDependentServicesA EnumDependentServicesW
        EnumServicesStatusA EnumServicesStatusW EqualPrefixSid FindFirstFreeAce GetAce
        GetAclInformation GetCurrentHwProfileW GetKernelObjectSecurity GetNumberOfEventLogRecords
        GetOldestEventLogRecord GetPrivateObjectSecurity
        GetSecurityDescriptorControl GetSecurityDescriptorDacl GetSecurityDescriptorGroup
        GetSecurityDescriptorOwner GetSecurityDescriptorSacl
        GetServiceDisplayNameA GetServiceDisplayNameW GetServiceKeyNameA GetServiceKeyNameW
        ImpersonateLoggedOnUser ImpersonateNamedPipeClient IsValidAcl IsValidSecurityDescriptor
        LogonUserA LogonUserW LookupAccountNameA LookupAccountNameW LookupPrivilegeDisplayNameA
        LookupPrivilegeDisplayNameW LookupPrivilegeNameA LookupPrivilegeNameW MakeAbsoluteSD
        MakeSelfRelativeSD NotifyBootConfigStatus NotifyChangeEventLog ObjectCloseAuditAlarmA
        ObjectCloseAuditAlarmW ObjectDeleteAuditAlarmA ObjectDeleteAuditAlarmW ObjectOpenAuditAlarmA
        ObjectOpenAuditAlarmW ObjectPrivilegeAuditAlarmA ObjectPrivilegeAuditAlarmW
        OpenBackupEventLogA OpenBackupEventLogW OpenEventLogA OpenEventLogW PrivilegeCheck
        PrivilegedServiceAuditAlarmA PrivilegedServiceAuditAlarmW QueryServiceConfigA
        QueryServiceLockStatusA QueryServiceLockStatusW QueryServiceObjectSecurity ReadEventLogA
        ReadEventLogW RegisterEventSourceA RegisterEventSourceW RegisterServiceCtrlHandlerA
        RegisterServiceCtrlHandlerW ReportEventA ReportEventW SetAclInformation
        SetKernelObjectSecurity SetPrivateObjectSecurity SetSecurityDescriptorGroup
        SetSecurityDescriptorSacl SetServiceBits SetServiceObjectSecurity SetServiceStatus
        SetThreadToken SetTokenInformation StartServiceCtrlDispatcherA StartServiceCtrlDispatcherW
        '''),
    # Win32 error-code results (ERROR_CALL_NOT_IMPLEMENTED returned, not FALSE).
    (3, '''BuildSecurityDescriptorA BuildSecurityDescriptorW GetAccessPermissionsForObjectA
        GetAccessPermissionsForObjectW GetAuditedPermissionsFromAclA GetAuditedPermissionsFromAclW
        GetEffectiveRightsFromAclA GetEffectiveRightsFromAclW GetExplicitEntriesFromAclA
        GetExplicitEntriesFromAclW GetNamedSecurityInfoA GetNamedSecurityInfoExA
        GetNamedSecurityInfoExW GetNamedSecurityInfoW GetSecurityInfo GetSecurityInfoExA
        GetSecurityInfoExW LookupSecurityDescriptorPartsA LookupSecurityDescriptorPartsW
        SetEntriesInAccessListA SetEntriesInAccessListW SetEntriesInAclA SetEntriesInAclW
        SetEntriesInAuditListA SetEntriesInAuditListW SetNamedSecurityInfoA SetNamedSecurityInfoExA
        SetNamedSecurityInfoExW SetNamedSecurityInfoW SetSecurityInfo SetSecurityInfoExA
        SetSecurityInfoExW RegGetKeySecurity RegNotifyChangeKeyValue
        RegQueryMultipleValuesA RegQueryMultipleValuesW
        RegRestoreKeyA RegRestoreKeyW RegSetKeySecurity
        ConvertAccessToSecurityDescriptorA
        ConvertAccessToSecurityDescriptorW ConvertSecurityDescriptorToAccessA
        ConvertSecurityDescriptorToAccessNamedA ConvertSecurityDescriptorToAccessNamedW
        ConvertSecurityDescriptorToAccessW GetOverlappedAccessResults TrusteeAccessToObjectA
        TrusteeAccessToObjectW'''),
    # Undocumented; no defined failure value.
    (None, 'RegRemapPreDefKey'),
    # GetSecurityDescriptorLength returns the length; 0 for an invalid descriptor.
    (0, 'GetSecurityDescriptorLength'),
    # CryptoAPI 1.0 (ADVAPI32 "4.0 from Windows NT 4.0, and higher" and
    # "4.80 and higher"): Windows 98 SE routes it to the Microsoft Base
    # Cryptographic Provider. fx-gap61 (W32-2): the client is Wine 10.0's
    # advapi32 crypt.c built as the upper module ADVCRYPT (patch 0043), which
    # the facade forwards these names to (scripts/win32/facades.CRYPT_FORWARDS),
    # and the provider is RSAENH (HKLM Software\Microsoft\Cryptography\Defaults).
    (IMPL, '''CryptAcquireContextA CryptAcquireContextW CryptContextAddRef CryptCreateHash
        CryptDecrypt CryptDeriveKey CryptDestroyHash CryptDestroyKey CryptDuplicateHash
        CryptDuplicateKey CryptEncrypt CryptEnumProviderTypesA CryptEnumProviderTypesW
        CryptEnumProvidersA CryptEnumProvidersW CryptExportKey CryptGenKey CryptGenRandom
        CryptGetDefaultProviderA CryptGetDefaultProviderW CryptGetHashParam CryptGetKeyParam
        CryptGetProvParam CryptGetUserKey CryptHashData CryptHashSessionKey CryptImportKey
        CryptReleaseContext CryptSetHashParam CryptSetKeyParam CryptSetProvParam
        CryptSetProviderA CryptSetProviderExA CryptSetProviderExW CryptSetProviderW
        CryptSignHashA CryptSignHashW CryptVerifySignatureA CryptVerifySignatureW'''),
])

# Windows 9x DirectDraw/DirectSound HAL exports used by DirectX 2-5 runtime
# DLLs and vendor display-driver DLLs (Wine ddraw.spec lists them as stubs).
DDRAW = _table([(IMPL, '''DDHAL32_VidMemAlloc DDHAL32_VidMemFree DDInternalLock DDInternalUnlock
    DSoundHelp GetNextMipMap HeapVidMemAllocAligned InternalLock InternalUnlock
    LateAllocateSurfaceMem VidMemAlloc VidMemAmountFree VidMemFini VidMemFree VidMemInit
    VidMemLargestFree AcquireDDThreadLock ReleaseDDThreadLock D3DParseUnknownCommand
    GetAliasedVidMem''')])

# fx-inst-engines: Windows 95/98 GDI32 exports the CiukiOS DLL lacked and a census installer imported
# statically: Inno Setup 5's Compil32.exe (a Delphi 7 program launched by the finish page) was refused with
# `missing-export gdi32.dll GetEnhMetaFilePaletteEntries` after GetFontLanguageInfo. They are the enhanced-
# metafile, ICM, colour-space, kerning/glyph-outline and world-transform entry points of the Windows 95/98
# GDI32 (Platform SDK "Requirements: Windows 95/98 ... Gdi32.lib", or stubs that fail on 9x), taken from
# the pinned Wine 10.0 gdi32.spec minus the Windows XP/Vista-only additions (font resources EX, OpenType
# Script* API, font-file data, *I glyph-index functions, ICM registry updates). A name without a CiukiOS
# implementation is the W21 stub of this module: FALSE/NULL with ERROR_CALL_NOT_IMPLEMENTED, as Windows 9x
# answers the NT-only world transforms. Loading never fails on them.
GDI32 = _table([
    (IMPL, 'SetObjectOwner'),
    # fx-gap61 w32r4: ported from Wine 10.0 (docs/validation/fx-gap61-w32r4-ports.md); GetGlyphOutline and
    # GetKerningPairs are GetGlyphOutlineA/GetKerningPairsA under a second name (ALIASES, not listed here).
    (IMPL, '''AddFontResourceW CombineTransform CreateDIBPatternBrush CreateScalableFontResourceW EnumEnhMetaFile
        EnumFontsW EnumICMProfilesA EnumICMProfilesW GdiGetBatchLimit GetCharABCWidthsFloatW GetCharWidthFloatW
        GetCharacterPlacementA GetEnhMetaFileDescriptionA GetEnhMetaFileDescriptionW GetEnhMetaFilePaletteEntries
        GetKerningPairsW GetMetaFileA GetMetaFileW GetOutlineTextMetricsW GetRasterizerCaps PlayEnhMetaFileRecord
        PolyTextOutA PolyTextOutW RemoveFontResourceW SetICMMode GetMetaRgn SetMetaRgn'''),
    (0, '''CancelDC CreateColorSpaceA FixBrushOrgEx GetColorSpace GetEnhMetaFileA GetEnhMetaFileW
        GetGraphicsMode GetICMProfileA GetICMProfileW GetLogColorSpaceA GetLogColorSpaceW GetRelAbs
        GetWorldTransform ModifyWorldTransform SetColorSpace SetGraphicsMode SetICMProfileA SetICMProfileW
        SetRelAbs SetVirtualResolution SetWorldTransform'''),
    # fx-gap61 g61w32r3: the rest of the Windows 98 SE GDI32 export set (config/win98-exports.json). The EUDC,
    # magic-colour and ICM registry entry points have no Wine 10.0 implementation (fx-gap61 w32r4); SetLayout
    # (right-to-left mirroring, Windows 98 Arabic/Hebrew editions) needs mirroring in the GDI mapping core
    # (docs/validation/fx-gap61-w32r4-ports.md); the builder emits them as typed W21 stubs (FALSE/NULL/0
    # with ERROR_CALL_NOT_IMPLEMENTED).
    (0, '''EnableEUDC SetMagicColors UpdateICMRegKeyA UpdateICMRegKeyW'''),
    # SetLayout fails with GDI_ERROR (0xFFFFFFFF, Microsoft "SetLayout"), never with 0 (LAYOUT_LTR would read as
    # the previous layout of a successful call).
    (4, 'SetLayout'),
    # Windows 9x GDI internals (spooler journal, 16-bit palette hooks, device-capabilities extension):
    # no documented prototype, no failure value.
    # fx-gap61 w32r4: wingdi.h ICM entry points (BOOL; Windows 98 ICM 2.0) and the Windows 9x ANSI
    # GetFontResourceInfo (shape of Wine 10.0 GetFontResourceInfoW(str ptr ptr long)): FALSE with 120.
    (0, 'CheckColorsInGamut ColorCorrectPalette ColorMatchToTarget GetFontResourceInfo'),
    (None, '''ByeByeGDI DeviceCapabilitiesEx
        DeviceCapabilitiesExA DeviceCapabilitiesExW GdiPlayDCScript GdiPlayJournal GdiPlayScript
        SetFontEnumeration gdiPlaySpoolStream'''),
    # fx-gap61 w32r4: data exports, pointers to the palette functions (Wine 10.0 dlls/gdi32/dc.c).
    (IMPL, 'pfnRealizePalette pfnSelectPalette'),
])

# USER32: the Windows 95/98 DDEML and input/shell exports that the Visual
# Basic 5 runtime (MSVBVM50.DLL, shipped on game CDs next to VB setup
# programs) and the Internet Explorer 4/5 SHDOCVW.DLL import. Without a
# Windows 98 SE USER32 export table only importer-proven names are listed.
USER32 = _table([(0, '''AttachThreadInput DdeConnectList DdeDisconnectList DdeQueryNextServer GetShellWindow
    ShowWindowAsync'''),
    # fx-gap61 w32r4: DDEML functions ported from Wine 10.0 onto sdk/win32/user32/dde.c (DdeConnectList,
    # DdeQueryNextServer and DdeDisconnectList are FIXME placeholders in Wine 10.0 and stay typed stubs).
    (IMPL, '''DdeAbandonTransaction DdeAddData DdeEnableCallback DdeKeepStringHandle DdePostAdvise
        DdeQueryConvInfo DdeReconnect DdeSetUserHandle'''),
    # fx-gap61 g61w32r3: the rest of the Windows 98 SE USER32 export set (config/win98-exports.json). Each
    # name is a typed W21 stub (FALSE/NULL/0 with ERROR_CALL_NOT_IMPLEMENTED) unless USER32_ALIASES maps it
    # to an implementation; Windows 98 itself does not implement the desktop/window-station and NT
    # security families it exports.
    (0, '''AlignRects BlockInput CloseDesktop CloseWindowStation CreateDesktopA CreateDesktopW
        CreateWindowStationA CreateWindowStationW DdeImpersonateClient DdeSetQualityOfService DragObject
        DrawFrame DrawMenuBarTemp EndTask EnumDesktopWindows EnumDesktopsA EnumDesktopsW
        EnumWindowStationsA EnumWindowStationsW GetAltTabInfo GetGuiResources GetInputDesktop
        GetMouseMovePoints GetProcessDefaultLayout GetProcessWindowStation GetThreadDesktop
        GetUserObjectInformationA GetUserObjectInformationW GetUserObjectSecurity IMPGetIMEA IMPGetIMEW
        IMPQueryIMEA IMPQueryIMEW IMPSetIMEA IMPSetIMEW ImpersonateDdeClientWindow IsHungThread
        LockWindowStation OpenDesktopA OpenDesktopW OpenInputDesktop OpenWindowStationA
        OpenWindowStationW RegisterDeviceNotificationA RegisterDeviceNotificationW RegisterLogonProcess
        RegisterSystemThread RegisterTasklist SendIMEMessageExA SendIMEMessageExW SetDebugErrorLevel
        SetLogonNotifyWindow SetProcessDefaultLayout SetProcessWindowStation SetShellWindow
        SetSysColorsTemp SetSystemCursor SetThreadDesktop SetUserObjectInformationA
        SetUserObjectInformationW SetUserObjectSecurity SwitchDesktop UnloadKeyboardLayout
        UnlockWindowStation UnregisterDeviceNotification UserClientDllInitialize UserSignalProc
        WINNLSEnableIME WINNLSGetEnableStatus WINNLSGetIMEHotkey'''),
    # fx-gap61 w32r4: Windows 98 functions ported from Wine 10.0 (sdk/win32/user32/w32r4_ports.c;
    # docs/validation/fx-gap61-w32r4-ports.md). SetWindowsHookW is the Unicode twin of SetWindowsHookA;
    # RegisterHotKey/UnregisterHotKey use the desktop's hot-key table (DESK_HOTKEY, sdk/win32/user32/w32r4_hotkey.c).
    (IMPL, '''GetCursorInfo GetGUIThreadInfo GetScrollBarInfo GetTitleBarInfo FlashWindowEx
        SendMessageCallbackA SendMessageCallbackW EnumPropsA EnumPropsW EnumPropsExA EnumPropsExW
        GetWindowModuleFileNameA GetWindowModuleFileNameW RealChildWindowFromPoint GetClassWord
        SetClassWord GetMessageExtraInfo SetMessageExtraInfo GetInputState MenuItemFromPoint DrawCaption
        DrawCaptionTempA DrawCaptionTempW ChangeMenuA ChangeMenuW SwapMouseButton TileChildWindows
        CascadeChildWindows LookupIconIdFromDirectory LookupIconIdFromDirectoryEx InSendMessageEx
        BroadcastSystemMessageA BroadcastSystemMessageW EnumDisplayDevicesA EnumDisplaySettingsExA
        ChangeDisplaySettingsExA AnimateWindow SwitchToThisWindow GetKBCodePage SetLastErrorEx
        SetMessageQueue PaintDesktop SetDeskWallpaper EditWndProc GetInternalWindowPos
        SetInternalWindowPos SetWindowsHookW RegisterHotKey UnregisterHotKey'''),
    # Windows 9x internals (USER16 helpers, power management, shell hooks) without a documented
    # prototype: no failure value; exported so that an importer loads, a call stops with
    # STATUS_NOT_IMPLEMENTED and one diagnostic.
    (None, '''ClientThreadConnect GetNextQueueWindow HasSystemSleepStarted InitSharedTable InitTask
        ModifyAccess PlaySoundEvent RegisterNetworkCapabilities SetDesktopBitmap
        SetWindowFullScreenState SysErrorBox UserIsSystemResumeAutomatic UserSetDeviceHoldState
        UserTickleTimer WNDPROC_CALLBACK WinOldAppHackoMatic YieldTask _SetProcessDefaultLayout'''),
])

# Windows 98 SE exports that are another export's implementation (same stack width): Wine 10.0
# user32.spec (`IsDialogMessage` -> IsDialogMessageA, `TranslateAccelerator` -> TranslateAcceleratorA)
# and winmm.spec (`DrvClose` -> CloseDriver, `DrvDefDriverProc` -> DefDriverProc, `DrvOpen` ->
# OpenDriver, `DrvSendMessage` -> SendDriverMessage, `DrvOpenA` -> OpenDriverA).
ALIASES = {'user32.dll': {'IsDialogMessage': 'IsDialogMessageA',
                          'TranslateAccelerator': 'TranslateAcceleratorA',
                          # fx-gap61 w32r4: Wine 10.0 user32.spec `RealGetWindowClass` ->
                          # RealGetWindowClassA, `BroadcastSystemMessage` -> BroadcastSystemMessageA,
                          # `CallMsgFilter` (NtUserCallMsgFilter, the CallMsgFilterA behaviour).
                          'RealGetWindowClass': 'RealGetWindowClassA',
                          'BroadcastSystemMessage': 'BroadcastSystemMessageA',
                          'CallMsgFilter': 'CallMsgFilterA'},
           # fx-gap61 w32r4: Wine 10.0 gdi32.spec `GetGlyphOutline` -> GetGlyphOutlineA,
           # `GetKerningPairs` -> GetKerningPairsA.
           'gdi32.dll': {'GetGlyphOutline': 'GetGlyphOutlineA', 'GetKerningPairs': 'GetKerningPairsA'},
           'winmm.dll': {'DrvClose': 'CloseDriver', 'DrvDefDriverProc': 'DefDriverProc',
                         'DrvOpen': 'OpenDriver', 'DrvSendMessage': 'SendDriverMessage',
                         'DrvOpenA': 'OpenDriverA',
                         # Windows 98: PlaySound (ordinal 18) is the ANSI PlaySoundA (ordinal 2); the old
                         # `PlaySound @2` alias of f5-15B is replaced by the pinned ordinals.
                         'PlaySound': 'PlaySoundA'}}

# WINMM 4.03 (Windows 98): multimedia exports the census and the trial media
# import (RollerCoaster Tycoon writes saves with mmioCreateChunk/mmioWrite;
# Unreal's Galaxy.dll queries aux/mixer devices; DirectInput 5 calls
# joyConfigChanged).
WINMM = _table([
    (IMPL, '''mmioWrite mmioCreateChunk auxGetDevCapsA auxGetDevCapsW auxGetVolume auxSetVolume
        auxOutMessage mixerGetDevCapsA mixerGetDevCapsW joyConfigChanged mmsystemGetVersion
        waveOutGetErrorTextA waveOutGetErrorTextW midiOutGetErrorTextA midiOutGetErrorTextW
        midiInGetErrorTextA midiInGetErrorTextW'''),
    # fx-gap61 w32r4: ported from Wine 10.0 dlls/winmm (docs/validation/fx-gap61-w32r4-ports.md): custom
    # I/O procedures, buffer changes, renames and messages of the MMIO layer (mmio.c), the installable-
    # driver services (driver.c), the MCI driver services and command tables (mci.c), the MIDI driver
    # messages and stream position (winmm.c).
    (IMPL, '''mmioSetBuffer mmioRenameA mmioRenameW mmioSendMessage mmioInstallIOProcA mmioInstallIOProcW
        DriverCallback GetDriverFlags mciDriverNotify mciDriverYield mciFreeCommandResource
        mciGetDriverData mciLoadCommandResource mciSetDriverData midiInMessage midiOutMessage
        midiStreamPosition'''),
    # fx-gap61 g61w32r3: the rest of the Windows 98 SE WINMM export set (config/win98-exports.json).
    # Wine 10.0 implements none of these (winmm.c: midiConnect/midiDisconnect FIXME MMSYSERR_ERROR,
    # midiOutCachePatches/midiOutCacheDrumPatches FIXME MMSYSERR_NOTSUPPORTED): MMSYSERR_NOTSUPPORTED
    # with error 120.
    (2, '''midiConnect midiDisconnect midiOutCacheDrumPatches midiOutCachePatches'''),
    # 16-bit thunk glue (WINMM.DLL <-> MMSYSTEM.DLL): no prototype, no failure value.
    (None, 'mmioInstallIOProc16 winmmf_ThunkData32 winmmsl_ThunkData32'),
])

# DirectX 5 DSETUP.DLL export ordinals (DSETUP32.DLL imports 7, 12, 13, 14).
DSETUP_ORDINALS = {'DirectXDeviceDriverSetupA': 1, 'DirectXDeviceDriverSetupW': 2,
                   'DirectXRegisterApplicationA': 3, 'DirectXRegisterApplicationW': 4,
                   'DirectXSetupA': 5, 'DirectXSetupIsJapan': 6, 'DirectXSetupIsJapanNec': 7,
                   'DirectXSetupW': 8, 'DirectXUnRegisterApplication': 9,
                   'DirectXSetupSetCallback': 10, 'DirectXSetupGetVersion': 11,
                   'DirectXSetupCallback': 12, 'DirectXSetupGetFileVersion': 13,
                   'DirectXLoadString': 14, 'DirectXSetup': 15}

REQUIRED = {'kernel32.dll': KERNEL32, 'advapi32.dll': ADVAPI32, 'ddraw.dll': DDRAW,
            'gdi32.dll': GDI32, 'user32.dll': USER32, 'winmm.dll': WINMM}
ORDINALS = {'kernel32.dll': KERNEL32_ORDINALS, 'dsetup.dll': DSETUP_ORDINALS,
            'dsetup32.dll': DSETUP_ORDINALS}
# Stack widths (stdcall argument count) of obligations that the Wine 10.0
# spec lists without arguments or not at all; from the Windows Platform SDK
# prototypes (aclapi.h, accctrl.h, tlhelp32.h, winbase.h).
ABI = {('kernel32.dll', 'Heap32First'): 3, ('kernel32.dll', 'Heap32ListNext'): 2,
       ('kernel32.dll', 'Heap32Next'): 1, ('kernel32.dll', 'CancelDeviceWakeupRequest'): 1,
       ('advapi32.dll', 'CancelOverlappedAccess'): 1,
       ('advapi32.dll', 'ConvertAccessToSecurityDescriptorA'): 5,
       ('advapi32.dll', 'ConvertAccessToSecurityDescriptorW'): 5,
       ('advapi32.dll', 'ConvertSecurityDescriptorToAccessA'): 7,
       ('advapi32.dll', 'ConvertSecurityDescriptorToAccessW'): 7,
       ('advapi32.dll', 'ConvertSecurityDescriptorToAccessNamedA'): 7,
       ('advapi32.dll', 'ConvertSecurityDescriptorToAccessNamedW'): 7,
       ('advapi32.dll', 'GetOverlappedAccessResults'): 4,
       ('advapi32.dll', 'ObjectDeleteAuditAlarmA'): 3,
       ('advapi32.dll', 'TrusteeAccessToObjectA'): 6, ('advapi32.dll', 'TrusteeAccessToObjectW'): 6,
       ('advapi32.dll', 'GetAccessPermissionsForObjectA'): 8,
       ('advapi32.dll', 'GetAccessPermissionsForObjectW'): 8,
       ('advapi32.dll', 'SetEntriesInAccessListA'): 6, ('advapi32.dll', 'SetEntriesInAccessListW'): 6,
       ('advapi32.dll', 'SetEntriesInAuditListA'): 6, ('advapi32.dll', 'SetEntriesInAuditListW'): 6,
       ('advapi32.dll', 'SetNamedSecurityInfoExA'): 9, ('advapi32.dll', 'SetNamedSecurityInfoExW'): 9,
       ('advapi32.dll', 'SetSecurityInfoExA'): 9, ('advapi32.dll', 'SetSecurityInfoExW'): 9,
       # USER32 exports Wine 10.0 lists as `stub` (no argument list): widths of the documented or
       # header-published prototypes (winuser.h GetMouseMovePoints, winnls32.h IMP*IME, EndTask,
       # LockWindowStation/UnlockWindowStation, DrawFrame, IsHungThread).
       ('user32.dll', 'GetMouseMovePoints'): 5, ('user32.dll', 'IMPGetIMEA'): 2,
       ('user32.dll', 'IMPGetIMEW'): 2, ('user32.dll', 'IMPQueryIMEA'): 1,
       ('user32.dll', 'IMPQueryIMEW'): 1, ('user32.dll', 'IMPSetIMEA'): 2,
       ('user32.dll', 'IMPSetIMEW'): 2, ('user32.dll', 'EndTask'): 3,
       ('user32.dll', 'LockWindowStation'): 1, ('user32.dll', 'UnlockWindowStation'): 1,
       ('user32.dll', 'GetInputDesktop'): 0, ('user32.dll', 'DrawFrame'): 4,
       ('user32.dll', 'IsHungThread'): 1,
       # fx-gap61 w32r4: winbase.h SetMessageWaitingIndicator(HANDLE, ULONG).
       ('kernel32.dll', 'SetMessageWaitingIndicator'): 2,
       ('gdi32.dll', 'CheckColorsInGamut'): 4, ('gdi32.dll', 'ColorCorrectPalette'): 4,
       ('gdi32.dll', 'ColorMatchToTarget'): 3, ('gdi32.dll', 'GetFontResourceInfo'): 4}
_UNSET = object()

# Windows 98 SE export ordinals (config/win98-exports.json: the export directory of the real DLLs).
# `pins(dll)` maps a name to its ordinal; `unnamed(dll)` lists the ordinal-only slots (no name in the
# export table, e.g. GDI32 100-104, WINMM 1, 3, 4). Builders export every named obligation and every
# name they already export at its Windows 98 ordinal, because ordinal imports bind by number.
_FROZEN = None


def _frozen():
    global _FROZEN
    if _FROZEN is None:
        import json
        from pathlib import Path
        path = Path(__file__).resolve().parents[2] / 'config/win98-exports.json'
        _FROZEN = json.loads(path.read_text())['dlls']
    return _FROZEN


def pins(dll):
    """Name -> Windows 98 SE ordinal of every named export of DLL ({} when no table is frozen)."""
    row = _frozen().get(dll.lower(), {})
    return dict(row.get('ordinals', {}))


def unnamed(dll):
    """Ordinal-only slots of the Windows 98 SE DLL, as ordinals."""
    row = _frozen().get(dll.lower(), {}).get('ordinal_only', {})
    return sorted(o for name, o in row.items() if name.startswith('#'))  # KERNEL32's carry names: ORDINALS


def pin_suffix(dll, name):
    """' @N' for a name with a frozen Windows 98 ordinal, else ''."""
    ordinal = pins(dll).get(name)
    return f' @{ordinal}' if ordinal else ''


def names(dll):
    """Every obligation of DLL (implemented or stubbed), as a set."""
    return set(REQUIRED.get(dll.lower(), {}))


def implemented(dll):
    return {n for n, c in REQUIRED.get(dll.lower(), {}).items() if c == IMPL}


def convention(dll, name, default=_UNSET):
    """The stub failure convention of NAME, or DEFAULT when it has no entry."""
    value = REQUIRED.get(dll.lower(), {}).get(name, _UNSET)
    if value is _UNSET or value == IMPL:
        return None if default is _UNSET else default
    return value


def has(dll, name):
    return name in REQUIRED.get(dll.lower(), {})


# fx-gap61 w32r4: the obligations that stay nonreturning (convention None), each with the reason a returning
# stub would be wrong. A returning stdcall stub must remove exactly its arguments; with no published prototype
# and no Wine implementation the width is unknown, and a wrong width corrupts the caller's stack. Wine 10.0
# itself raises EXCEPTION_WINE_STUB for its `stub` entries, the same class of result. Table and sources:
# docs/validation/fx-gap61-w32r4.md. tests/host/win32/test_w32r4_stubs.py checks the built DLLs against it.
UNTYPED_REASONS = {
    'wine-stub': 'Wine 10.0 lists it as `stub` (a call raises EXCEPTION_WINE_STUB); no published prototype',
    'no-source': 'Windows 9x internal (Chappell: undocumented); not in Wine 10.0; no published prototype',
    'thunk-data': 'flat-thunk data block of the 16-bit MMSYSTEM.DLL (ThunkConnect16 data), not a function',
}
UNTYPED = {
    'kernel32.dll': dict(
        [(n, 'wine-stub') for n in """ThunkTheTemplateHandle GDIReallyCares IsThreadId AllocLSCallback FreeLSCallback
            GetLSCallbackTarget GetLSCallbackTemplate GetSLCallbackTarget GetSLCallbackTemplate IsLSCallback
            IsSLCallback CloseSystemHandle CreateKernelThread GetProductName HeapSetFlags NotifyNLSUserCache
            RegisterSysMsgHandler SetDaylightFlag QueryNumberOfEventLogRecords QueryOldestEventLogRecord""".split()] +
        [(n, 'no-source') for n in """BoostFileCache TlsAllocGlobal TlsFreeGlobal RPCHACKORAMA lstrtolW k32wcsicmp
            k32wcsupr lstrchrA lstrcspnA lstrncpyA lstrrchrA lstrstrA lstrchrW k32wcscmp k32wcsncmp lstrncpyW
            k32iswctype k32towupper GetCryptApiExponentValue ThunkConnect32NonLocking SetTaskmonControl
            ResetNLSUserInfoCache SignalSysMsgHandlers Callback4 Callback8 Callback12 Callback16 Callback20
            Callback24 Callback28 Callback32 Callback36 Callback40 Callback44 Callback48 Callback52 Callback56
            Callback60 Callback64""".split()]),
    'user32.dll': dict(
        [(n, 'wine-stub') for n in 'ClientThreadConnect PlaySoundEvent RegisterNetworkCapabilities WNDPROC_CALLBACK'.split()] +
        [(n, 'no-source') for n in """GetNextQueueWindow HasSystemSleepStarted InitSharedTable InitTask ModifyAccess
            SetDesktopBitmap SetWindowFullScreenState SysErrorBox UserIsSystemResumeAutomatic UserSetDeviceHoldState
            UserTickleTimer WinOldAppHackoMatic YieldTask _SetProcessDefaultLayout""".split()]),
    'gdi32.dll': {n: 'wine-stub' for n in """ByeByeGDI DeviceCapabilitiesEx DeviceCapabilitiesExA DeviceCapabilitiesExW
        GdiPlayDCScript GdiPlayJournal GdiPlayScript SetFontEnumeration gdiPlaySpoolStream""".split()},
    'winmm.dll': {'mmioInstallIOProc16': 'wine-stub', 'winmmf_ThunkData32': 'thunk-data',
                  'winmmsl_ThunkData32': 'thunk-data'},
    'advapi32.dll': {'RegRemapPreDefKey': 'wine-stub'},
}
