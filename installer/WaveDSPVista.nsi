Unicode true
RequestExecutionLevel user
ManifestDPIAware true
SetCompressor /SOLID lzma
!include MUI2.nsh
!include LogicLib.nsh
!include FileFunc.nsh
!include nsDialogs.nsh
!include x64.nsh
!include WinVer.nsh
!ifndef PRODUCT_KEY
!define PRODUCT_KEY "WaveDSP.Vista"
!endif
!ifndef PRODUCT_NAME
!define PRODUCT_NAME "WaveDSP Vista"
!endif
!ifndef SHORTCUT_PREFIX
!define SHORTCUT_PREFIX "WaveDSP"
!endif
!define UNINSTALL_KEY "Software\Microsoft\Windows\CurrentVersion\Uninstall\${PRODUCT_KEY}"
Name "${PRODUCT_NAME}"
OutFile "${OUTPUT_FILE}"
InstallDir "$PROGRAMFILES64\wavedsp"
BrandingText "WVista image and video viewer"
!define MUI_ICON "${PAYLOAD}\WVista\wvista.ico"
!define MUI_UNICON "${PAYLOAD}\WVista\wvista.ico"
VIProductVersion "${VERSION}.0"
VIAddVersionKey "ProductName" "${PRODUCT_NAME}"
VIAddVersionKey "FileDescription" "WaveDSP Vista installer"
VIAddVersionKey "FileVersion" "${VERSION}"
VIAddVersionKey "LegalCopyright" "Copyright (c) 2026 Tian Wang"
ShowInstDetails show
ShowUninstDetails show
Var Scope
Var UserDirectory
Var ForcedScope
Var CustomDirectory
Var AllUsersRadio
Var CurrentUserRadio
Var Elevated
Var SkipRuntime
Var RuntimeFound
!define MUI_ABORTWARNING
!define MUI_LICENSEPAGE_TEXT_BOTTOM "WVista source uses MIT. Bundled codecs and image libraries retain their separate licenses in WVista\licenses and third-party notices. The shared .NET Desktop Runtime is installed under its own Microsoft license."
!define MUI_FINISHPAGE_TEXT "WVista is installed. Media decoders are included, and WVista uses the shared .NET ${RUNTIME_LABEL} Desktop Runtime, which setup installs for all users when it is missing.$\r$\n$\r$\nWaveDSP Audio applications, settings and media files are not changed.$\r$\n$\r$\nUse File > Register Open with associations in WVista to opt in to file associations; default apps are never forced."
!insertmacro MUI_PAGE_WELCOME
!insertmacro MUI_PAGE_LICENSE "${PAYLOAD}\WVista\LICENSE"
Page custom ScopePage ScopeLeave
!insertmacro MUI_PAGE_DIRECTORY
!insertmacro MUI_PAGE_INSTFILES
!insertmacro MUI_PAGE_FINISH
!insertmacro MUI_UNPAGE_CONFIRM
!insertmacro MUI_UNPAGE_INSTFILES
!insertmacro MUI_LANGUAGE "English"

Function .onInit
  ${IfNot} ${AtLeastWin10}
    MessageBox MB_OK|MB_ICONSTOP "WVista requires Windows 10 or Windows 11." /SD IDOK
    SetErrorLevel 1633
    Quit
  ${EndIf}
  ${IfNot} ${IsNativeAMD64}
    MessageBox MB_OK|MB_ICONSTOP "This package requires x64 Windows." /SD IDOK
    SetErrorLevel 1633
    Quit
  ${EndIf}
  SetRegView 64
  StrCpy $Scope "AllUsers"
  StrCpy $UserDirectory "$LOCALAPPDATA\Programs\wavedsp"
  StrCpy $ForcedScope "0"
  StrCpy $CustomDirectory "0"
  ${If} $INSTDIR != "$PROGRAMFILES64\wavedsp"
    StrCpy $CustomDirectory "1"
  ${EndIf}
  UserInfo::GetAccountType
  Pop $Elevated
  ${GetParameters} $0
  ClearErrors
  ${GetOptions} $0 "/CURRENTUSER" $1
  ${IfNot} ${Errors}
    StrCpy $Scope "CurrentUser"
    StrCpy $ForcedScope "1"
  ${EndIf}
  ClearErrors
  ${GetOptions} $0 "/ALLUSERS" $1
  ${IfNot} ${Errors}
    StrCpy $Scope "AllUsers"
    StrCpy $ForcedScope "1"
  ${EndIf}
  StrCpy $SkipRuntime "0"
  ClearErrors
  ${GetOptions} $0 "/NORUNTIME" $1
  ${IfNot} ${Errors}
    StrCpy $SkipRuntime "1"
  ${EndIf}
  Call SetScope
  ${If} $ForcedScope == "1"
    Call EnsureElevation
  ${EndIf}
