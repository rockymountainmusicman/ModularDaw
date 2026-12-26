; Modular DAW by Umberfield Audio: the Windows installer (Inno Setup 6).
; The GitHub build makes Setup.exe from this; to make it by hand after a Release build:
;   iscc /DMyVersion=0.1.0 /DDist=..\dist installer\ModularDAW.iss
; Before installing, it runs the System Check: a performance test of this computer with suggested Windows settings,
; which you can apply (after a yes) and undo. Installs to Program Files, with Start menu shortcuts, an optional desktop
; shortcut, .mdaw sessions that open in Modular DAW with a double-click, and an uninstaller under Apps.

#ifndef MyVersion
  #define MyVersion "0.4.0"
#endif
#ifndef Dist
  #define Dist "..\dist"
#endif
#define MyApp "Modular DAW"
#define MyExe "Modular DAW.exe"
#define CheckExe "Modular DAW System Check.exe"

[Setup]
AppId={{6E2B7C1A-4D3F-4B8E-9A21-5C7D0E3F9B42}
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
ChangesAssociations=yes
OutputDir=Output
OutputBaseFilename=ModularDAW-Setup-{#MyVersion}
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
Name: "desktopicon"; Description: "Put a Modular DAW shortcut on the desktop"; GroupDescription: "Shortcuts:"
Name: "assoc"; Description: "Open .mdaw session files with Modular DAW"; GroupDescription: "Files:"

[Files]
Source: "{#Dist}\{#MyExe}"; DestDir: "{app}"; Flags: ignoreversion
Source: "{#Dist}\{#CheckExe}"; DestDir: "{app}"; Flags: ignoreversion
; one uninstaller for all Umberfield Audio products: the newest version stays, and it goes with the last product
Source: "uninstaller\windows\Output\Umberfield Uninstaller.exe"; DestDir: "{commonpf64}\Umberfield Audio"; Flags: sharedfile uninsnosharedfileprompt

[InstallDelete]
; the copy from when the maker was called uFx Audio (the shared uFx Uninstaller there stays for the products still using it)
Type: filesandordirs; Name: "{commonpf64}\uFx Audio\{#MyApp}"
Type: dirifempty; Name: "{commonpf64}\uFx Audio"
Type: files; Name: "{commonprograms}\uFx Audio\{#MyApp}.lnk"
Type: dirifempty; Name: "{commonprograms}\uFx Audio"

[Dirs]
Name: "{userdocs}\Modular DAW\Sessions"

[Icons]
Name: "{commonprograms}\Umberfield Audio\Umberfield Uninstaller"; Filename: "{commonpf64}\Umberfield Audio\Umberfield Uninstaller.exe"; Comment: "Remove Umberfield Audio products"; Flags: uninsneveruninstall
Name: "{group}\{#MyApp}"; Filename: "{app}\{#MyExe}"
Name: "{group}\{#MyApp} System Check"; Filename: "{app}\{#CheckExe}"; Comment: "Test this computer and tune Windows for audio"
Name: "{group}\Uninstall {#MyApp}"; Filename: "{uninstallexe}"
Name: "{autodesktop}\{#MyApp}"; Filename: "{app}\{#MyExe}"; Tasks: desktopicon

[Registry]
Root: HKA; Subkey: "Software\Classes\.mdaw"; ValueType: string; ValueName: ""; ValueData: "uFxAudio.ModularDAW.Session"; Flags: uninsdeletevalue; Tasks: assoc
Root: HKA; Subkey: "Software\Classes\.mdawpack"; ValueType: string; ValueName: ""; ValueData: "uFxAudio.ModularDAW.Session"; Flags: uninsdeletevalue; Tasks: assoc
Root: HKA; Subkey: "Software\Classes\uFxAudio.ModularDAW.Session"; ValueType: string; ValueName: ""; ValueData: "Modular DAW session"; Flags: uninsdeletekey; Tasks: assoc
Root: HKA; Subkey: "Software\Classes\uFxAudio.ModularDAW.Session\DefaultIcon"; ValueType: string; ValueName: ""; ValueData: "{app}\{#MyExe},0"; Tasks: assoc
Root: HKA; Subkey: "Software\Classes\uFxAudio.ModularDAW.Session\shell\open\command"; ValueType: string; ValueName: ""; ValueData: """{app}\{#MyExe}"" ""%1"""; Tasks: assoc

[Run]
Filename: "{app}\{#MyExe}"; Description: "Open Modular DAW now"; Flags: nowait postinstall skipifsilent runasoriginaluser

[Code]
var
  CheckPage: TWizardPage;
  CheckNote: TNewStaticText;
  CheckButton: TNewButton;
  CheckRan: Boolean;

procedure RunCheck();
var
  Code: Integer;
begin
  CheckButton.Enabled := False;
  CheckNote.Caption := 'The System Check is open in its own window. When you have looked at the results (and applied any ' +
    'suggestions you want), press "Continue installing" there.';
  ExtractTemporaryFile('{#CheckExe}');
  if not Exec(ExpandConstant('{tmp}\{#CheckExe}'), '--installer', '', SW_SHOW, ewWaitUntilTerminated, Code) then
    CheckNote.Caption := 'The System Check could not start. You can run it later from the Start menu (Modular DAW System Check).'
  else
    CheckNote.Caption := 'System Check finished. Its report is saved as "System Report.html" in Documents\Modular DAW, ' +
      'and you can run it again any time from the Start menu. Press Next to continue.';
  CheckButton.Caption := 'Run it again';
  CheckButton.Enabled := True;
  CheckRan := True;
end;

procedure CheckButtonClick(Sender: TObject);
begin
  RunCheck();
end;

procedure InitializeWizard();
begin
  CheckPage := CreateCustomPage(wpWelcome, 'System Check',
    'A 20-second test of this computer, with suggestions for steady, low-latency audio.');
  CheckNote := TNewStaticText.Create(CheckPage);
  CheckNote.Parent := CheckPage.Surface;
  CheckNote.WordWrap := True;
  CheckNote.Width := CheckPage.SurfaceWidth;
  CheckNote.Caption := 'Modular DAW will now measure how much this computer can run, look for the short pauses that cause ' +
    'clicks and dropouts, test the disk, and check Windows power and USB settings. Each suggestion can open the right ' +
    'Windows page, or be changed for you if you agree, and every change can be undone. Nothing is changed without your yes.';
  CheckNote.AutoSize := True;
  CheckButton := TNewButton.Create(CheckPage);
  CheckButton.Parent := CheckPage.Surface;
  CheckButton.Caption := 'Run the System Check';
  CheckButton.Width := ScaleX(180);
  CheckButton.Height := ScaleY(28);
  CheckButton.Top := ScaleY(130);   { below the note, with room for its longer texts }
  CheckButton.OnClick := @CheckButtonClick;
end;

procedure CurPageChanged(CurPageID: Integer);
begin
  { runs by itself the first time the page shows (not in a silent install) }
  if (CurPageID = CheckPage.ID) and (not CheckRan) and (not WizardSilent()) then
    RunCheck();
end;

// Umberfield Uninstaller is shared by all Umberfield Audio products. Windows counts them, and takes the program away with the last one; its Start
// menu entry goes here.
procedure CurUninstallStepChanged(CurUninstallStep: TUninstallStep);
begin
  if (CurUninstallStep = usPostUninstall) and not FileExists(ExpandConstant('{commonpf64}\Umberfield Audio\Umberfield Uninstaller.exe')) then
  begin
    DeleteFile(ExpandConstant('{commonprograms}\Umberfield Audio\Umberfield Uninstaller.lnk'));
    RemoveDir(ExpandConstant('{commonprograms}\Umberfield Audio'));
    RemoveDir(ExpandConstant('{commonpf64}\Umberfield Audio'));
  end;
end;
