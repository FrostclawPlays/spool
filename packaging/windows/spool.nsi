; Spool installer for Windows 10 and 11 (64-bit), built with NSIS 3.
;
; packaging/windows/build-windows.sh runs makensis on this file with:
;   -DVERSION=1.1                  the version shown to people
;   -DVERSION4=1.1.0.0             the same as four numbers, for the file's properties
;   -DSTAGE=<folder>               the program folder to install
;   -DLISTS=<folder>               the include files made by make-file-lists.py
;   -DICON=<file>                  the installer icon
;   -DOUTFILE=<file>               the installer to write
;
; It installs for all users, so it asks for administrator rights, and it can run
; without a window: Spool-<version>-setup.exe /S, with /D=<folder> as the last
; argument to choose the folder.

Unicode true
SetCompressor /SOLID lzma

!include "MUI2.nsh"
!include "x64.nsh"
!include "WinVer.nsh"
!include "FileFunc.nsh"

!insertmacro GetSize

!ifndef VERSION
  !error "Pass -DVERSION=<version>"
!endif
!ifndef VERSION4
  !error "Pass -DVERSION4=<a.b.c.d>"
!endif
!ifndef STAGE
  !error "Pass -DSTAGE=<program folder>"
!endif
!ifndef LISTS
  !error "Pass -DLISTS=<folder with install-files.nsh and uninstall-files.nsh>"
!endif
!ifndef OUTFILE
  !define OUTFILE "Spool-${VERSION}-setup.exe"
!endif

!define APP_NAME "Spool"
!define APP_EXE "spool.exe"
!define PROGID "Spool.Media"
!define UNINSTALL_KEY "Software\Microsoft\Windows\CurrentVersion\Uninstall\Spool"
!define CAPABILITIES_KEY "Software\Spool\Capabilities"
!define HOME_URL "https://github.com/FrostclawPlays/spool"

Name "${APP_NAME} ${VERSION}"
OutFile "${OUTFILE}"
InstallDir "$PROGRAMFILES64\Spool"
RequestExecutionLevel admin
ShowInstDetails nevershow
ShowUninstDetails nevershow
BrandingText "Spool ${VERSION}"

VIProductVersion "${VERSION4}"
VIAddVersionKey "ProductName" "Spool"
VIAddVersionKey "FileDescription" "Spool installer"
VIAddVersionKey "FileVersion" "${VERSION}"
VIAddVersionKey "ProductVersion" "${VERSION}"
VIAddVersionKey "LegalCopyright" "GNU General Public License, version 3 or later"

!ifdef ICON
  !define MUI_ICON "${ICON}"
  !define MUI_UNICON "${ICON}"
!endif
!define MUI_ABORTWARNING

!insertmacro MUI_PAGE_WELCOME
!insertmacro MUI_PAGE_COMPONENTS
!insertmacro MUI_PAGE_DIRECTORY
!insertmacro MUI_PAGE_INSTFILES
!define MUI_FINISHPAGE_RUN "$INSTDIR\${APP_EXE}"
!define MUI_FINISHPAGE_RUN_TEXT "Start Spool"
!define MUI_FINISHPAGE_SHOWREADME ""
!define MUI_FINISHPAGE_SHOWREADME_TEXT "Choose Spool as the default player in Windows Settings"
!define MUI_FINISHPAGE_SHOWREADME_FUNCTION OpenDefaultApps
!define MUI_FINISHPAGE_SHOWREADME_NOTCHECKED
!insertmacro MUI_PAGE_FINISH

!insertmacro MUI_UNPAGE_CONFIRM
!insertmacro MUI_UNPAGE_INSTFILES

!insertmacro MUI_LANGUAGE "English"

; ------------------------------------------------------------------ file types --

; The extensions that Spool offers to open. Windows 10 and 11 do not let a program
; make itself the default for a type. The installer adds Spool to the "Open with"
; list of each type, and the person chooses the default in Settings.
!macro VideoTypes _macro
  !insertmacro ${_macro} ".mkv"
  !insertmacro ${_macro} ".mp4"
  !insertmacro ${_macro} ".m4v"
  !insertmacro ${_macro} ".webm"
  !insertmacro ${_macro} ".avi"
  !insertmacro ${_macro} ".mov"
  !insertmacro ${_macro} ".wmv"
  !insertmacro ${_macro} ".flv"
  !insertmacro ${_macro} ".ts"
  !insertmacro ${_macro} ".m2ts"
  !insertmacro ${_macro} ".mts"
  !insertmacro ${_macro} ".mpg"
  !insertmacro ${_macro} ".mpeg"
  !insertmacro ${_macro} ".ogv"
  !insertmacro ${_macro} ".3gp"
  !insertmacro ${_macro} ".3g2"
  !insertmacro ${_macro} ".vob"
  !insertmacro ${_macro} ".asf"
!macroend