FunctionEnd

Function SetScope
  ${If} $Scope == "AllUsers"
    SetShellVarContext all
    StrCpy $1 "$PROGRAMFILES64\wavedsp"
  ${Else}
    SetShellVarContext current
    StrCpy $1 "$UserDirectory"
  ${EndIf}
  ${If} $CustomDirectory != "1"
    ReadRegStr $0 SHCTX "${UNINSTALL_KEY}" "InstallLocation"
    ${If} $0 == ""
      StrCpy $INSTDIR $1
    ${Else}
      StrCpy $INSTDIR $0
    ${EndIf}
  ${EndIf}
FunctionEnd

Function ScopePage
  ${If} $ForcedScope == "1"
    Abort
  ${EndIf}
  !insertmacro MUI_HEADER_TEXT "Installation scope" "Choose who can use WVista."
  nsDialogs::Create 1018
  Pop $0
  ${NSD_CreateLabel} 0 0 100% 36u "WVista is installed in the WVista subfolder. WaveDSP Audio can share the wavedsp folder. Media decoders are included; the .NET ${RUNTIME_LABEL} Desktop Runtime is installed for all users only if it is missing."
  Pop $0
  ${NSD_CreateRadioButton} 0 48u 100% 22u "All users - $PROGRAMFILES64\wavedsp"
  Pop $AllUsersRadio
  ${NSD_CreateRadioButton} 0 82u 100% 32u "Only me - $UserDirectory"
  Pop $CurrentUserRadio
  ${If} $Scope == "AllUsers"
    ${NSD_Check} $AllUsersRadio
  ${Else}
    ${NSD_Check} $CurrentUserRadio
  ${EndIf}
  nsDialogs::Show
FunctionEnd

Function ScopeLeave
  ${NSD_GetState} $AllUsersRadio $0
  ${If} $0 == ${BST_CHECKED}
    StrCpy $Scope "AllUsers"
  ${Else}
    StrCpy $Scope "CurrentUser"
  ${EndIf}
  Call SetScope
  Call EnsureElevation
FunctionEnd

Function EnsureElevation
  ${If} $Scope == "AllUsers"
  ${AndIf} $Elevated != "Admin"
    IfSilent silent_elevation
    StrCpy $0 "/ALLUSERS"
    ${If} $SkipRuntime == "1"
      StrCpy $0 "$0 /NORUNTIME"
    ${EndIf}
    ${If} $CustomDirectory == "1"
      StrCpy $0 "$0 /D=$INSTDIR"
    ${EndIf}
    ClearErrors
    ExecShell "runas" "$EXEPATH" "$0"
    ${If} ${Errors}
      MessageBox MB_OK|MB_ICONEXCLAMATION "Administrator permission was not granted. Choose Only me or retry."
      Abort
    ${EndIf}
    Quit
    silent_elevation:
    SetErrorLevel 740
    Quit
  ${EndIf}
FunctionEnd

Function .onVerifyInstDir
  ${GetRoot} "$INSTDIR" $0
  GetFullPathName $0 "$0\"
  ${If} $INSTDIR == ""
  ${OrIf} $INSTDIR == "$0"
  ${OrIf} $INSTDIR == "$WINDIR"
  ${OrIf} $INSTDIR == "$PROFILE"
  ${OrIf} $INSTDIR == "$PROGRAMFILES64"
  ${OrIf} $INSTDIR == "$LOCALAPPDATA"
    Abort
  ${EndIf}
FunctionEnd

