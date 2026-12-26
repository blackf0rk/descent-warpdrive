; The Windows installer. It asks nothing: it puts both games in the player's own folder (so no administrator prompt) and
; ends on one page that offers a shortcut on the desktop. The games find their own Descent (warpdrive/finddescent.c), and
; run with -have they say if they did: those get the shortcut, or both if neither did. tool/package-installer.sh runs this.
;
; A game that updates itself (warpdrive/update.c) runs it with /UPDATE=1, or 2 if it's Descent 2. Then it waits for the game
; to close, leaves out the last page and starts the game again, with what's in WARPDRIVE_ARGS.
;
; The new files are unpacked next to the old ones first, then replace them one by one, the games last. So wherever it's
; stopped there's a game to start, which offers the update again if it's the old one. If a file can't be replaced, or a new
; game can't be started, the old files are put back.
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
Var HadOld ; 1 if there was a version here already
Var Failed ; 1 if a file couldn't be replaced or a game couldn't be started

!define NEW "$INSTDIR\update\new"
!define OLD "$INSTDIR\update\old"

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

Function StartAgain
    ${If} $Update != ""
        HideWindow
        ReadEnvStr $0 WARPDRIVE_ARGS
        SetOutPath "$INSTDIR"
        Exec '"$INSTDIR\Descent $Update Warpdrive.exe" $0'
    ${EndIf}
FunctionEnd

Function .onInstSuccess
    Call StartAgain
FunctionEnd

; The new files couldn't be unpacked. Nothing else was done yet
Function .onInstFailed
    SetOutPath "$INSTDIR"
    RMDir /r "$INSTDIR\update"
    Call StartAgain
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

; Moves FROM to TO, over what's there, so there's always one of the two. Virus scanners keep new files open for a moment, so
; it tries for two seconds
!macro REPLACE FROM TO
    StrCpy $R0 "${FROM}"
    StrCpy $R1 "${TO}"
    ${For} $9 1 40
        System::Call 'kernel32::MoveFileExW(w R0, w R1, i 9) i .r8' ; 1 is over what's there, 8 is not to return before it's on the disk
        ${If} $8 <> 0
            ${ExitFor}
        ${EndIf}
        Sleep 50
    ${Next}
    ${If} $8 = 0
        StrCpy $Failed 1
    ${EndIf}
!macroend

; Puts the new files called $2 in the game's folder. OLD gets a copy of the ones they replace
Function PutNew
    ${Do}
        FindFirst $0 $1 "${NEW}\$2"
        FindClose $0
        ${If} $1 == ""
        ${OrIf} $Failed = 1
            ${ExitDo}
        ${EndIf}
        ${If} ${FileExists} "$INSTDIR\$1"
            StrCpy $HadOld 1
            ClearErrors
            CopyFiles /SILENT "$INSTDIR\$1" "${OLD}\$1"
            ${If} ${Errors}
                StrCpy $Failed 1
            ${EndIf}
        ${EndIf}
        ${If} $Failed <> 1
            !insertmacro REPLACE "${NEW}\$1" "$INSTDIR\$1"
        ${EndIf}
        ${If} $Failed = 1
            Delete "${OLD}\$1" ; it's still where it was
        ${EndIf}
    ${Loop}
FunctionEnd

; Puts the old files called $2 back
Function PutOld
    ${Do}
        FindFirst $0 $1 "${OLD}\$2"
        FindClose $0
        ${If} $1 == ""
        ${OrIf} $Failed = 1
            ${ExitDo}
        ${EndIf}
        !insertmacro REPLACE "${OLD}\$1" "$INSTDIR\$1"
    ${Loop}
FunctionEnd

Function GoBack
    StrCpy $Failed 0
    StrCpy $2 "*.dll"
    Call PutOld
    StrCpy $2 "*.exe"
    Call PutOld
    ${If} $Failed = 1
        MessageBox MB_OK|MB_ICONEXCLAMATION "The new version didn't work. Files of the old one are in$\r$\n${OLD}" /SD IDOK
        Quit
    ${EndIf}
    RMDir /r "$INSTDIR\update"
    MessageBox MB_OK|MB_ICONEXCLAMATION "The new version didn't work, so the old one is back." /SD IDOK
    Call StartAgain
    Quit
FunctionEnd

; Which game has its Descent? $0 is the program, and $1 what it says: 10 is yes. Less than 0 is a crash, or that it lacks a
; file, and it's -1 if it can't be started
Function Ask
    ${For} $9 1 40
        ClearErrors
        ExecWait '"$INSTDIR\$0.exe" -have' $1
        ${IfNot} ${Errors}
            ${ExitFor}
        ${EndIf}
        StrCpy $1 -1
        Sleep 50 ; that virus scanner again
    ${Next}
    ${If} $1 < 0
        StrCpy $Failed 1
    ${EndIf}
FunctionEnd

Function LookForThem
    StrCpy $0 "${ONE}"
    Call Ask
    StrCpy $HaveOne $1
    StrCpy $0 "${TWO}"
    Call Ask
    StrCpy $HaveTwo $1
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
    RMDir /r "$INSTDIR\update" ; from one that was stopped
    SetOutPath "${OLD}"
    SetOutPath "${NEW}"
    AllowSkipFiles off
    File "${FILES}/*.exe"
    File "${FILES}/*.dll"
    AllowSkipFiles on
    SetOutPath "$INSTDIR"
    StrCpy $2 "*.dll"
    Call PutNew
    StrCpy $2 "*.exe"
    Call PutNew
    ${If} $Failed <> 1
        Call LookForThem
    ${ElseIf} $HadOld <> 1
        RMDir /r "$INSTDIR\update"
        MessageBox MB_OK|MB_ICONEXCLAMATION "${NAME} can't be installed in$\r$\n$INSTDIR" /SD IDOK
        Quit
    ${EndIf}
    ${If} $Failed = 1
    ${AndIf} $HadOld = 1
        Call GoBack
    ${EndIf}
    RMDir /r "$INSTDIR\update"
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
    RMDir /r "$INSTDIR\update"
    RMDir "$INSTDIR\licenses"
    RMDir "$INSTDIR\missions"
    RMDir "$INSTDIR\Descent 2\missions"
    RMDir "$INSTDIR\Descent 2"
    RMDir "$INSTDIR"
    DeleteRegKey HKCU "${UNINSTALL}"
SectionEnd
