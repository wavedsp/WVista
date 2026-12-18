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
!ifndef ARCH
!define ARCH "x64"
!endif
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
BrandingText "WVista, WinIPV and WinVMP"
!define MUI_ICON "${PAYLOAD}\WVista\wvista.ico"
!define MUI_UNICON "${PAYLOAD}\WVista\wvista.ico"
VIProductVersion "${VERSION}.0"
VIAddVersionKey "ProductName" "${PRODUCT_NAME}"
VIAddVersionKey "FileDescription" "WaveDSP Vista installer (${ARCH})"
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
!define MUI_ABORTWARNING
!define MUI_LICENSEPAGE_TEXT_BOTTOM "WVista source uses MIT. Bundled codecs and image libraries retain their separate licenses in WVista\licenses and third-party notices."
!define MUI_FINISHPAGE_TEXT "WVista (images and videos), WinIPV (Image and Photo Viewer) and WinVMP (Movie and Video Player) are installed. Media decoders are included; they are native applications and need no separate runtime.$\r$\n$\r$\nWaveDSP Audio applications, settings and media files are not changed.$\r$\n$\r$\nUse File > Register Open with associations in each application to opt in to file associations; default apps are never forced."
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
!if "${ARCH}" == "ARM64"
  ${IfNot} ${IsNativeARM64}
    MessageBox MB_OK|MB_ICONSTOP "This package is for Windows on ARM (ARM64). Use the x64 package on x64 Windows." /SD IDOK
    SetErrorLevel 1633
    Quit
  ${EndIf}
!else
  ${IfNot} ${IsNativeAMD64}
    MessageBox MB_OK|MB_ICONSTOP "This package requires x64 Windows. Use the ARM64 package on Windows on ARM." /SD IDOK
    SetErrorLevel 1633
    Quit
  ${EndIf}
!endif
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
  !insertmacro MUI_HEADER_TEXT "Installation scope" "Choose who can use WVista, WinIPV and WinVMP."
  nsDialogs::Create 1018
  Pop $0
  ${NSD_CreateLabel} 0 0 100% 36u "WVista, WinIPV and WinVMP are installed together in the WVista subfolder. WaveDSP Audio can share the wavedsp folder. Media decoders are included; no separate runtime is needed."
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

; WVista 1.x was a .NET application. Its framework-dependent files are not
; part of the 2.x file list, so neither the new setup nor the new uninstaller
; would ever remove them; an upgrade deletes them here instead.
!macro RemoveLegacyFile NAME
  ${If} ${FileExists} "$INSTDIR\WVista\${NAME}"
    ClearErrors
    Delete "$INSTDIR\WVista\${NAME}"
    ${If} ${Errors}
      DetailPrint "Could not remove the WVista 1.x file $INSTDIR\WVista\${NAME}"
    ${EndIf}
  ${EndIf}
!macroend

Function RemoveLegacyFiles
  !insertmacro RemoveLegacyFile "wvista.dll"
  !insertmacro RemoveLegacyFile "wvista.deps.json"
  !insertmacro RemoveLegacyFile "wvista.runtimeconfig.json"
  !insertmacro RemoveLegacyFile "Magick.NET-Q16-HDRI-x64.dll"
  !insertmacro RemoveLegacyFile "Magick.NET.Core.dll"
  !insertmacro RemoveLegacyFile "Magick.Native-Q16-HDRI-x64.dll"
  !insertmacro RemoveLegacyFile "licenses\Magick.NET-COPYRIGHT.txt"
  !insertmacro RemoveLegacyFile "licenses\Magick.NET-NOTICE.txt"
  ClearErrors
FunctionEnd

; Gives a shortcut the AppUserModelID its application sets at start-up, so
; the three applications (one folder, one icon) pin and group separately.
; Stack: shortcut path, then the ID. Failures only cost taskbar grouping.
Function SetShortcutAppId
  Exch $0
  Exch
  Exch $1
  Push $2
  Push $3
  Push $4
  Push $5
  Push $6
  Push $7
  System::Call 'ole32::CoCreateInstance(g "{00021401-0000-0000-C000-000000000046}", p 0, i 1, g "{000214F9-0000-0000-C000-000000000046}", *p .r2) i .r7'
  ${If} $7 = 0
    System::Call '$2->0(g "{0000010b-0000-0000-C000-000000000046}", *p .r3) i .r7'
    ${If} $7 = 0
      System::Call '$3->5(w r0, i 2) i .r7'
      ${If} $7 = 0
        System::Call '$2->0(g "{886D8EEB-8CF2-4446-8D02-CDBA1DBDCF99}", *p .r4) i .r7'
        ${If} $7 = 0
          ; PROPERTYKEY PKEY_AppUserModel_ID and a VT_LPWSTR (31) PROPVARIANT.
          System::Call '*(g "{9F4C2855-9F79-4B39-A8D0-E1D42DE1D5F3}", i 5) p .r5'
          System::Call '*(&w260 r1) p .r6'
          System::Call '*(&i2 31, &i2 0, &i2 0, &i2 0, p r6, p 0) p .r1'
          System::Call '$4->6(p r5, p r1) i .r7'
          ${If} $7 = 0
            System::Call '$4->7() i .r7'
          ${EndIf}
          ${If} $7 = 0
            System::Call '$3->6(p 0, i 1) i .r7'
          ${EndIf}
          ${If} $7 <> 0
            DetailPrint "Taskbar identity not set on $0"
          ${EndIf}
          System::Free $1
          System::Free $6
          System::Free $5
          System::Call '$4->2()'
        ${EndIf}
      ${EndIf}
      System::Call '$3->2()'
    ${EndIf}
    System::Call '$2->2()'
  ${EndIf}
  Pop $7
  Pop $6
  Pop $5
  Pop $4
  Pop $3
  Pop $2
  Pop $1
  Pop $0