; The .NET host locates the shared runtime through the 32-bit registry view, then falls back to Program Files.
Function FindDesktopRuntime
  StrCpy $RuntimeFound "0"
  SetRegView 32
  ReadRegStr $5 HKLM "SOFTWARE\dotnet\Setup\InstalledVersions\x64" "InstallLocation"
  SetRegView 64
  ${If} $5 == ""
    StrCpy $5 "$PROGRAMFILES64\dotnet"
  ${EndIf}
  StrCpy $6 $5 1 -1
  ${If} $6 == "\"
    StrCpy $5 $5 -1
  ${EndIf}
  ClearErrors
  FindFirst $6 $7 "$5\shared\Microsoft.WindowsDesktop.App\${RUNTIME_LABEL}.*"
  ${DoWhile} $7 != ""
    ${If} ${FileExists} "$5\shared\Microsoft.WindowsDesktop.App\$7\PresentationFramework.dll"
    ${AndIf} ${FileExists} "$5\shared\Microsoft.NETCore.App\$7\coreclr.dll"
      StrCpy $RuntimeFound "1"
      ${Break}
    ${EndIf}
    FindNext $6 $7
  ${Loop}
  FindClose $6
  ClearErrors
FunctionEnd

Function EnsureDesktopRuntime
  Call FindDesktopRuntime
  ${If} $RuntimeFound == "1"
    DetailPrint "Using the installed .NET ${RUNTIME_LABEL} Desktop Runtime in $5."
    Return
  ${EndIf}
  ${If} $SkipRuntime == "1"
    DetailPrint "The .NET ${RUNTIME_LABEL} Desktop Runtime is not installed machine-wide; skipped by /NORUNTIME."
    Return
  ${EndIf}
  DetailPrint "Installing the .NET ${RUNTIME_VERSION} Desktop Runtime for all users..."
  InitPluginsDir
  SetOutPath "$PLUGINSDIR"
  File "/oname=$PLUGINSDIR\windowsdesktop-runtime-win-x64.exe" "${PAYLOAD}\windowsdesktop-runtime-win-x64.exe"
  StrCpy $0 ""
  ClearErrors
  ${If} $Elevated == "Admin"
    ExecWait '"$PLUGINSDIR\windowsdesktop-runtime-win-x64.exe" /install /quiet /norestart' $0
  ${Else}
    ExecShellWait "runas" "$PLUGINSDIR\windowsdesktop-runtime-win-x64.exe" "/install /quiet /norestart"
  ${EndIf}
  ClearErrors
  Delete "$PLUGINSDIR\windowsdesktop-runtime-win-x64.exe"
  ${If} $0 == "3010"
    SetRebootFlag true
  ${EndIf}
  Call FindDesktopRuntime
  ${If} $RuntimeFound != "1"
    MessageBox MB_OK|MB_ICONSTOP "The .NET ${RUNTIME_LABEL} Desktop Runtime (x64) could not be installed. Install it from https://dotnet.microsoft.com/download/dotnet/${RUNTIME_LABEL} and run setup again." /SD IDOK
    SetErrorLevel 1603
    Abort
  ${EndIf}
  DetailPrint "Installed the .NET ${RUNTIME_LABEL} Desktop Runtime in $5."
FunctionEnd

Section "WVista" MainSection
  Call .onVerifyInstDir
  !include "${PAYLOAD}\check-files.nsh"
  Call EnsureDesktopRuntime
  ClearErrors
  SetOutPath "$INSTDIR"
  WriteUninstaller "$INSTDIR\Uninstall-Vista.exe"
  WriteINIStr "$INSTDIR\install-vista.ini" "WVista" "ProductKey" "${PRODUCT_KEY}"
  WriteINIStr "$INSTDIR\install-vista.ini" "WVista" "Scope" "$Scope"
  !include "${PAYLOAD}\install-files.nsh"
  ${If} ${Errors}
    MessageBox MB_OK|MB_ICONSTOP "Some files could not be installed. Close WVista and retry." /SD IDOK
    SetErrorLevel 1603
    Abort
  ${EndIf}
  CreateDirectory "$SMPROGRAMS\${PRODUCT_NAME}"
  SetOutPath "$INSTDIR\WVista"
  CreateShortcut "$DESKTOP\${SHORTCUT_PREFIX} - WVista.lnk" "$INSTDIR\WVista\wvista.exe" "" "$INSTDIR\WVista\wvista.ico" 0
  !if "${SHORTCUT_PREFIX}" != "${PRODUCT_NAME}"
    Delete "$DESKTOP\${PRODUCT_NAME} - WVista.lnk"
    ClearErrors
  !endif
  CreateShortcut "$SMPROGRAMS\${PRODUCT_NAME}\WVista.lnk" "$INSTDIR\WVista\wvista.exe" "" "$INSTDIR\WVista\wvista.ico" 0
  CreateShortcut "$SMPROGRAMS\${PRODUCT_NAME}\Uninstall Vista.lnk" "$INSTDIR\Uninstall-Vista.exe"
  WriteRegStr SHCTX "${UNINSTALL_KEY}" "DisplayName" "WaveDsp WVista"
  WriteRegStr SHCTX "${UNINSTALL_KEY}" "DisplayVersion" "${VERSION}"
  WriteRegStr SHCTX "${UNINSTALL_KEY}" "Publisher" "Tian Wang"
  WriteRegStr SHCTX "${UNINSTALL_KEY}" "InstallLocation" "$INSTDIR"
  WriteRegStr SHCTX "${UNINSTALL_KEY}" "DisplayIcon" "$INSTDIR\WVista\wvista.ico"
  WriteRegStr SHCTX "${UNINSTALL_KEY}" "UninstallString" '"$INSTDIR\Uninstall-Vista.exe"'
  WriteRegStr SHCTX "${UNINSTALL_KEY}" "QuietUninstallString" '"$INSTDIR\Uninstall-Vista.exe" /S'
  WriteRegDWORD SHCTX "${UNINSTALL_KEY}" "NoModify" 1
  WriteRegDWORD SHCTX "${UNINSTALL_KEY}" "NoRepair" 1
  ${If} ${Errors}
    MessageBox MB_OK|MB_ICONSTOP "Files were installed, but shortcuts or uninstall registration failed. Retry setup." /SD IDOK
    SetErrorLevel 1603
    Abort
  ${EndIf}