!macro AudioTypes _macro
  !insertmacro ${_macro} ".mp3"
  !insertmacro ${_macro} ".flac"
  !insertmacro ${_macro} ".ogg"
  !insertmacro ${_macro} ".oga"
  !insertmacro ${_macro} ".opus"
  !insertmacro ${_macro} ".wav"
  !insertmacro ${_macro} ".m4a"
  !insertmacro ${_macro} ".aac"
  !insertmacro ${_macro} ".wma"
  !insertmacro ${_macro} ".mka"
  !insertmacro ${_macro} ".ape"
  !insertmacro ${_macro} ".wv"
  !insertmacro ${_macro} ".tta"
  !insertmacro ${_macro} ".aiff"
  !insertmacro ${_macro} ".aif"
  !insertmacro ${_macro} ".mpc"
  !insertmacro ${_macro} ".spx"
  !insertmacro ${_macro} ".m3u"
  !insertmacro ${_macro} ".m3u8"
!macroend

!macro AddType _extension
  WriteRegStr HKLM "Software\Classes\${_extension}\OpenWithProgids" "${PROGID}" ""
  WriteRegStr HKLM "Software\Classes\Applications\${APP_EXE}\SupportedTypes" "${_extension}" ""
  WriteRegStr HKLM "${CAPABILITIES_KEY}\FileAssociations" "${_extension}" "${PROGID}"
!macroend

!macro RemoveType _extension
  DeleteRegValue HKLM "Software\Classes\${_extension}\OpenWithProgids" "${PROGID}"
!macroend

; --------------------------------------------------------------------- sections --

Section "Spool" SecMain
  SectionIn RO
  SetRegView 64
  SetShellVarContext all

  ; An older copy is taken out first, so that files that a newer version no longer
  ; has do not stay behind.
  IfFileExists "$INSTDIR\uninstall.exe" 0 +3
    ExecWait '"$INSTDIR\uninstall.exe" /S _?=$INSTDIR'
    Delete "$INSTDIR\uninstall.exe"

  SetOverwrite on
  !include "${LISTS}\install-files.nsh"

  SetOutPath "$INSTDIR"
  WriteUninstaller "$INSTDIR\uninstall.exe"

  CreateShortcut "$SMPROGRAMS\Spool.lnk" "$INSTDIR\${APP_EXE}" "" "$INSTDIR\${APP_EXE}" 0

  WriteRegStr HKLM "Software\Spool" "InstallDir" "$INSTDIR"
  WriteRegStr HKLM "Software\Spool" "Version" "${VERSION}"

  ; The program, as the "Open with" list and the Default apps page know it.
  WriteRegStr HKLM "Software\Classes\${PROGID}" "" "Spool media file"
  WriteRegStr HKLM "Software\Classes\${PROGID}\DefaultIcon" "" "$INSTDIR\${APP_EXE},0"
  WriteRegStr HKLM "Software\Classes\${PROGID}\shell" "" "open"
  WriteRegStr HKLM "Software\Classes\${PROGID}\shell\open" "FriendlyAppName" "Spool"
  WriteRegStr HKLM "Software\Classes\${PROGID}\shell\open\command" "" '"$INSTDIR\${APP_EXE}" "%1"'
  WriteRegStr HKLM "Software\Classes\${PROGID}\shell\enqueue" "" "Add to Spool playlist"
  WriteRegStr HKLM "Software\Classes\${PROGID}\shell\enqueue" "MultiSelectModel" "Player"
  WriteRegStr HKLM "Software\Classes\${PROGID}\shell\enqueue\command" "" '"$INSTDIR\${APP_EXE}" --enqueue "%1"'

  WriteRegStr HKLM "Software\Classes\Applications\${APP_EXE}" "FriendlyAppName" "Spool"
  WriteRegStr HKLM "Software\Classes\Applications\${APP_EXE}\shell\open\command" "" '"$INSTDIR\${APP_EXE}" "%1"'

  WriteRegStr HKLM "${CAPABILITIES_KEY}" "ApplicationName" "Spool"
  WriteRegStr HKLM "${CAPABILITIES_KEY}" "ApplicationDescription" "Plays audio and video in any format FFmpeg supports."
  WriteRegStr HKLM "Software\RegisteredApplications" "Spool" "${CAPABILITIES_KEY}"

  ; Win+R and the Start menu's search find the program by name.
  WriteRegStr HKLM "Software\Microsoft\Windows\CurrentVersion\App Paths\${APP_EXE}" "" "$INSTDIR\${APP_EXE}"
  WriteRegStr HKLM "Software\Microsoft\Windows\CurrentVersion\App Paths\${APP_EXE}" "Path" "$INSTDIR"

  ; The entry in Settings > Apps.
  WriteRegStr HKLM "${UNINSTALL_KEY}" "DisplayName" "Spool"
  WriteRegStr HKLM "${UNINSTALL_KEY}" "DisplayVersion" "${VERSION}"
  WriteRegStr HKLM "${UNINSTALL_KEY}" "Publisher" "Spool"
  WriteRegStr HKLM "${UNINSTALL_KEY}" "DisplayIcon" "$INSTDIR\${APP_EXE}"
  WriteRegStr HKLM "${UNINSTALL_KEY}" "InstallLocation" "$INSTDIR"
  WriteRegStr HKLM "${UNINSTALL_KEY}" "URLInfoAbout" "${HOME_URL}"
  WriteRegStr HKLM "${UNINSTALL_KEY}" "UninstallString" '"$INSTDIR\uninstall.exe"'
  WriteRegStr HKLM "${UNINSTALL_KEY}" "QuietUninstallString" '"$INSTDIR\uninstall.exe" /S'
  WriteRegDWORD HKLM "${UNINSTALL_KEY}" "NoModify" 1
  WriteRegDWORD HKLM "${UNINSTALL_KEY}" "NoRepair" 1
  ${GetSize} "$INSTDIR" "/S=0K" $0 $1 $2
  IntFmt $0 "0x%08X" $0
  WriteRegDWORD HKLM "${UNINSTALL_KEY}" "EstimatedSize" "$0"
