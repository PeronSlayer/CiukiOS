; Authored Modern UI 2 wizard (fx-inst-engines); compiled only by config/nsis.json's NSIS 2.51.
; Same page structure as the NSIS 2.x installers of the period: nsDialogs Welcome and Finish pages, the
; install thread of Page instfiles, and a Finish page whose first control is a check box.
!include "MUI2.nsh"
Name "Ciuki GUI Fixture"
OutFile "ciuki-gui-fixture.exe"
InstallDir "$PROGRAMFILES\Ciuki GUI Fixture"
RequestExecutionLevel user
SetCompressor zlib
SetDateSave off
!define MUI_FINISHPAGE_SHOWREADME "$INSTDIR\second.txt"
!define MUI_FINISHPAGE_SHOWREADME_NOTCHECKED
!insertmacro MUI_PAGE_WELCOME
!insertmacro MUI_PAGE_DIRECTORY
!insertmacro MUI_PAGE_INSTFILES
!insertmacro MUI_PAGE_FINISH
!insertmacro MUI_UNPAGE_CONFIRM
!insertmacro MUI_UNPAGE_INSTFILES
!insertmacro MUI_LANGUAGE "English"
Section "Install"
  SetOutPath "$INSTDIR"
  File "payload.txt"
  File /oname=second.txt "payload.txt"
  WriteUninstaller "$INSTDIR\uninst.exe"
  WriteRegStr HKLM "Software\Microsoft\Windows\CurrentVersion\Uninstall\CiukiGuiFixture" "DisplayName" "Ciuki GUI Fixture"
  WriteRegStr HKLM "Software\Microsoft\Windows\CurrentVersion\Uninstall\CiukiGuiFixture" "UninstallString" "$INSTDIR\uninst.exe"
SectionEnd
Section "Uninstall"
  Delete "$INSTDIR\payload.txt"
  Delete "$INSTDIR\second.txt"
  Delete "$INSTDIR\uninst.exe"
  RMDir "$INSTDIR"
  DeleteRegKey HKLM "Software\Microsoft\Windows\CurrentVersion\Uninstall\CiukiGuiFixture"
SectionEnd
