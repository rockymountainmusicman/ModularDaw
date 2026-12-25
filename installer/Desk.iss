; A desk as a program of its own, by Umberfield Audio: the Windows installer (Inno Setup 6) for Ridgeline 16, Graphite E,
; Albion A, Northgate 12 and Marlow 73. Each is its own product beside Modular DAW: its own AppId, folder, Start menu
; entries and uninstaller entry, so installing or removing one never touches another.
; The GitHub build makes each Setup.exe from this file; by hand, after a Release build:
;   iscc /DMyVersion=0.1.0 /DDist=..\dist-marlow73 /DMyApp="Marlow 73" /DMyId=Marlow73 /DMyAppId={{106A2E3C-799E-4F50-A088-74E570849F80} installer\Desk.iss
; Sessions are .mdaw files, as in Modular DAW; .mdaw double-clicks stay with Modular DAW, so open them from File > Open.
; Any project opens on any desk: in a desk's own program it opens on that desk.

#ifndef MyVersion
  #define MyVersion "0.2.0"
#endif
#ifndef MyApp
  #define MyApp "Ridgeline 16"
#endif
#ifndef MyId
  #define MyId "Ridgeline16"
#endif
#ifndef MyAppId
  #define MyAppId "{{7C1AE948-6BBC-4CAA-97EE-1AC43875B7FC}"
#endif
#ifndef Dist
  #define Dist "..\dist-" + MyId
#endif
#define MyExe MyApp + ".exe"

[Setup]
AppId={#MyAppId}
AppName={#MyApp}
AppVersion={#MyVersion}
AppVerName={#MyApp} {#MyVersion}
AppPublisher=Umberfield Audio
DefaultDirName={autopf}\Umberfield Audio\{#MyApp}
DefaultGroupName={#MyApp}
DisableProgramGroupPage=yes
PrivilegesRequired=admin
ArchitecturesAllowed=x64compatible
ArchitecturesInstallIn64BitMode=x64compatible
OutputDir=Output
OutputBaseFilename={#MyId}-Setup-{#MyVersion}
Compression=lzma2
SolidCompression=yes
WizardStyle=modern
UninstallDisplayIcon={app}\{#MyExe}
UninstallDisplayName={#MyApp}
MinVersion=10.0
SetupIconFile=Umberfield.ico
WizardSmallImageFile=Umberfield-wizard.bmp,Umberfield-wizard-2x.bmp
; a copy from the uFx Audio days moves to the Umberfield Audio folder (see [InstallDelete])
UsePreviousAppDir=no
; the desktop shortcut box is ticked on every install, so an earlier untick or a shortcut that went missing never keeps it away
UsePreviousTasks=no

[Tasks]
Name: "desktopicon"; Description: "Put a {#MyApp} shortcut on the desktop"; GroupDescription: "Shortcuts:"

[Files]
Source: "{#Dist}\{#MyExe}"; DestDir: "{app}"; Flags: ignoreversion
; one uninstaller for all Umberfield Audio products: the newest version stays, and it goes with the last product
Source: "uninstaller\windows\Output\Umberfield Uninstaller.exe"; DestDir: "{commonpf64}\Umberfield Audio"; Flags: sharedfile uninsnosharedfileprompt

[InstallDelete]
; the copy from when the maker was called uFx Audio
Type: filesandordirs; Name: "{commonpf64}\uFx Audio\{#MyApp}"
Type: dirifempty; Name: "{commonpf64}\uFx Audio"
Type: files; Name: "{commonprograms}\uFx Audio\{#MyApp}.lnk"
Type: dirifempty; Name: "{commonprograms}\uFx Audio"

[Dirs]
Name: "{userdocs}\Modular DAW\{#MyApp}\Sessions"

[Icons]
Name: "{commonprograms}\Umberfield Audio\Umberfield Uninstaller"; Filename: "{commonpf64}\Umberfield Audio\Umberfield Uninstaller.exe"; Comment: "Remove Umberfield Audio products"; Flags: uninsneveruninstall
Name: "{group}\{#MyApp}"; Filename: "{app}\{#MyExe}"
Name: "{group}\Uninstall {#MyApp}"; Filename: "{uninstallexe}"
Name: "{autodesktop}\{#MyApp}"; Filename: "{app}\{#MyExe}"; Tasks: desktopicon

[Run]
Filename: "{app}\{#MyExe}"; Description: "Open {#MyApp} now"; Flags: nowait postinstall skipifsilent runasoriginaluser

[Code]
// Umberfield Uninstaller is shared by all Umberfield Audio products. Windows counts them, and takes the program away with
// the last one; its Start menu entry goes here.
procedure CurUninstallStepChanged(CurUninstallStep: TUninstallStep);
begin
  if (CurUninstallStep = usPostUninstall) and not FileExists(ExpandConstant('{commonpf64}\Umberfield Audio\Umberfield Uninstaller.exe')) then
  begin
    DeleteFile(ExpandConstant('{commonprograms}\Umberfield Audio\Umberfield Uninstaller.lnk'));
    RemoveDir(ExpandConstant('{commonprograms}\Umberfield Audio'));
    RemoveDir(ExpandConstant('{commonpf64}\Umberfield Audio'));
  end;
end;
