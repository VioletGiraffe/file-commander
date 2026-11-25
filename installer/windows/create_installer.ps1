# Builds the app in release and packs it into the installer that setup.iss describes. Requires Inno Setup 6.
# Windows PowerShell 5.1 is enough; create_installer.bat starts this script, the execution policy being what it is.

$repositoryRoot = Split-Path (Split-Path $PSScriptRoot -Parent) -Parent

& (Join-Path $repositoryRoot 'scripts\build_app.ps1')
if ($LASTEXITCODE -ne 0) { exit $LASTEXITCODE }

& (Join-Path $PSScriptRoot 'deploy_app.ps1')
if ($LASTEXITCODE -ne 0) { exit $LASTEXITCODE }

& (Join-Path ${env:ProgramFiles(x86)} 'Inno Setup 6\iscc.exe') (Join-Path $PSScriptRoot 'setup.iss')
if ($LASTEXITCODE -ne 0) { exit 1 }
exit 0
