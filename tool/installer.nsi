; The Windows installer. It asks nothing: it puts the game in the player's own folder (so no administrator prompt) and
; ends on one page that offers to play and to put a shortcut on the desktop. The game finds their Descent by itself
; (warpdrive/finddescent.c). tool/package-installer.sh runs this.
Unicode true
!include MUI2.nsh

!define NAME "Descent Warpdrive"
!define UNINSTALL "Software\Microsoft\Windows\CurrentVersion\Uninstall\${NAME}"

Name "${NAME}"
OutFile "${OUT}"
!ifdef SIGN
    !uninstfinalize 'bash "${SIGN}" "%1"'
!endif
InstallDir "$LOCALAPPDATA\Programs\${NAME}"
RequestExecutionLevel user
SetCompressor /SOLID lzma
BrandingText " "
AutoCloseWindow true

VIProductVersion "${VERSION}.0.0"
VIAddVersionKey ProductName "${NAME}"
VIAddVersionKey FileDescription "${NAME} Setup"
VIAddVersionKey FileVersion "${VERSION}"
VIAddVersionKey ProductVersion "${VERSION}"
VIAddVersionKey LegalCopyright "See the licenses folder"

!define MUI_ICON "${BRANDING}/D1/icon/windows/D1-icon-orange.ico"
!define MUI_UNICON "${BRANDING}/D1/icon/windows/D1-icon-orange.ico"
!define MUI_WELCOMEFINISHPAGE_BITMAP "${ART}"

!insertmacro MUI_PAGE_INSTFILES
!define MUI_FINISHPAGE_TITLE "Ready to warp."
!define MUI_FINISHPAGE_TEXT "C fires the blue portal.$\r$\nV fires the orange portal.$\r$\nFly in one, come out the other."
!define MUI_FINISHPAGE_RUN
!define MUI_FINISHPAGE_RUN_TEXT "Play now"
!define MUI_FINISHPAGE_RUN_FUNCTION Play
!define MUI_FINISHPAGE_SHOWREADME
!define MUI_FINISHPAGE_SHOWREADME_TEXT "Put a shortcut on my desktop"
!define MUI_FINISHPAGE_SHOWREADME_FUNCTION DesktopShortcut
!define MUI_FINISHPAGE_BUTTON "Let's go"
!insertmacro MUI_PAGE_FINISH
!insertmacro MUI_UNPAGE_CONFIRM
!insertmacro MUI_UNPAGE_INSTFILES
!insertmacro MUI_LANGUAGE English

; Its files can't be changed while it runs
!macro WAIT_UNTIL_CLOSED un
Function ${un}WaitUntilClosed
    again:
    IfFileExists "$INSTDIR\${NAME}.exe" 0 closed
    ClearErrors
    FileOpen $0 "$INSTDIR\${NAME}.exe" a
    IfErrors 0 free
    MessageBox MB_RETRYCANCEL|MB_ICONINFORMATION "${NAME} is running. Close it, then click Retry." /SD IDCANCEL IDRETRY again
    Quit
    free:
    FileClose $0
    closed:
FunctionEnd
!macroend
!insertmacro WAIT_UNTIL_CLOSED ""
!insertmacro WAIT_UNTIL_CLOSED "un."

Function Play
    SetOutPath "$INSTDIR"
    Exec '"$INSTDIR\${NAME}.exe" -notitles'
FunctionEnd

Function DesktopShortcut
    SetOutPath "$INSTDIR" ; where the shortcut starts the game
    CreateShortcut "$DESKTOP\${NAME}.lnk" "$INSTDIR\${NAME}.exe" "-notitles"
FunctionEnd

Section
    Call WaitUntilClosed
    SetOutPath "$INSTDIR"
    File "${FILES}/*.exe"
    File "${FILES}/*.dll"
    File "${FILES}/README.txt"
    SetOutPath "$INSTDIR\licenses"
    File "${FILES}/licenses/*.txt"
    CreateDirectory "$INSTDIR\missions"
    SetOutPath "$INSTDIR"
    CreateShortcut "$SMPROGRAMS\${NAME}.lnk" "$INSTDIR\${NAME}.exe" "-notitles"
    WriteUninstaller "$INSTDIR\Uninstall.exe"
    WriteRegStr HKCU "${UNINSTALL}" DisplayName "${NAME}"
    WriteRegStr HKCU "${UNINSTALL}" DisplayVersion "${VERSION}"
    WriteRegStr HKCU "${UNINSTALL}" DisplayIcon "$INSTDIR\${NAME}.exe"
    WriteRegStr HKCU "${UNINSTALL}" InstallLocation "$INSTDIR"
    WriteRegStr HKCU "${UNINSTALL}" UninstallString '"$INSTDIR\Uninstall.exe"'
    WriteRegDWORD HKCU "${UNINSTALL}" NoModify 1
    WriteRegDWORD HKCU "${UNINSTALL}" NoRepair 1
SectionEnd

; Takes away what it put there. Pilots, saved games and maps stay
Section Uninstall
    Call un.WaitUntilClosed
    Delete "$INSTDIR\${NAME}.exe"
    Delete "$INSTDIR\*.dll"
    Delete "$INSTDIR\README.txt"
    Delete "$INSTDIR\licenses\*.txt"
    Delete "$INSTDIR\Uninstall.exe"
    Delete "$INSTDIR\gamelog.txt"
    Delete "$INSTDIR\descent.cfg"
    Delete "$INSTDIR\descent-folder.txt"
    Delete "$DESKTOP\${NAME}.lnk"
    Delete "$SMPROGRAMS\${NAME}.lnk"
    RMDir "$INSTDIR\licenses"
    RMDir "$INSTDIR\missions"
    RMDir "$INSTDIR"
    DeleteRegKey HKCU "${UNINSTALL}"
SectionEnd