FunctionEnd

!macro AppShortcut LINK EXE APPID ICON
  CreateShortcut "${LINK}" "$INSTDIR\WVista\${EXE}" "" "$INSTDIR\WVista\${ICON}" 0
  Push "${APPID}"
  Push "${LINK}"
  Call SetShortcutAppId
!macroend

Section "WVista" MainSection
  Call .onVerifyInstDir
  !include "${PAYLOAD}\check-files.nsh"
  Call RemoveLegacyFiles
  ClearErrors
  SetOutPath "$INSTDIR"
  WriteUninstaller "$INSTDIR\Uninstall-Vista.exe"
  WriteINIStr "$INSTDIR\install-vista.ini" "WVista" "ProductKey" "${PRODUCT_KEY}"
  WriteINIStr "$INSTDIR\install-vista.ini" "WVista" "Scope" "$Scope"
  !include "${PAYLOAD}\install-files.nsh"
  ${If} ${Errors}
    MessageBox MB_OK|MB_ICONSTOP "Some files could not be installed. Close WVista, WinIPV and WinVMP and retry." /SD IDOK
    SetErrorLevel 1603
    Abort
  ${EndIf}
  CreateDirectory "$SMPROGRAMS\${PRODUCT_NAME}"
  SetOutPath "$INSTDIR\WVista"
  !insertmacro AppShortcut "$DESKTOP\${SHORTCUT_PREFIX} - WinIPV.lnk" "winipv.exe" "WaveDSP.WinIPV" "wvista.ico"
  !insertmacro AppShortcut "$DESKTOP\${SHORTCUT_PREFIX} - WinVMP.lnk" "winvmp.exe" "WaveDSP.WinVMP" "winvmp.ico"
  ; WVista keeps only its Start menu shortcut; earlier versions also put it on the desktop.
  Delete "$DESKTOP\${SHORTCUT_PREFIX} - WVista.lnk"
  !if "${SHORTCUT_PREFIX}" != "${PRODUCT_NAME}"
    Delete "$DESKTOP\${PRODUCT_NAME} - WVista.lnk"
  !endif
  ClearErrors
  !insertmacro AppShortcut "$SMPROGRAMS\${PRODUCT_NAME}\WVista.lnk" "wvista.exe" "WaveDSP.WVista" "wvista.ico"
  !insertmacro AppShortcut "$SMPROGRAMS\${PRODUCT_NAME}\WinIPV.lnk" "winipv.exe" "WaveDSP.WinIPV" "wvista.ico"
  !insertmacro AppShortcut "$SMPROGRAMS\${PRODUCT_NAME}\WinVMP.lnk" "winvmp.exe" "WaveDSP.WinVMP" "winvmp.ico"
  CreateShortcut "$SMPROGRAMS\${PRODUCT_NAME}\Uninstall Vista.lnk" "$INSTDIR\Uninstall-Vista.exe"
  WriteRegStr SHCTX "${UNINSTALL_KEY}" "DisplayName" "WaveDSP WVista (WinIPV and WinVMP)"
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
    Delete "$DESKTOP\${SHORTCUT_PREFIX} - WinIPV.lnk"
    Delete "$DESKTOP\${SHORTCUT_PREFIX} - WinVMP.lnk"
    Delete "$DESKTOP\${SHORTCUT_PREFIX} - WVista.lnk"
    Delete "$DESKTOP\${PRODUCT_NAME} - WVista.lnk"
    Delete "$SMPROGRAMS\${PRODUCT_NAME}\WVista.lnk"
    Delete "$SMPROGRAMS\${PRODUCT_NAME}\WinIPV.lnk"
    Delete "$SMPROGRAMS\${PRODUCT_NAME}\WinVMP.lnk"
    Delete "$SMPROGRAMS\${PRODUCT_NAME}\Uninstall Vista.lnk"
    RMDir "$SMPROGRAMS\${PRODUCT_NAME}"
    ClearErrors
    DeleteRegKey SHCTX "${UNINSTALL_KEY}"
  ${EndIf}
  ; Each application's Open with registration is removed only when it
  ; points into this installation (generated by build-installer.ps1).
  !include "${PAYLOAD}\unregister-files.nsh"
  System::Call 'shell32::SHChangeNotify(i 0x08000000, i 0, p 0, p 0)'
  Delete "$INSTDIR\install-vista.ini"
  Delete "$INSTDIR\Uninstall-Vista.exe"
  RMDir "$INSTDIR"
  ${If} ${Errors}
    DetailPrint "Installation folder retained because it contains other files or access is restricted."
  ${EndIf}
  ClearErrors
SectionEnd