SectionEnd

Function un.onInit
  SetRegView 64
  ReadINIStr $0 "$INSTDIR\install-vista.ini" "WVista" "ProductKey"
  ReadINIStr $Scope "$INSTDIR\install-vista.ini" "WVista" "Scope"
  ${If} $0 != "${PRODUCT_KEY}"
    MessageBox MB_OK|MB_ICONSTOP "Installation identity could not be verified. No files were removed." /SD IDOK
    SetErrorLevel 1603
    Quit
  ${EndIf}
  ${If} $Scope == "AllUsers"
    UserInfo::GetAccountType
    Pop $0
    ${If} $0 != "Admin"
      IfSilent un_silent_elevation
      ClearErrors
      ExecShell "runas" "$INSTDIR\Uninstall-Vista.exe"
      ${If} ${Errors}
        MessageBox MB_OK|MB_ICONSTOP "Administrator permission is required to remove this all-users installation."
        SetErrorLevel 740
      ${EndIf}
      Quit
      un_silent_elevation:
      SetErrorLevel 740
      Quit
    ${EndIf}
    SetShellVarContext all
  ${ElseIf} $Scope == "CurrentUser"
    SetShellVarContext current
  ${Else}
    MessageBox MB_OK|MB_ICONSTOP "Installation scope could not be verified. No files were removed." /SD IDOK
    SetErrorLevel 1603
    Quit
  ${EndIf}
FunctionEnd

Section "Uninstall"
  !include "${PAYLOAD}\check-files.nsh"
  !include "${PAYLOAD}\uninstall-files.nsh"
  ReadRegStr $0 SHCTX "${UNINSTALL_KEY}" "InstallLocation"
  ${If} $0 == "$INSTDIR"
    Delete "$DESKTOP\${SHORTCUT_PREFIX} - WVista.lnk"
    Delete "$DESKTOP\${PRODUCT_NAME} - WVista.lnk"
    Delete "$SMPROGRAMS\${PRODUCT_NAME}\WVista.lnk"
    Delete "$SMPROGRAMS\${PRODUCT_NAME}\Uninstall Vista.lnk"
    RMDir "$SMPROGRAMS\${PRODUCT_NAME}"
    ClearErrors
    DeleteRegKey SHCTX "${UNINSTALL_KEY}"
  ${EndIf}
  ReadRegStr $0 HKCU "Software\Classes\Applications\wvista.exe\shell\open\command" ""
  ${If} $0 == '"$INSTDIR\WVista\wvista.exe" "%1"'
    !include "${PAYLOAD}\unregister-files.nsh"
    DeleteRegKey HKCU "Software\Classes\Applications\wvista.exe"
    System::Call 'shell32::SHChangeNotify(i 0x08000000, i 0, p 0, p 0)'
  ${EndIf}
  Delete "$INSTDIR\install-vista.ini"
  Delete "$INSTDIR\Uninstall-Vista.exe"
  RMDir "$INSTDIR"
  ${If} ${Errors}
    DetailPrint "Installation folder retained because it contains other files or access is restricted."
  ${EndIf}
  ClearErrors
SectionEnd
