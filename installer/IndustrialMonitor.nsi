; Installatore di Industrial Monitor. Si compila con: cmake --build --preset release --target installer
; Definizioni attese: VERSIONE, FILE (cartella con i file da installare), USCITA, SORGENTE (cartella installer).
; Con PROVA si ottiene un installatore senza privilegi e senza servizio, per i controlli automatici.
Unicode true
SetCompressor /SOLID lzma
!include MUI2.nsh
!include x64.nsh
!include WinVer.nsh
!include LogicLib.nsh
!include Sections.nsh

!define NOME "Industrial Monitor"
!define SERVIZIO "IndustrialMonitorServer"
!define CHIAVE "Software\IndustrialMonitor"
!define CHIAVE_DISINSTALLA "Software\Microsoft\Windows\CurrentVersion\Uninstall\IndustrialMonitor"

Name "${NOME}"
OutFile "${USCITA}"
BrandingText "${NOME} ${VERSIONE}"
VIProductVersion "${VERSIONE}.0"
VIAddVersionKey "ProductName" "${NOME}"
VIAddVersionKey "FileDescription" "Installazione di ${NOME}"
VIAddVersionKey "FileVersion" "${VERSIONE}"
VIAddVersionKey "LegalCopyright" ""
!ifdef PROVA
  RequestExecutionLevel user
!else
  RequestExecutionLevel admin
!endif

Var Dati        ; dati del programma, comuni agli utenti del PC
Var DatiServer  ; dati del server, riservati agli amministratori

!define MUI_ICON "${SORGENTE}\..\resources\icons\app.ico"
!define MUI_UNICON "${SORGENTE}\..\resources\icons\app.ico"
!define MUI_WELCOMEFINISHPAGE_BITMAP "${SORGENTE}\laterale.bmp"
!define MUI_ABORTWARNING
!define MUI_COMPONENTSPAGE_SMALLDESC
!define MUI_WELCOMEPAGE_TEXT "Questo programma installa ${NOME} ${VERSIONE}.$\r$\n$\r$\nSe è già installato viene aggiornato: configurazione, database e utenti restano com'erano.$\r$\n$\r$\nChiudere ${NOME} prima di continuare."
!define MUI_FINISHPAGE_RUN
!define MUI_FINISHPAGE_RUN_TEXT "Avvia ${NOME}"
!define MUI_FINISHPAGE_RUN_FUNCTION AvviaProgramma
!define MUI_PAGE_CUSTOMFUNCTION_SHOW MostraFine
!insertmacro MUI_PAGE_WELCOME
!insertmacro MUI_PAGE_COMPONENTS
!define MUI_PAGE_CUSTOMFUNCTION_LEAVE ControllaCartella
!insertmacro MUI_PAGE_DIRECTORY
!insertmacro MUI_PAGE_INSTFILES
!insertmacro MUI_PAGE_FINISH
!insertmacro MUI_UNPAGE_CONFIRM
!insertmacro MUI_UNPAGE_INSTFILES
!insertmacro MUI_LANGUAGE "Italian"

!macro CARTELLE
  SetShellVarContext all
  SetRegView 64
  !ifdef PROVA
    SetShellVarContext current
  !endif
  ReadEnvStr $R0 "ProgramData"
  StrCpy $Dati "$R0\IndustrialMonitor"
  StrCpy $DatiServer "$R0\IndustrialMonitorServer"
!macroend

; Un eseguibile in uso non si puo' sostituire: si chiede di chiuderlo.
!macro ATTENDI_CHIUSURA FILE_EXE DESCRIZIONE
  !define ID ${__LINE__}
  riprova_${ID}:
  ${If} ${FileExists} "$INSTDIR\${FILE_EXE}"
    ClearErrors
    FileOpen $0 "$INSTDIR\${FILE_EXE}" a
    ${If} ${Errors}
      MessageBox MB_RETRYCANCEL|MB_ICONEXCLAMATION "${DESCRIZIONE} è in uso. Chiuderlo e premere Riprova." /SD IDCANCEL IDRETRY riprova_${ID}
      SetErrorLevel 2
      Abort "${DESCRIZIONE} è in uso."
    ${EndIf}
    FileClose $0
  ${EndIf}
  !undef ID
!macroend

