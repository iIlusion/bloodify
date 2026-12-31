; The installer for Windows, made by app\bloodify\release.ps1 with NSIS 3. For one person, without an administrator.
; `/S` installs without a question. Its uninstaller has 0.1 MB; Inno Setup's, which came before it, had more than 4.
!ifndef VERSION
  !error "Say which version: /DVERSION=0.0.0"
!endif
Unicode true
SetCompressor /SOLID lzma
; The app is just over 5 MiB. A 4 MiB dictionary keeps the long matches
; in the executable and halves the installer's default dictionary.
SetCompressorDictSize 4
!include MUI2.nsh
!include LogicLib.nsh
!include Sections.nsh
!include WinVer.nsh
!include x64.nsh
!include FileFunc.nsh

!define MUTEX "Local\com.awesamarth.bloodify"
!define UNINSTALL "Software\Microsoft\Windows\CurrentVersion\Uninstall\Bloodify"
!define INNO "Software\Microsoft\Windows\CurrentVersion\Uninstall\{6B0B6E0B-6C0F-4E57-9C61-9D4C1B1B51F7}_is1"

Name "Bloodify"
OutFile "..\..\..\out\release\Bloodify-${VERSION}-windows-x86_64-setup.exe"
RequestExecutionLevel user
ManifestDPIAware true
InstallDir "$LOCALAPPDATA\Programs\Bloodify"
BrandingText "Bloodify ${VERSION}"
VIProductVersion "${VERSION}.0"
VIAddVersionKey ProductName "Bloodify"
VIAddVersionKey ProductVersion "${VERSION}"
VIAddVersionKey FileVersion "${VERSION}"
VIAddVersionKey FileDescription "Bloodify Setup"
VIAddVersionKey LegalCopyright "MIT"

!define MUI_ICON icon.ico
!define MUI_UNICON icon.ico
!define MUI_ABORTWARNING
!define MUI_COMPONENTSPAGE_NODESC
!insertmacro MUI_PAGE_COMPONENTS
!insertmacro MUI_PAGE_DIRECTORY
!insertmacro MUI_PAGE_INSTFILES
!define MUI_FINISHPAGE_RUN "$INSTDIR\Bloodify.exe"
!define MUI_FINISHPAGE_SHOWREADME
!define MUI_FINISHPAGE_SHOWREADME_TEXT "$(Choose)"
!define MUI_FINISHPAGE_SHOWREADME_FUNCTION choose
!define MUI_PAGE_CUSTOMFUNCTION_SHOW finish
!insertmacro MUI_PAGE_FINISH
!insertmacro MUI_UNPAGE_CONFIRM
!insertmacro MUI_UNPAGE_INSTFILES
!insertmacro MUI_LANGUAGE English
!insertmacro MUI_LANGUAGE PortugueseBR

LangString Links ${LANG_ENGLISH} "Open Spotify's links with Bloodify"
LangString Links ${LANG_PORTUGUESEBR} "Abrir links do Spotify com o Bloodify"
LangString Desktop ${LANG_ENGLISH} "Icon on the desktop"
LangString Desktop ${LANG_PORTUGUESEBR} "Ícone na área de trabalho"
LangString Choose ${LANG_ENGLISH} "Choose Bloodify for Spotify's links in Windows now"
LangString Choose ${LANG_PORTUGUESEBR} "Escolher agora o Bloodify para os links do Spotify no Windows"
LangString Runs ${LANG_ENGLISH} "Bloodify is running. Close it, then go on."
LangString Runs ${LANG_PORTUGUESEBR} "O Bloodify está aberto. Feche-o e continue."
LangString Old ${LANG_ENGLISH} "Bloodify needs Windows 11, 64-bit."
LangString Old ${LANG_PORTUGUESEBR} "O Bloodify precisa do Windows 11 de 64 bits."

; Its files are in use while it runs. Without a window to ask in, it ends with an error.
!macro CLOSED
  ${Do}
    System::Call 'kernel32::OpenMutexW(i 0x100000, i 0, w "${MUTEX}") p .r0'
    ${If} $0 P= 0
      ${ExitDo}
    ${EndIf}
    System::Call 'kernel32::CloseHandle(p r0)'
    MessageBox MB_RETRYCANCEL|MB_ICONEXCLAMATION "$(Runs)" /SD IDCANCEL IDRETRY +3
    SetErrorLevel 2
    Quit
  ${Loop}
!macroend

Section "Bloodify"
  SectionIn RO
  !insertmacro CLOSED
  SetOutPath "$INSTDIR"
  File /r "..\..\..\out\Bloodify\*"
  ; What installers before 0.3.3 left. Their uninstaller must not run: it would take away the choice for Spotify's links.
  Delete "$INSTDIR\icon.ico"
  ; This package uses a single variable face for these four weights.
  Delete "$INSTDIR\fonts\geist-title.ttf"
  Delete "$INSTDIR\fonts\geist-regular.ttf"
  Delete "$INSTDIR\fonts\geist-medium.ttf"
  Delete "$INSTDIR\fonts\geist-half.ttf"
  Delete "$INSTDIR\fonts\geist-bold.ttf"
  ReadRegStr $0 HKCU "${INNO}" "InstallLocation"
  ${If} $0 != ""
    Delete "$0\unins000.exe"
    Delete "$0\unins000.dat"
    DeleteRegKey HKCU "${INNO}"
  ${EndIf}
  CreateShortcut "$SMPROGRAMS\Bloodify.lnk" "$INSTDIR\Bloodify.exe"
  WriteUninstaller "$INSTDIR\uninstall.exe"
  WriteRegStr HKCU "${UNINSTALL}" "DisplayName" "Bloodify"
  WriteRegStr HKCU "${UNINSTALL}" "DisplayVersion" "${VERSION}"
  WriteRegStr HKCU "${UNINSTALL}" "DisplayIcon" "$INSTDIR\Bloodify.exe"
  WriteRegStr HKCU "${UNINSTALL}" "Publisher" "iIlusion"
  WriteRegStr HKCU "${UNINSTALL}" "URLInfoAbout" "https://github.com/iIlusion/bloodify"
  WriteRegStr HKCU "${UNINSTALL}" "InstallLocation" "$INSTDIR"
  WriteRegStr HKCU "${UNINSTALL}" "UninstallString" '"$INSTDIR\uninstall.exe"'
  WriteRegStr HKCU "${UNINSTALL}" "QuietUninstallString" '"$INSTDIR\uninstall.exe" /S'
  WriteRegDWORD HKCU "${UNINSTALL}" "NoModify" 1
  WriteRegDWORD HKCU "${UNINSTALL}" "NoRepair" 1
  ${GetSize} "$INSTDIR" "/S=0K" $0 $1 $2
  WriteRegDWORD HKCU "${UNINSTALL}" "EstimatedSize" $0
