; Authored NSIS 3 period installer (fx-inst-acceptance). Compiled only by the
; NSIS 3.11 of config/nsis3.json, as an ANSI installer: NSIS 3 Unicode
; installers use the wide APIs that Windows 95/98 lack (NSIS documentation,
; "Unicode installer": ANSI builds run on 9x). The wizard has the directory
; and instfiles pages; the acceptance case starts it silent (/S, as the NSIS 2
; case) and the local-only NSIS 2.46 case drives the wizard.
Unicode false
Name "Ciuki NSIS3 Fixture"
OutFile "ciuki-nsis3-fixture.exe"
InstallDir "$PROGRAMFILES\Ciuki NSIS3 Fixture"
RequestExecutionLevel admin
SetCompressor /SOLID lzma
SetDateSave off
ShowInstDetails show
ShowUninstDetails show
AutoCloseWindow true
Page directory
Page instfiles
UninstPage uninstConfirm
UninstPage instfiles

!define UK "Software\Microsoft\Windows\CurrentVersion\Uninstall\CiukiNsis3Fixture"

Section "Fixture"
  SetOutPath "$INSTDIR"
  File "payload.txt"
  File "child.exe"
  WriteUninstaller "$INSTDIR\uninstall.exe"
  CreateDirectory "$SMPROGRAMS\Ciuki NSIS3 Fixture"
  CreateShortCut "$SMPROGRAMS\Ciuki NSIS3 Fixture\Readme.lnk" "$INSTDIR\payload.txt" "" "$INSTDIR\child.exe" 0
  WriteRegStr HKLM "${UK}" "DisplayName" "Ciuki NSIS3 Fixture"
  WriteRegStr HKLM "${UK}" "UninstallString" '"$INSTDIR\uninstall.exe"'
  WriteRegStr HKLM "${UK}" "DisplayVersion" "3.0"
  WriteRegStr HKLM "${UK}" "Publisher" "CiukiOS"
  WriteRegStr HKLM "${UK}" "InstallLocation" "$INSTDIR"
SectionEnd

Section "Uninstall"
  SetOutPath "$TEMP"
  Delete "$SMPROGRAMS\Ciuki NSIS3 Fixture\Readme.lnk"
  RMDir "$SMPROGRAMS\Ciuki NSIS3 Fixture"
  Delete "$INSTDIR\payload.txt"
  Delete "$INSTDIR\child.exe"
  Delete "$INSTDIR\uninstall.exe"
  RMDir "$INSTDIR"
  DeleteRegKey HKLM "${UK}"
SectionEnd