!macro ESEGUI COMANDO ERRORE
  nsExec::ExecToLog '${COMANDO}'
  Pop $0
  ${If} $0 != 0
    MessageBox MB_ICONSTOP "${ERRORE} (codice $0)" /SD IDOK
    SetErrorLevel 2
    Abort "${ERRORE}"
  ${EndIf}
!macroend

Section "-File comuni"
  !insertmacro ATTENDI_CHIUSURA "IndustrialMonitor.exe" "${NOME}"
  !ifndef PROVA
    nsExec::ExecToLog 'net stop ${SERVIZIO}'  ; senza effetto alla prima installazione
    Pop $0
  !endif
  !insertmacro ATTENDI_CHIUSURA "IndustrialMonitorServer.exe" "${NOME} Server"
  SetOutPath "$INSTDIR"
  File "${SORGENTE}\installato.txt"
  File "${FILE}\snap7.dll"
  SetOutPath "$INSTDIR\config"
  File "${FILE}\config\*.json"
  SetOutPath "$INSTDIR\resources"
  File /r "${FILE}\resources\*"
  SetOutPath "$INSTDIR\licenses"
  File /r "${FILE}\licenses\*"
  SetOutPath "$INSTDIR"
  WriteUninstaller "$INSTDIR\Disinstalla.exe"
  WriteRegStr SHCTX "${CHIAVE}" "Cartella" "$INSTDIR"
  WriteRegStr SHCTX "${CHIAVE_DISINSTALLA}" "DisplayName" "${NOME}"
  WriteRegStr SHCTX "${CHIAVE_DISINSTALLA}" "DisplayVersion" "${VERSIONE}"
  WriteRegStr SHCTX "${CHIAVE_DISINSTALLA}" "Publisher" "${NOME}"
  WriteRegStr SHCTX "${CHIAVE_DISINSTALLA}" "InstallLocation" "$INSTDIR"
  WriteRegStr SHCTX "${CHIAVE_DISINSTALLA}" "UninstallString" '"$INSTDIR\Disinstalla.exe"'
  WriteRegStr SHCTX "${CHIAVE_DISINSTALLA}" "QuietUninstallString" '"$INSTDIR\Disinstalla.exe" /S'
  WriteRegDWORD SHCTX "${CHIAVE_DISINSTALLA}" "NoModify" 1
  WriteRegDWORD SHCTX "${CHIAVE_DISINSTALLA}" "NoRepair" 1
SectionEnd

Section "Programma" SezProgramma
  SetOutPath "$INSTDIR"
  File "${FILE}\IndustrialMonitor.exe"
  WriteRegStr SHCTX "${CHIAVE_DISINSTALLA}" "DisplayIcon" "$INSTDIR\IndustrialMonitor.exe"
  ; Ogni utente del PC lavora sugli stessi dati: S-1-5-32-545 e' il gruppo Users.
  CreateDirectory "$Dati"
  !insertmacro ESEGUI 'icacls "$Dati" /grant "*S-1-5-32-545:(OI)(CI)M"' "Impossibile preparare la cartella $Dati"
  CreateDirectory "$SMPROGRAMS\${NOME}"
  CreateShortcut "$SMPROGRAMS\${NOME}\${NOME}.lnk" "$INSTDIR\IndustrialMonitor.exe"
  WriteRegDWORD SHCTX "${CHIAVE}" "Programma" 1
SectionEnd

Section "Icona sul desktop" SezDesktop
  ${If} ${SectionIsSelected} ${SezProgramma}
    CreateShortcut "$DESKTOP\${NOME}.lnk" "$INSTDIR\IndustrialMonitor.exe"
  ${EndIf}
SectionEnd

