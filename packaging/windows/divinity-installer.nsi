Unicode true
RequestExecutionLevel user
SetCompressor /SOLID lzma
!include "MUI2.nsh"
!ifndef VERSION
!define VERSION "5.0.1"
!endif
!ifndef STAGE
!error "STAGE is required"
!endif
!ifndef OUTPUT
!error "OUTPUT is required"
!endif
Name "Divinity Native Port (${VERSION})"
OutFile "${OUTPUT}"
InstallDir "$LOCALAPPDATA\Programs\DivinityPort"
InstallDirRegKey HKCU "Software\DivinityPort" "InstallDir"
!define MUI_FINISHPAGE_RUN "$INSTDIR\bin\divinity-setup-gui.exe"
!define MUI_FINISHPAGE_RUN_TEXT "Launch Divinity Setup Wizard now (recommended)"
!define MUI_FINISHPAGE_SHOWREADME "$INSTDIR\SETUP-WINDOWS.txt"
!insertmacro MUI_PAGE_WELCOME
!insertmacro MUI_PAGE_LICENSE "${STAGE}\LICENSE"
!insertmacro MUI_PAGE_DIRECTORY
!insertmacro MUI_PAGE_INSTFILES
!insertmacro MUI_PAGE_FINISH
!insertmacro MUI_UNPAGE_CONFIRM
!insertmacro MUI_UNPAGE_INSTFILES
!insertmacro MUI_LANGUAGE "English"
Section "Install"
  SetShellVarContext current
  SetOutPath "$INSTDIR\bin"
  File "${STAGE}\bin\*.*"
  SetOutPath "$INSTDIR\manifests"
  File "${STAGE}\manifests\*.*"
  SetOutPath "$INSTDIR"
  File "${STAGE}\Play.bat"
  File "${STAGE}\Setup.bat"
  File "${STAGE}\SETUP-WINDOWS.txt"
  File "${STAGE}\LICENSE"
  File "${STAGE}\README.md"
  File "${STAGE}\LEGAL.md"
  File "${STAGE}\CLEAN_ROOM.md"
  WriteUninstaller "$INSTDIR\Uninstall.exe"
  CreateDirectory "$SMPROGRAMS\Divinity Native Port"
  CreateShortcut "$SMPROGRAMS\Divinity Native Port\Divinity Native Port Setup & Settings.lnk" "$INSTDIR\bin\divinity-setup-gui.exe" "--settings"
  CreateShortcut "$SMPROGRAMS\Divinity Native Port\Uninstall.lnk" "$INSTDIR\Uninstall.exe"
  CreateShortcut "$DESKTOP\Divinity Setup Wizard.lnk" "$INSTDIR\bin\divinity-setup-gui.exe"
  WriteRegStr HKCU "Software\DivinityPort" "InstallDir" "$INSTDIR"
  WriteRegStr HKCU "Software\Microsoft\Windows\CurrentVersion\Uninstall\DivinityPort" "DisplayName" "Divinity Native Port"
  WriteRegStr HKCU "Software\Microsoft\Windows\CurrentVersion\Uninstall\DivinityPort" "DisplayVersion" "${VERSION}"
  WriteRegStr HKCU "Software\Microsoft\Windows\CurrentVersion\Uninstall\DivinityPort" "InstallLocation" "$INSTDIR"
  WriteRegStr HKCU "Software\Microsoft\Windows\CurrentVersion\Uninstall\DivinityPort" "UninstallString" '"$INSTDIR\Uninstall.exe"'
  WriteRegStr HKCU "Software\Microsoft\Windows\CurrentVersion\Uninstall\DivinityPort" "Publisher" "Good Old Games Dev"
  WriteRegDWORD HKCU "Software\Microsoft\Windows\CurrentVersion\Uninstall\DivinityPort" "NoModify" 1
  WriteRegDWORD HKCU "Software\Microsoft\Windows\CurrentVersion\Uninstall\DivinityPort" "NoRepair" 1
SectionEnd
Section "Uninstall"
  SetShellVarContext current
  Delete "$DESKTOP\Divinity Setup Wizard.lnk"
  Delete "$DESKTOP\Divinity Native Port.lnk"
  Delete "$DESKTOP\Divinity Native Port Setup & Settings.lnk"
  RMDir /r "$SMPROGRAMS\Divinity Native Port"
  RMDir /r "$INSTDIR\bin"
  RMDir /r "$INSTDIR\manifests"
  RMDir "$INSTDIR\saves"
  Delete "$INSTDIR\Play.bat"
  Delete "$INSTDIR\Setup.bat"
  Delete "$INSTDIR\SETUP-WINDOWS.txt"
  Delete "$INSTDIR\LICENSE"
  Delete "$INSTDIR\README.md"
  Delete "$INSTDIR\LEGAL.md"
  Delete "$INSTDIR\CLEAN_ROOM.md"
  Delete "$INSTDIR\Play Divinity Native Port.bat"
  Delete "$INSTDIR\Divinity Native Port Setup.bat"
  Delete "$INSTDIR\divinity-settings.ini"
  Delete "$INSTDIR\.gogsetup-launcher.ini"
  Delete "$INSTDIR\Uninstall.exe"
  RMDir "$INSTDIR"
  DeleteRegKey HKCU "Software\Microsoft\Windows\CurrentVersion\Uninstall\DivinityPort"
  DeleteRegKey HKCU "Software\DivinityPort"
SectionEnd
