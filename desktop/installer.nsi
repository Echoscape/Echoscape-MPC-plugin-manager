Unicode true
!include "MUI2.nsh"
Name "ECHOSCAPE Plugin Store"
OutFile "dist/EchoscapePluginStore-Setup-1.1.0.exe"
InstallDir "$LOCALAPPDATA\Programs\ECHOSCAPE Plugin Store"
InstallDirRegKey HKCU "Software\ECHOSCAPE\ECHOSCAPE Plugin Store" "InstallDir"
RequestExecutionLevel user
SetCompressor /SOLID lzma
!define MUI_ICON "build/icon.ico"
!define MUI_UNICON "build/icon.ico"
!define MUI_FINISHPAGE_RUN "$INSTDIR\ECHOSCAPE Plugin Store.exe"
!define MUI_FINISHPAGE_RUN_TEXT "Open ECHOSCAPE Plugin Store"
!insertmacro MUI_PAGE_WELCOME
!insertmacro MUI_PAGE_DIRECTORY
!insertmacro MUI_PAGE_INSTFILES
!insertmacro MUI_PAGE_FINISH
!insertmacro MUI_UNPAGE_CONFIRM
!insertmacro MUI_UNPAGE_INSTFILES
!insertmacro MUI_LANGUAGE "English"
VIProductVersion "1.1.0.0"
VIAddVersionKey "ProductName" "ECHOSCAPE Plugin Store"
VIAddVersionKey "CompanyName" "ECHOSCAPE"
VIAddVersionKey "FileDescription" "ECHOSCAPE Plugin Store installer"
VIAddVersionKey "FileVersion" "1.1.0"
VIAddVersionKey "LegalCopyright" "ECHOSCAPE"

Section "Install"
  SetOutPath "$INSTDIR"
  File /r "dist/win-unpacked/*"
  File "build/icon.ico"
  WriteUninstaller "$INSTDIR\Uninstall ECHOSCAPE Plugin Store.exe"
  CreateDirectory "$SMPROGRAMS\ECHOSCAPE"
  CreateShortCut "$SMPROGRAMS\ECHOSCAPE\ECHOSCAPE Plugin Store.lnk" "$INSTDIR\ECHOSCAPE Plugin Store.exe" "" "$INSTDIR\icon.ico"
  CreateShortCut "$DESKTOP\ECHOSCAPE Plugin Store.lnk" "$INSTDIR\ECHOSCAPE Plugin Store.exe" "" "$INSTDIR\icon.ico"
  WriteRegStr HKCU "Software\ECHOSCAPE\ECHOSCAPE Plugin Store" "InstallDir" "$INSTDIR"
  WriteRegStr HKCU "Software\Microsoft\Windows\CurrentVersion\Uninstall\EchoscapePluginStore" "DisplayName" "ECHOSCAPE Plugin Store"
  WriteRegStr HKCU "Software\Microsoft\Windows\CurrentVersion\Uninstall\EchoscapePluginStore" "Publisher" "ECHOSCAPE"
  WriteRegStr HKCU "Software\Microsoft\Windows\CurrentVersion\Uninstall\EchoscapePluginStore" "DisplayVersion" "1.1.0"
  WriteRegStr HKCU "Software\Microsoft\Windows\CurrentVersion\Uninstall\EchoscapePluginStore" "DisplayIcon" "$INSTDIR\icon.ico"
  WriteRegStr HKCU "Software\Microsoft\Windows\CurrentVersion\Uninstall\EchoscapePluginStore" "UninstallString" '"$INSTDIR\Uninstall ECHOSCAPE Plugin Store.exe"'
  WriteRegDWORD HKCU "Software\Microsoft\Windows\CurrentVersion\Uninstall\EchoscapePluginStore" "NoModify" 1
  WriteRegDWORD HKCU "Software\Microsoft\Windows\CurrentVersion\Uninstall\EchoscapePluginStore" "NoRepair" 1
SectionEnd

Section "Uninstall"
  Delete "$SMPROGRAMS\ECHOSCAPE\ECHOSCAPE Plugin Store.lnk"
  RMDir "$SMPROGRAMS\ECHOSCAPE"
  Delete "$DESKTOP\ECHOSCAPE Plugin Store.lnk"
  RMDir /r "$INSTDIR"
  DeleteRegKey HKCU "Software\Microsoft\Windows\CurrentVersion\Uninstall\EchoscapePluginStore"
  DeleteRegKey HKCU "Software\ECHOSCAPE\ECHOSCAPE Plugin Store"
SectionEnd