SectionGroup /e "Server per più PC" SezGruppo
Section /o "Server" SezServer
  SetOutPath "$INSTDIR"
  File "${FILE}\IndustrialMonitorServer.exe"
  File "${SORGENTE}\configura_server.cmd"
  CreateDirectory "$SMPROGRAMS\${NOME}"
  CreateShortcut "$SMPROGRAMS\${NOME}\Configura server.lnk" "$INSTDIR\configura_server.cmd" "" "$INSTDIR\IndustrialMonitorServer.exe"
  !ifndef PROVA
    ; Contiene password cifrate e chiave del certificato: solo SYSTEM, Administrators e il servizio (LocalService).
    CreateDirectory "$DatiServer"
    !insertmacro ESEGUI 'icacls "$DatiServer" /setowner "*S-1-5-32-544"' "Impossibile preparare la cartella $DatiServer"
    !insertmacro ESEGUI 'icacls "$DatiServer" /inheritance:r /grant:r "*S-1-5-18:(OI)(CI)F" "*S-1-5-32-544:(OI)(CI)F" "*S-1-5-19:(OI)(CI)M"' "Impossibile proteggere la cartella $DatiServer"
    nsExec::Exec 'sc query ${SERVIZIO}'
    Pop $0
    StrCpy $1 "config"
    ${If} $0 != 0
      StrCpy $1 "create"
    ${EndIf}
    !insertmacro ESEGUI 'sc $1 ${SERVIZIO} binPath= "\"$INSTDIR\IndustrialMonitorServer.exe\" --service" start= delayed-auto obj= "NT AUTHORITY\LocalService" DisplayName= "Industrial Monitor Server"' "Impossibile installare il servizio"
    nsExec::ExecToLog 'sc failure ${SERVIZIO} reset= 86400 actions= restart/60000'
    Pop $0
  !endif
  WriteRegDWORD SHCTX "${CHIAVE}" "Server" 1
SectionEnd

Section /o "Consenti i client nel firewall (rete locale)" SezFirewall
  !ifndef PROVA
  ${If} ${SectionIsSelected} ${SezServer}
    nsExec::Exec 'netsh advfirewall firewall delete rule name="${NOME} Server"'
    Pop $0
    !insertmacro ESEGUI 'netsh advfirewall firewall add rule name="${NOME} Server" dir=in action=allow protocol=TCP program="$INSTDIR\IndustrialMonitorServer.exe" remoteip=localsubnet profile=domain,private' "Impossibile aggiungere la regola del firewall"
  ${EndIf}
  !endif
SectionEnd
SectionGroupEnd

Section "-Avvio del server"
  !ifndef PROVA
  ${If} ${SectionIsSelected} ${SezServer}
    ${If} ${FileExists} "$DatiServer\data\users.db"
    ${OrIf} ${Silent}
      nsExec::ExecToLog 'net start ${SERVIZIO}'
      Pop $0
    ${Else}
      DetailPrint "Creazione dell'amministratore del server nella finestra che si è aperta..."
      ${DisableX64FSRedirection}
      ExecWait '"$SYSDIR\cmd.exe" /c ""$INSTDIR\configura_server.cmd""'
      ${EnableX64FSRedirection}
    ${EndIf}
  ${EndIf}
  !endif
SectionEnd

!insertmacro MUI_FUNCTION_DESCRIPTION_BEGIN
  !insertmacro MUI_DESCRIPTION_TEXT ${SezProgramma} "L'applicazione da usare su ogni PC, da sola o collegata a un server."
  !insertmacro MUI_DESCRIPTION_TEXT ${SezDesktop} "Collegamento per tutti gli utenti del PC."
  !insertmacro MUI_DESCRIPTION_TEXT ${SezGruppo} "Solo sul PC che raccoglie i dati per gli altri."
  !insertmacro MUI_DESCRIPTION_TEXT ${SezServer} "Servizio di Windows che parte con il PC. Al termine si crea il suo amministratore."
  !insertmacro MUI_DESCRIPTION_TEXT ${SezFirewall} "Permette ai PC della stessa rete, privata o di dominio, di collegarsi al server."
!insertmacro MUI_FUNCTION_DESCRIPTION_END

Function .onInit
  ${IfNot} ${RunningX64}
  ${OrIfNot} ${AtLeastWin10}
    MessageBox MB_ICONSTOP "${NOME} richiede Windows 10 o 11 a 64 bit." /SD IDOK
    Abort
  ${EndIf}
  !insertmacro CARTELLE
  ReadRegStr $0 SHCTX "${CHIAVE}" "Cartella"
  ${If} $INSTDIR == ""  ; altrimenti indicata con /D=
    StrCpy $INSTDIR "$PROGRAMFILES64\Industrial Monitor"
    ${If} $0 != ""
      StrCpy $INSTDIR $0
    ${EndIf}
  ${EndIf}
  ; Un aggiornamento parte dalle scelte precedenti; cio' che e' installato va aggiornato per intero.
  ReadRegDWORD $1 SHCTX "${CHIAVE}" "Server"
  ${If} $1 == 1
    IntOp $2 ${SF_SELECTED} | ${SF_RO}
    SectionSetFlags ${SezServer} $2
    ReadRegDWORD $3 SHCTX "${CHIAVE}" "Programma"
    ${If} $3 != 1
      !insertmacro UnselectSection ${SezProgramma}
      !insertmacro UnselectSection ${SezDesktop}
    ${EndIf}
  ${EndIf}
  ReadRegDWORD $1 SHCTX "${CHIAVE}" "Programma"
  ${If} $1 == 1
    IntOp $2 ${SF_SELECTED} | ${SF_RO}
    SectionSetFlags ${SezProgramma} $2
    ${IfNot} ${FileExists} "$DESKTOP\${NOME}.lnk"
      !insertmacro UnselectSection ${SezDesktop}
    ${EndIf}
  ${EndIf}
  ${If} ${Silent}
    Call CartellaValida
    Pop $0
    ${If} $0 != 1
      SetErrorLevel 2
      Abort
    ${EndIf}
  ${EndIf}
