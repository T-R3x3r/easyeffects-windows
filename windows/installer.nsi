# SPDX-License-Identifier: GPL-3.0-or-later
Unicode true
RequestExecutionLevel user
SetCompressor /SOLID lzma
SetCompressorDictSize 32
!include "MUI2.nsh"

!define APP "Easy Effects"
!define VERSION "8.3.3.1"
!define UNINSTALL "Software\Microsoft\Windows\CurrentVersion\Uninstall\EasyEffectsWindows"
!define RUN "Software\Microsoft\Windows\CurrentVersion\Run"
!define MUI_ICON "..\src\windows\easyeffects.ico"
!define MUI_UNICON "..\src\windows\easyeffects.ico"
!define MUI_ABORTWARNING

Name "Easy Effects for Windows"
OutFile "$%EE_ARTIFACTS%\EasyEffects-Setup-x64.exe"
InstallDir "$LOCALAPPDATA\Programs\Easy Effects"
InstallDirRegKey HKCU "${UNINSTALL}" "InstallLocation"
VIProductVersion "8.3.3.1"
VIAddVersionKey "ProductName" "Easy Effects for Windows"
VIAddVersionKey "FileDescription" "Easy Effects for Windows, unofficial x64 installer"
VIAddVersionKey "FileVersion" "8.3.3.1"
VIAddVersionKey "LegalCopyright" "Easy Effects contributors, GPL v3 or later"

!insertmacro MUI_PAGE_LICENSE "..\LICENSE"
!insertmacro MUI_PAGE_DIRECTORY
!insertmacro MUI_PAGE_INSTFILES
!define MUI_FINISHPAGE_RUN "$INSTDIR\EasyEffects.exe"
!define MUI_FINISHPAGE_RUN_NOTCHECKED
!define MUI_FINISHPAGE_LINK "Windows audio setup and source code"
!define MUI_FINISHPAGE_LINK_LOCATION "https://github.com/T-R3x3r/easyeffects-windows/tree/master/windows"
!insertmacro MUI_PAGE_FINISH
!insertmacro MUI_UNPAGE_CONFIRM
!insertmacro MUI_UNPAGE_INSTFILES
!insertmacro MUI_LANGUAGE "English"

Section "Easy Effects"
    SetShellVarContext current
    SetOutPath "$INSTDIR"
    File /r "$%EE_APP_DIR%\*"
    WriteUninstaller "$INSTDIR\Uninstall.exe"
    CreateShortcut "$SMPROGRAMS\Easy Effects.lnk" "$INSTDIR\EasyEffects.exe"
    WriteRegStr HKCU "${UNINSTALL}" "DisplayName" "Easy Effects for Windows (unofficial)"
    WriteRegStr HKCU "${UNINSTALL}" "Publisher" "Easy Effects Windows fork"
    WriteRegStr HKCU "${UNINSTALL}" "DisplayVersion" "8.3.3.1"
    WriteRegStr HKCU "${UNINSTALL}" "DisplayIcon" "$INSTDIR\EasyEffects.exe"
    WriteRegStr HKCU "${UNINSTALL}" "InstallLocation" "$INSTDIR"
    WriteRegStr HKCU "${UNINSTALL}" "UninstallString" '"$INSTDIR\Uninstall.exe"'
    WriteRegStr HKCU "${UNINSTALL}" "URLInfoAbout" "https://github.com/T-R3x3r/easyeffects-windows"
    WriteRegDWORD HKCU "${UNINSTALL}" "NoModify" 1
    WriteRegDWORD HKCU "${UNINSTALL}" "NoRepair" 1
SectionEnd

Section "Uninstall"
    SetShellVarContext current
    ReadRegStr $0 HKCU "${RUN}" "EasyEffects"
    StrCmp $0 '"$INSTDIR\EasyEffects.exe" --hide-window' removeRun
    StrCmp $0 '"$INSTDIR\EasyEffects.exe" --hide-window --service-mode' removeRun keepRun
    removeRun:
        DeleteRegValue HKCU "${RUN}" "EasyEffects"
    keepRun:
    Delete "$SMPROGRAMS\Easy Effects.lnk"
    DeleteRegKey HKCU "${UNINSTALL}"
    # Only remove files we shipped. Preserve settings, presets and user files.
    !include "..\build\uninstall-files.nsh"
    Delete "$INSTDIR\Uninstall.exe"
    RMDir "$INSTDIR"
SectionEnd
