Unicode true
!include "FileFunc.nsh"
Name "Kobalt Installer"
OutFile "${OUTPUT}"
RequestExecutionLevel user
SilentInstall silent
SetCompressor /SOLID lzma

Section
    InitPluginsDir
    SetOutPath "$PLUGINSDIR\Kobalt"
    ClearErrors
    File /r "${APPDIR}\*"
    IfErrors unpack_failed
    StrCpy $1 ""
    ${GetParameters} $2
    ${GetOptions} $2 "/SMOKE" $3
    IfErrors launch
    StrCpy $1 "--smoke-test"
  launch:
    ClearErrors
    ExecWait '"$OUTDIR\bin\Kobalt Installer.exe" $1' $0
    IfErrors launch_failed
    SetErrorLevel $0
    Goto done
  unpack_failed:
    MessageBox MB_OK|MB_ICONSTOP "Could not unpack Kobalt Installer." /SD IDOK
    SetErrorLevel 1
    Goto done
  launch_failed:
    MessageBox MB_OK|MB_ICONSTOP "Could not open Kobalt Installer." /SD IDOK
    SetErrorLevel 1
  done:
    SetOutPath "$TEMP"
SectionEnd
