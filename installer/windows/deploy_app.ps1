# Assembles the release build and the Qt files it needs into binaries\64, laid out as setup.iss installs it. Requires a release build in bin\release.
# Windows PowerShell 5.1 is enough; deploy_app.bat starts this script, the execution policy being what it is.
# The Qt kit is found as Initialize-QtKit in scripts\private\qmake_build.ps1 describes.

$repositoryRoot = Split-Path (Split-Path $PSScriptRoot -Parent) -Parent
. (Join-Path $repositoryRoot 'scripts\private\qmake_build.ps1')
Initialize-QtKit

$built = Join-Path $repositoryRoot 'bin\release'
$deployment = Join-Path $PSScriptRoot 'binaries'
$binaries = Join-Path $deployment '64'

Remove-Item $deployment -Recurse -Force -ErrorAction SilentlyContinue
New-Item -ItemType Directory $binaries -ErrorAction Stop | Out-Null
# The terminal UI links only QtCore, which the app's deployment below includes
Copy-Item (Join-Path $built 'FileCommander.exe'), (Join-Path $built 'plugin_*.dll'), (Join-Path $built 'fcterm.exe') $binaries -ErrorAction Stop

$windeployqt = Join-Path $env:QT_ROOT_DIR 'bin\windeployqt.exe'
$deployedBinaries = @(Join-Path $binaries 'FileCommander.exe') + @(Get-ChildItem (Join-Path $binaries 'plugin_*.dll') | ForEach-Object FullName)
$path = $env:PATH
$env:PATH = Join-Path $env:QT_ROOT_DIR 'bin'
try
{
	foreach ($binary in $deployedBinaries)
	{
		& $windeployqt --dir $binaries --force --release --no-translations --no-system-d3d-compiler --no-opengl-sw $binary
		if ($LASTEXITCODE -ne 0) { exit 1 }
	}
}
finally { $env:PATH = $path }

# The MSVC runtime installer stays out of binaries\64: setup.iss runs it during setup instead of installing it
$redistributables = Join-Path $deployment 'vc_redist'
New-Item -ItemType Directory $redistributables -ErrorAction Stop | Out-Null
Move-Item (Join-Path $binaries 'vc_redist.x64.exe') $redistributables -ErrorAction Stop

Remove-Item (Join-Path $binaries '*') -Include 'opengl32sw.dll', 'd3dcompiler_*.dll', 'dx*compiler.dll', 'dxil.dll' -ErrorAction Stop
exit 0