FunctionEnd

; 1 se la cartella e' vuota, nuova o contiene gia' il programma installato. Altrove si
; rischierebbe di sovrascrivere la configurazione di una copia portatile.
Function CartellaValida
  StrCpy $R1 1
  ${IfNot} ${FileExists} "$INSTDIR\installato.txt"
    FindFirst $R2 $R3 "$INSTDIR\*"
    ${DoWhile} $R3 != ""
      ${If} $R3 != "."
      ${AndIf} $R3 != ".."
        StrCpy $R1 0
      ${EndIf}
      FindNext $R2 $R3
    ${Loop}
    FindClose $R2
  ${EndIf}
  Push $R1
FunctionEnd

Function ControllaCartella
  Call CartellaValida
  Pop $0
  ${If} $0 != 1
    MessageBox MB_ICONEXCLAMATION "La cartella contiene già altri file. Sceglierne una vuota o nuova."
    Abort
  ${EndIf}
FunctionEnd

Function MostraFine
  ${IfNot} ${SectionIsSelected} ${SezProgramma}
    SendMessage $mui.FinishPage.Run ${BM_SETCHECK} ${BST_UNCHECKED} 0
    ShowWindow $mui.FinishPage.Run ${SW_HIDE}
  ${EndIf}
FunctionEnd

; Tramite Esplora risorse il programma parte senza i privilegi dell'installatore.
Function AvviaProgramma
  Exec '"$WINDIR\explorer.exe" "$INSTDIR\IndustrialMonitor.exe"'
FunctionEnd

Function un.onInit
  !insertmacro CARTELLE
FunctionEnd

Section "Uninstall"
  !insertmacro ATTENDI_CHIUSURA "IndustrialMonitor.exe" "${NOME}"
  !ifndef PROVA
    nsExec::ExecToLog 'net stop ${SERVIZIO}'
    Pop $0
  !endif
  !insertmacro ATTENDI_CHIUSURA "IndustrialMonitorServer.exe" "${NOME} Server"
  !ifndef PROVA
    nsExec::ExecToLog 'sc delete ${SERVIZIO}'
    Pop $0
    nsExec::Exec 'netsh advfirewall firewall delete rule name="${NOME} Server"'
    Pop $0
  !endif
  Delete "$INSTDIR\IndustrialMonitor.exe"
  Delete "$INSTDIR\IndustrialMonitorServer.exe"
  Delete "$INSTDIR\configura_server.cmd"
  Delete "$INSTDIR\snap7.dll"
  Delete "$INSTDIR\installato.txt"
  RMDir /r "$INSTDIR\config"
  RMDir /r "$INSTDIR\resources"
  RMDir /r "$INSTDIR\licenses"
  Delete "$INSTDIR\Disinstalla.exe"
  RMDir "$INSTDIR"
  Delete "$SMPROGRAMS\${NOME}\${NOME}.lnk"
  Delete "$SMPROGRAMS\${NOME}\Configura server.lnk"
  RMDir "$SMPROGRAMS\${NOME}"
  Delete "$DESKTOP\${NOME}.lnk"
  DeleteRegKey SHCTX "${CHIAVE_DISINSTALLA}"
  DeleteRegKey SHCTX "${CHIAVE}"
  ; I dati di produzione non si eliminano mai da soli.
  MessageBox MB_OK|MB_ICONINFORMATION "Programma rimosso. Configurazione, database e report restano in:$\r$\n$Dati$\r$\n$DatiServer$\r$\n$\r$\nSe non servono più, eliminare le cartelle a mano." /SD IDOK
SectionEnd