SectionEnd

Section "Desktop shortcut" SecDesktop
  SetShellVarContext all
  CreateShortcut "$DESKTOP\Spool.lnk" "$INSTDIR\${APP_EXE}" "" "$INSTDIR\${APP_EXE}" 0
SectionEnd

SectionGroup "Open with Spool" SecTypes
  Section "Video files (MKV, MP4, WebM, AVI, and more)" SecVideo
    SetRegView 64
    !insertmacro VideoTypes AddType
    System::Call 'shell32::SHChangeNotify(i 0x08000000, i 0, p 0, p 0)'
  SectionEnd
  Section "Audio files and playlists (MP3, FLAC, Opus, M3U, and more)" SecAudio
    SetRegView 64
    !insertmacro AudioTypes AddType
    System::Call 'shell32::SHChangeNotify(i 0x08000000, i 0, p 0, p 0)'
  SectionEnd
SectionGroupEnd

!insertmacro MUI_FUNCTION_DESCRIPTION_BEGIN
  !insertmacro MUI_DESCRIPTION_TEXT ${SecMain} "The player, with the libraries it needs."
  !insertmacro MUI_DESCRIPTION_TEXT ${SecDesktop} "Puts a Spool shortcut on the desktop."
  !insertmacro MUI_DESCRIPTION_TEXT ${SecTypes} "Adds Spool to the Open with list of these file types. Windows lets you choose the default player in Settings > Apps > Default apps."
  !insertmacro MUI_DESCRIPTION_TEXT ${SecVideo} "Video file types."
  !insertmacro MUI_DESCRIPTION_TEXT ${SecAudio} "Audio file types and playlists."
!insertmacro MUI_FUNCTION_DESCRIPTION_END

; ------------------------------------------------------------------- functions --

Function .onInit
  ${IfNot} ${RunningX64}
    MessageBox MB_OK|MB_ICONSTOP "Spool needs 64-bit Windows 10 or Windows 11."
    Abort
  ${EndIf}
  ${IfNot} ${AtLeastWin10}
    MessageBox MB_OK|MB_ICONSTOP "Spool needs Windows 10 or Windows 11."
    Abort
  ${EndIf}
  SetRegView 64
  ; An update goes to the folder of the copy that is installed. A folder given on
  ; the command line with /D= is not the default one and is left alone.
  ${If} $INSTDIR == "$PROGRAMFILES64\Spool"
    ReadRegStr $0 HKLM "Software\Spool" "InstallDir"
    ${If} $0 != ""
      StrCpy $INSTDIR $0
    ${EndIf}
  ${EndIf}
  ; The desktop shortcut is a choice. It is off until someone turns it on.
  SectionSetFlags ${SecDesktop} 0
FunctionEnd

Function OpenDefaultApps
  ExecShell "open" "ms-settings:defaultapps"
FunctionEnd

; ----------------------------------------------------------------- uninstaller --

Section "Uninstall"
  SetRegView 64
  SetShellVarContext all

  !include "${LISTS}\uninstall-files.nsh"
  Delete "$INSTDIR\uninstall.exe"
  RMDir "$INSTDIR"

  Delete "$SMPROGRAMS\Spool.lnk"
  Delete "$DESKTOP\Spool.lnk"

  !insertmacro VideoTypes RemoveType
  !insertmacro AudioTypes RemoveType
  DeleteRegKey HKLM "Software\Classes\${PROGID}"
  DeleteRegKey HKLM "Software\Classes\Applications\${APP_EXE}"
  DeleteRegValue HKLM "Software\RegisteredApplications" "Spool"
  DeleteRegKey HKLM "Software\Spool"
  DeleteRegKey HKLM "Software\Microsoft\Windows\CurrentVersion\App Paths\${APP_EXE}"
  DeleteRegKey HKLM "${UNINSTALL_KEY}"
  System::Call 'shell32::SHChangeNotify(i 0x08000000, i 0, p 0, p 0)'
SectionEnd
