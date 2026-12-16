; The Windows installer. It asks nothing: it puts both games in the player's own folder (so no administrator prompt) and
; ends on one page that offers a shortcut on the desktop. The games find their own Descent (warpdrive/finddescent.c), and
; run with -have they say if they did: those get the shortcut, or both if neither did. tool/package-installer.sh runs this.
;
; A game that updates itself (warpdrive/update.c) runs it with /UPDATE=1, or 2 if it's Descent 2. Then it waits for the game
; to close, leaves out the last page and starts the game again, with what's in WARPDRIVE_ARGS.
Unicode true
!include MUI2.nsh
!include LogicLib.nsh
!include FileFunc.nsh
!include nsDialogs.nsh

!define NAME "Descent Warpdrive"
!define ONE "Descent 1 Warpdrive"
!define TWO "Descent 2 Warpdrive"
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

Var HaveOne
Var HaveTwo
Var Update ; the game to start again, or nothing

VIProductVersion "${VERSION}.0.0"
VIAddVersionKey ProductName "${NAME}"
VIAddVersionKey FileDescription "${NAME} Setup"
VIAddVersionKey FileVersion "${VERSION}"
VIAddVersionKey ProductVersion "${VERSION}"
VIAddVersionKey LegalCopyright "See the licenses folder"

!define MUI_ICON "${BRANDING}/Descent-Warpdrive/icon/windows/Descent-icon-split.ico"
!define MUI_UNICON "${BRANDING}/Descent-Warpdrive/icon/windows/Descent-icon-split.ico"
!define MUI_WELCOMEFINISHPAGE_BITMAP "${ART}"

!insertmacro MUI_PAGE_INSTFILES
!define MUI_FINISHPAGE_TITLE "Ready to warp."
!define MUI_FINISHPAGE_TEXT "C fires the blue portal.$\r$\nV fires the orange portal.$\r$\nFly in one, come out the other."
!define MUI_FINISHPAGE_SHOWREADME
!define MUI_FINISHPAGE_SHOWREADME_TEXT "Put a shortcut on my desktop"
!define MUI_FINISHPAGE_SHOWREADME_FUNCTION DesktopShortcut
!define MUI_FINISHPAGE_BUTTON "Done"
!define MUI_PAGE_CUSTOMFUNCTION_PRE NotInAnUpdate
!define MUI_PAGE_CUSTOMFUNCTION_SHOW WhichOnes
!insertmacro MUI_PAGE_FINISH
!insertmacro MUI_UNPAGE_CONFIRM
!insertmacro MUI_UNPAGE_INSTFILES
!insertmacro MUI_LANGUAGE English

Function .onInit
    ${GetParameters} $0
    ${GetOptions} $0 "/UPDATE=" $Update
    ${If} $Update <> 1
    ${AndIf} $Update <> 2
        StrCpy $Update ""
    ${Else}
        IntOp $Update $Update + 0
    ${EndIf}
FunctionEnd

Function NotInAnUpdate
    ${If} $Update != ""
        Abort
    ${EndIf}
FunctionEnd

Function .onInstSuccess
    ${If} $Update != ""
        HideWindow
        ReadEnvStr $0 WARPDRIVE_ARGS
        SetOutPath "$INSTDIR"
        Exec '"$INSTDIR\Descent $Update Warpdrive.exe" $0'
    ${EndIf}
FunctionEnd

; Its files can't be changed while one of them runs
!macro WAIT_UNTIL_CLOSED un
Function ${un}WaitUntilClosed
    StrCpy $3 0
    ${For} $1 1 3
        ${If} $1 = 3
            StrCpy $2 "${NAME}" ; what Descent 1's was called up to 0.3
        ${Else}
            StrCpy $2 "Descent $1 Warpdrive"
        ${EndIf}
        ${DoWhile} ${FileExists} "$INSTDIR\$2.exe"
            ClearErrors
            FileOpen $0 "$INSTDIR\$2.exe" a
            ${IfNot} ${Errors}
                FileClose $0
                ${ExitDo}
            ${EndIf}
            ${If} $Update != "" ; the game that started this is on its way out
            ${AndIf} $3 < 40
                IntOp $3 $3 + 1
                Sleep 250
                ${Continue}
            ${EndIf}
            MessageBox MB_RETRYCANCEL|MB_ICONINFORMATION "$2 is running. Close it, then click Retry." /SD IDCANCEL IDRETRY +2
            Quit
        ${Loop}
    ${Next}
