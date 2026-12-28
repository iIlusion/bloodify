; The installer for Windows, made by app\bloodify\release.ps1 with Inno Setup 6. For one person, without an administrator.
#ifndef Version
  #error Say which version: /DVersion=0.0.0
#endif
[Setup]
AppId={{6B0B6E0B-6C0F-4E57-9C61-9D4C1B1B51F7}
AppName=Bloodify
AppVersion={#Version}
AppPublisherURL=https://github.com/awesamarth/bloodify
DefaultDirName={localappdata}\Programs\Bloodify
DisableProgramGroupPage=yes
PrivilegesRequired=lowest
ArchitecturesAllowed=x64compatible
ArchitecturesInstallIn64BitMode=x64compatible
MinVersion=10.0.22000
; It must not run meanwhile: its files are in use then.
AppMutex=Local\com.awesamarth.bloodify
ChangesAssociations=yes
SetupIconFile=icon.ico
UninstallDisplayIcon={app}\Bloodify.exe
OutputDir=..\..\..\out\release
OutputBaseFilename=Bloodify-{#Version}-windows-x86_64-setup
Compression=lzma2
SolidCompression=yes
WizardStyle=modern

[Languages]
Name: "en"; MessagesFile: "compiler:Default.isl"
Name: "pt"; MessagesFile: "compiler:Languages\BrazilianPortuguese.isl"

[CustomMessages]
en.Links=Open &Spotify's links (songs, lists, Jams) with Bloodify. Windows asks which program to use
pt.Links=Abrir links do &Spotify (músicas, listas, Jams) com o Bloodify. O Windows pergunta qual programa usar
en.Choose=Choose Bloodify for Spotify's links in Windows now
pt.Choose=Escolher agora o Bloodify para os links do Spotify no Windows

[Tasks]
Name: "links"; Description: "{cm:Links}"
Name: "desktop"; Description: "{cm:CreateDesktopIcon}"; Flags: unchecked

[Files]
Source: "..\..\..\out\Bloodify\*"; DestDir: "{app}"; Flags: ignoreversion recursesubdirs

[Icons]
Name: "{autoprograms}\Bloodify"; Filename: "{app}\Bloodify.exe"
Name: "{autodesktop}\Bloodify"; Filename: "{app}\Bloodify.exe"; Tasks: desktop

; The same as `bl_links` in bloodify.c, which the button in the settings calls. No program may choose itself for a kind of
; link: this only names Bloodify to Windows as one that can open them.
[Registry]
Root: HKCU; Subkey: "Software\Classes\Bloodify.Link"; ValueType: string; ValueData: "Bloodify"; Tasks: links
Root: HKCU; Subkey: "Software\Classes\Bloodify.Link"; ValueType: string; ValueName: "URL Protocol"; ValueData: ""; Tasks: links
Root: HKCU; Subkey: "Software\Classes\Bloodify.Link\DefaultIcon"; ValueType: string; ValueData: """{app}\Bloodify.exe"",0"; Tasks: links
Root: HKCU; Subkey: "Software\Classes\Bloodify.Link\shell\open\command"; ValueType: string; ValueData: """{app}\Bloodify.exe"" ""%1"""; Tasks: links
Root: HKCU; Subkey: "Software\Bloodify\Capabilities"; ValueType: string; ValueName: "ApplicationName"; ValueData: "Bloodify"; Tasks: links
Root: HKCU; Subkey: "Software\Bloodify\Capabilities"; ValueType: string; ValueName: "ApplicationDescription"; ValueData: "Plays your Spotify library and the songs on your PC"; Tasks: links
Root: HKCU; Subkey: "Software\Bloodify\Capabilities"; ValueType: string; ValueName: "ApplicationIcon"; ValueData: """{app}\Bloodify.exe"",0"; Tasks: links
Root: HKCU; Subkey: "Software\Bloodify\Capabilities\UrlAssociations"; ValueType: string; ValueName: "spotify"; ValueData: "Bloodify.Link"; Tasks: links
Root: HKCU; Subkey: "Software\RegisteredApplications"; ValueType: string; ValueName: "Bloodify"; ValueData: "Software\Bloodify\Capabilities"; Tasks: links
; Whoever wrote them, they go with the program.
Root: HKCU; Subkey: "Software\Classes\Bloodify.Link"; Flags: dontcreatekey uninsdeletekey
Root: HKCU; Subkey: "Software\Bloodify"; Flags: dontcreatekey uninsdeletekey
Root: HKCU; Subkey: "Software\RegisteredApplications"; ValueType: none; ValueName: "Bloodify"; Flags: dontcreatekey uninsdeletevalue

[Run]
Filename: "{app}\Bloodify.exe"; Description: "{cm:LaunchProgram,Bloodify}"; Flags: nowait postinstall skipifsilent
Filename: "ms-settings:defaultapps?registeredAppUser=Bloodify"; Description: "{cm:Choose}"; Flags: shellexec nowait postinstall skipifsilent; Tasks: links
