; DVLC installer: the Dolby Vision decoder plugin for VLC (Windows, 64-bit).
; Build with Inno Setup 6 or 7 after ../build.sh and ../patches/build_wasapi.sh:  ISCC.exe dvlc.iss
; (override the input folders with /DBuild3=<dir> /DBuild4=<dir> /DBuildWasapi=<dir>)
; The icon and wizard image come from make_logo.ps1.
;   Build3       folder with libdolbyvision_plugin.dll built for VLC 3.0.x
;   Build4       folder with libdolbyvision_plugin.dll built for the VLC 4 nightly named in Vlc4Commit
;   BuildWasapi  folder with the patched libwasapi_plugin.dll for that nightly

#ifndef Build3
  #define Build3 "..\out\vlc3"
#endif
#ifndef Build4
  #define Build4 "..\out\vlc4"
#endif
#ifndef BuildWasapi
  #define BuildWasapi "..\out\vlc4"
#endif
#define Vlc4Commit "04f65f58"
#define AppVer "0.2.0"

[Setup]
AppId={{6B0C4B1E-3C59-4D0B-9B55-7A2B0D6C51F3}
AppName=DVLC - Dolby Vision plugin for VLC
AppVersion={#AppVer}
AppPublisher=DVLC
DefaultDirName={code:GetVlcDir}
AppendDefaultDirName=no
DirExistsWarning=no
DisableDirPage=no
UsePreviousAppDir=no
DisableProgramGroupPage=yes
DisableReadyPage=no
PrivilegesRequired=admin
PrivilegesRequiredOverridesAllowed=commandline
ArchitecturesAllowed=x64compatible
ArchitecturesInstallIn64BitMode=x64compatible
UninstallFilesDir={app}\dvlc
UninstallDisplayName=DVLC - Dolby Vision plugin for VLC
OutputDir=out
OutputBaseFilename=DVLC-Setup-{#AppVer}
Compression=lzma2
SolidCompression=yes
WizardStyle=modern
InfoBeforeFile=before-install.txt
CloseApplications=yes
SetupIconFile=dvlc.ico
WizardSmallImageFile=wizard-small.bmp
UninstallDisplayIcon={app}\dvlc\dvlc.ico

[Messages]
SelectDirLabel3=Setup will add the plugin to the VLC installation in the following folder.
SelectDirBrowseLabel=This must be the folder that contains vlc.exe (VLC 3.0.x, or the VLC 4 nightly {#Vlc4Commit}). To use a different VLC, click Browse.

[Tasks]
Name: "wasapifix"; Description: "Also replace VLC 4's WASAPI audio output with the fixed one, needed to bitstream TrueHD / DTS-HD (the original is kept as libwasapi_plugin.dll.orig)"; Check: IsVlc4; Flags: unchecked

[Files]
Source: "dvlc.ico"; DestDir: "{app}\dvlc"; Flags: ignoreversion
Source: "{#Build3}\libdolbyvision_plugin.dll"; DestDir: "{app}\plugins\codec"; Check: IsVlc3; Flags: ignoreversion
Source: "{#Build4}\libdolbyvision_plugin.dll"; DestDir: "{app}\plugins\codec"; Check: IsVlc4; Flags: ignoreversion
; keep VLC's own audio output before replacing it
Source: "{app}\plugins\audio_output\libwasapi_plugin.dll"; DestDir: "{app}\plugins\audio_output"; DestName: "libwasapi_plugin.dll.orig"; Tasks: wasapifix; Flags: external onlyifdoesntexist uninsneveruninstall skipifsourcedoesntexist
Source: "{#BuildWasapi}\libwasapi_plugin.dll"; DestDir: "{app}\plugins\audio_output"; Tasks: wasapifix; Flags: ignoreversion uninsneveruninstall

[Run]
Filename: "{app}\vlc-cache-gen.exe"; Parameters: """{app}\plugins"""; Flags: runhidden skipifdoesntexist; StatusMsg: "Refreshing VLC's plugin list..."

[UninstallRun]
Filename: "{app}\vlc-cache-gen.exe"; Parameters: """{app}\plugins"""; Flags: runhidden skipifdoesntexist; RunOnceId: "RefreshPluginCache"

[Code]
function GetVlcDir(Param: String): String;
var
  Dir: String;
begin
  if RegQueryStringValue(HKLM64, 'SOFTWARE\VideoLAN\VLC', 'InstallDir', Dir) and DirExists(Dir) then
    Result := Dir
  else
    Result := ExpandConstant('{commonpf64}\VideoLAN\VLC');
end;

function VlcMajor(Dir: String): Integer;
var
  MS, LS: Cardinal;
begin
  Result := 0;
  if GetVersionNumbers(AddBackslash(Dir) + 'libvlccore.dll', MS, LS) then
    Result := MS shr 16;
end;

function IsVlc3: Boolean;
begin
  Result := VlcMajor(WizardDirValue) = 3;
end;

function IsVlc4: Boolean;
begin
  Result := VlcMajor(WizardDirValue) = 4;
end;

function NextButtonClick(CurPageID: Integer): Boolean;
var
  Major: Integer;
begin
  Result := True;
  if CurPageID = wpSelectDir then
  begin
    if not FileExists(AddBackslash(WizardDirValue) + 'vlc.exe') or
       not FileExists(AddBackslash(WizardDirValue) + 'libvlccore.dll') then
    begin
      SuppressibleMsgBox('That folder does not contain vlc.exe and libvlccore.dll. Please choose the folder VLC is installed in.', mbError, MB_OK, IDOK);
      Result := False;
      exit;
    end;
    Major := VlcMajor(WizardDirValue);
    if (Major <> 3) and (Major <> 4) then
    begin
      SuppressibleMsgBox('This VLC version is not supported. The plugin is built for 64-bit VLC 3.0.x and for the VLC 4 nightly {#Vlc4Commit}.', mbError, MB_OK, IDOK);
      Result := False;
      exit;
    end;
    if Major = 4 then
      Result := SuppressibleMsgBox('This is a VLC 4 development build. VLC 4 plugins only load in the exact nightly they were built for ({#Vlc4Commit}). In any other nightly VLC will simply ignore the plugin.' + #13#10#13#10 + 'Continue?', mbConfirmation, MB_YESNO, IDYES) = IDYES;
  end;
end;

procedure CurUninstallStepChanged(CurUninstallStep: TUninstallStep);
var
  Orig, Cur: String;
begin
  if CurUninstallStep = usUninstall then
  begin
    // put VLC's own WASAPI output back if the fixed one was installed
    Orig := ExpandConstant('{app}\plugins\audio_output\libwasapi_plugin.dll.orig');
    Cur := ExpandConstant('{app}\plugins\audio_output\libwasapi_plugin.dll');
    if FileExists(Orig) then
    begin
      DeleteFile(Cur);
      if RenameFile(Orig, Cur) then
        Log('restored the original libwasapi_plugin.dll');
    end;
  end;
end;
