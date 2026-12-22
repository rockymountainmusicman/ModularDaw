; Ridgeline 16 by uFx Audio: the Windows installer (Inno Setup 6). Its own product, beside Modular DAW: its own
; AppId, folder, Start menu entries and uninstaller entry, so installing or removing one never touches the other.
; The GitHub build makes Setup.exe from this; to make it by hand after a Release build:
;   iscc /DMyVersion=0.1.0 /DDist=..\dist-ridgeline installer\Ridgeline16.iss
; Sessions are .mdaw files, as in Modular DAW; .mdaw double-clicks stay with Modular DAW, so open them from File > Open.

#ifndef MyVersion
  #define MyVersion "0.1.0"
#endif
#ifndef Dist
  #define Dist "..\dist-ridgeline"
#endif
#define MyApp "Ridgeline 16"
#define MyExe "Ridgeline 16.exe"

[Setup]
AppId={{7C1AE948-6BBC-4CAA-97EE-1AC43875B7FC}
AppName={#MyApp}
AppVersion={#MyVersion}
AppVerName={#MyApp} {#MyVersion}
AppPublisher=uFx Audio
DefaultDirName={autopf}\uFx Audio\{#MyApp}
DefaultGroupName={#MyApp}
DisableProgramGroupPage=yes
PrivilegesRequired=admin
ArchitecturesAllowed=x64compatible
ArchitecturesInstallIn64BitMode=x64compatible
OutputDir=Output
OutputBaseFilename=Ridgeline16-Setup-{#MyVersion}
Compression=lzma2
SolidCompression=yes
WizardStyle=modern
UninstallDisplayIcon={app}\{#MyExe}
UninstallDisplayName={#MyApp}
MinVersion=10.0
SetupIconFile=..\Resources\ridgeline\icon.ico
WizardSmallImageFile=uFx-wizard.bmp,uFx-wizard-2x.bmp

[Tasks]
Name: "desktopicon"; Description: "Put a Ridgeline 16 shortcut on the desktop"; GroupDescription: "Shortcuts:"

[Files]
Source: "{#Dist}\{#MyExe}"; DestDir: "{app}"; Flags: ignoreversion
; one uninstaller for all uFx Audio products: the newest version stays, and it goes with the last product
Source: "uninstaller\windows\Output\uFx Uninstaller.exe"; DestDir: "{commonpf64}\uFx Audio"; Flags: sharedfile uninsnosharedfileprompt

[Dirs]
Name: "{userdocs}\Ridgeline 16\Sessions"

[Icons]
Name: "{commonprograms}\uFx Audio\uFx Uninstaller"; Filename: "{commonpf64}\uFx Audio\uFx Uninstaller.exe"; Comment: "Remove uFx Audio products"; Flags: uninsneveruninstall
Name: "{group}\{#MyApp}"; Filename: "{app}\{#MyExe}"
Name: "{group}\Uninstall {#MyApp}"; Filename: "{uninstallexe}"
Name: "{autodesktop}\{#MyApp}"; Filename: "{app}\{#MyExe}"; Tasks: desktopicon

[Run]
Filename: "{app}\{#MyExe}"; Description: "Open Ridgeline 16 now"; Flags: nowait postinstall skipifsilent

[Code]
// uFx Uninstaller is shared by all uFx Audio products. Windows counts them, and takes the program away with the last one; its Start
// menu entry goes here.
procedure CurUninstallStepChanged(CurUninstallStep: TUninstallStep);
begin
  if (CurUninstallStep = usPostUninstall) and not FileExists(ExpandConstant('{commonpf64}\uFx Audio\uFx Uninstaller.exe')) then
  begin
    DeleteFile(ExpandConstant('{commonprograms}\uFx Audio\uFx Uninstaller.lnk'));
    RemoveDir(ExpandConstant('{commonprograms}\uFx Audio'));
    RemoveDir(ExpandConstant('{commonpf64}\uFx Audio'));
  end;
end;