FunctionEnd
!macroend
!insertmacro WAIT_UNTIL_CLOSED ""
!insertmacro WAIT_UNTIL_CLOSED "un."

Function LookForThem
    ExecWait '"$INSTDIR\${ONE}.exe" -have' $HaveOne
    ExecWait '"$INSTDIR\${TWO}.exe" -have' $HaveTwo
    ${If} $HaveOne <> 10
    ${AndIf} $HaveTwo <> 10
        StrCpy $HaveOne 10
        StrCpy $HaveTwo 10
    ${EndIf}
FunctionEnd

Function WhichOnes
    ${If} $HaveOne = 10
    ${AndIf} $HaveTwo = 10
        ${NSD_SetText} $mui.FinishPage.ShowReadme "Put shortcuts on my desktop"
    ${EndIf}
FunctionEnd

Function DesktopShortcut
    SetOutPath "$INSTDIR" ; where the shortcut starts the game
    ${If} $HaveOne = 10
        CreateShortcut "$DESKTOP\${ONE}.lnk" "$INSTDIR\${ONE}.exe" "-notitles"
    ${EndIf}
    ${If} $HaveTwo = 10
        CreateShortcut "$DESKTOP\${TWO}.lnk" "$INSTDIR\${TWO}.exe" "-notitles"
    ${EndIf}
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
    CreateDirectory "$INSTDIR\Descent 2\missions"
    SetOutPath "$INSTDIR"
    CreateShortcut "$SMPROGRAMS\${ONE}.lnk" "$INSTDIR\${ONE}.exe" "-notitles"
    CreateShortcut "$SMPROGRAMS\${TWO}.lnk" "$INSTDIR\${TWO}.exe" "-notitles"
    ; Up to 0.3 there was only Descent 1, called this
    Delete "$INSTDIR\${NAME}.exe"
    Delete "$SMPROGRAMS\${NAME}.lnk"
    Delete "$DESKTOP\${NAME}.lnk"
    Call LookForThem
    WriteUninstaller "$INSTDIR\Uninstall.exe"
    WriteRegStr HKCU "${UNINSTALL}" DisplayName "${NAME}"
    WriteRegStr HKCU "${UNINSTALL}" DisplayVersion "${VERSION}"
    WriteRegStr HKCU "${UNINSTALL}" DisplayIcon "$INSTDIR\Uninstall.exe"
    WriteRegStr HKCU "${UNINSTALL}" InstallLocation "$INSTDIR"
    WriteRegStr HKCU "${UNINSTALL}" UninstallString '"$INSTDIR\Uninstall.exe"'
    WriteRegDWORD HKCU "${UNINSTALL}" NoModify 1
    WriteRegDWORD HKCU "${UNINSTALL}" NoRepair 1
SectionEnd

; Takes away what it put there. Pilots, saved games and maps stay
Section Uninstall
    Call un.WaitUntilClosed
    Delete "$INSTDIR\${ONE}.exe"
    Delete "$INSTDIR\${TWO}.exe"
    Delete "$INSTDIR\*.dll"
    Delete "$INSTDIR\README.txt"
    Delete "$INSTDIR\licenses\*.txt"
    Delete "$INSTDIR\Uninstall.exe"
    Delete "$INSTDIR\gamelog.txt"
    Delete "$INSTDIR\descent.cfg"
    Delete "$INSTDIR\descent-folder.txt"
    Delete "$INSTDIR\Descent 2\gamelog.txt"
    Delete "$INSTDIR\Descent 2\descent.cfg"
    Delete "$INSTDIR\Descent 2\descent2-folder.txt"
    Delete "$DESKTOP\${ONE}.lnk"
    Delete "$DESKTOP\${TWO}.lnk"
    Delete "$SMPROGRAMS\${ONE}.lnk"
    Delete "$SMPROGRAMS\${TWO}.lnk"
    RMDir "$INSTDIR\licenses"
    RMDir "$INSTDIR\missions"
    RMDir "$INSTDIR\Descent 2\missions"
    RMDir "$INSTDIR\Descent 2"
    RMDir "$INSTDIR"
    DeleteRegKey HKCU "${UNINSTALL}"
SectionEnd