SectionEnd

; The same as `bl_links` in bloodify.c, which the button in the settings calls. No program may choose itself for a kind of
; link: this only names Bloodify to Windows as one that can open them.
Section "$(Links)" LINKS
  WriteRegStr HKCU "Software\Classes\Bloodify.Link" "" "Bloodify"
  WriteRegStr HKCU "Software\Classes\Bloodify.Link" "URL Protocol" ""
  WriteRegStr HKCU "Software\Classes\Bloodify.Link\DefaultIcon" "" '"$INSTDIR\Bloodify.exe",0'
  WriteRegStr HKCU "Software\Classes\Bloodify.Link\shell\open\command" "" '"$INSTDIR\Bloodify.exe" "%1"'
  WriteRegStr HKCU "Software\Bloodify\Capabilities" "ApplicationName" "Bloodify"
  WriteRegStr HKCU "Software\Bloodify\Capabilities" "ApplicationDescription" "Plays your Spotify library and the songs on your PC"
  WriteRegStr HKCU "Software\Bloodify\Capabilities" "ApplicationIcon" '"$INSTDIR\Bloodify.exe",0'
  WriteRegStr HKCU "Software\Bloodify\Capabilities\UrlAssociations" "spotify" "Bloodify.Link"
  WriteRegStr HKCU "Software\RegisteredApplications" "Bloodify" "Software\Bloodify\Capabilities"
  ${RefreshShellIcons}
SectionEnd

Section /o "$(Desktop)" DESKTOP
  CreateShortcut "$DESKTOP\Bloodify.lnk" "$INSTDIR\Bloodify.exe"
SectionEnd

Function .onInit
  ${IfNot} ${RunningX64}
  ${OrIfNot} ${AtLeastBuild} 22000
    MessageBox MB_OK|MB_ICONSTOP "$(Old)" /SD IDOK
    SetErrorLevel 2
    Quit
  ${EndIf}
  !insertmacro CLOSED
  ; Over an earlier one: to the same place, with what was chosen then. /D=... goes before that.
  ReadRegStr $1 HKCU "${UNINSTALL}" "InstallLocation"
  ${If} $1 == ""
    ReadRegStr $1 HKCU "${INNO}" "InstallLocation"
  ${EndIf}
  ${If} $1 != ""
    StrCpy $2 $1 1 -1
    ${If} $2 == "\"
      StrCpy $1 $1 -1
    ${EndIf}
    ${If} $INSTDIR == "$LOCALAPPDATA\Programs\Bloodify"
      StrCpy $INSTDIR $1
    ${EndIf}
    ReadRegStr $2 HKCU "Software\Classes\Bloodify.Link" ""
    ${If} $2 == ""
      !insertmacro UnselectSection ${LINKS}
    ${EndIf}
    ${If} ${FileExists} "$DESKTOP\Bloodify.lnk"
      !insertmacro SelectSection ${DESKTOP}
    ${EndIf}
  ${EndIf}
FunctionEnd

Function choose
  ExecShell "open" "ms-settings:defaultapps?registeredAppUser=Bloodify"
FunctionEnd
; There is nothing to choose without the links.
Function finish
  ${IfNot} ${SectionIsSelected} ${LINKS}
    SendMessage $mui.FinishPage.ShowReadme ${BM_SETCHECK} ${BST_UNCHECKED} 0
    ShowWindow $mui.FinishPage.ShowReadme ${SW_HIDE}
  ${EndIf}
FunctionEnd

Function un.onInit
  !insertmacro CLOSED
FunctionEnd
Section Uninstall
  ; One by one, and no folder that holds anything else: the person may have chosen one with other things in it.
  Delete "$INSTDIR\Bloodify.exe"
  Delete "$INSTDIR\NOTICES.txt"
  Delete "$INSTDIR\fonts\geist-variable.ttf"
  Delete "$INSTDIR\fonts\serif-title.ttf"
  Delete "$INSTDIR\fonts\Geist-OFL.txt"
  Delete "$INSTDIR\fonts\InstrumentSerif-OFL.txt"
  RMDir "$INSTDIR\fonts"
  Delete "$INSTDIR\uninstall.exe"
  RMDir "$INSTDIR"
  Delete "$SMPROGRAMS\Bloodify.lnk"
  Delete "$DESKTOP\Bloodify.lnk"
  ; Whoever wrote them, they go with the program.
  DeleteRegKey HKCU "Software\Classes\Bloodify.Link"
  DeleteRegKey HKCU "Software\Bloodify"
  DeleteRegValue HKCU "Software\RegisteredApplications" "Bloodify"
  DeleteRegKey HKCU "${UNINSTALL}"
  ${RefreshShellIcons}
SectionEnd
