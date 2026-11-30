# ngPlayer MSIX for the Microsoft Store (unsigned: the Store signs it).
# Usage (Windows, Windows SDK + Python installed):
#   pwsh packaging/windows/msix/make-msix.ps1 -Tag v2.7.0 -SrcDir <unpacked ZIP>\ngPlayer -Out dist\ngPlayer-v2.7.0-windows-x64.msix
param(
  [Parameter(Mandatory)][string]$Tag,
  [Parameter(Mandatory)][string]$SrcDir,
  [Parameter(Mandatory)][string]$Out
)
$ErrorActionPreference = 'Stop'
$here = $PSScriptRoot
$root = Resolve-Path (Join-Path $here '..\..\..')

$stage = Join-Path ([IO.Path]::GetTempPath()) ("ngplayer-msix-" + [guid]::NewGuid())
New-Item -ItemType Directory -Path $stage | Out-Null
Copy-Item (Join-Path $SrcDir '*') $stage -Recurse
Copy-Item (Join-Path $here 'Assets') $stage -Recurse
python (Join-Path $root 'tools\gen_appx.py') $Tag (Join-Path $stage 'AppxManifest.xml')
if ($LASTEXITCODE -ne 0) { throw "gen_appx.py failed ($LASTEXITCODE)" }

$makeappx = Get-ChildItem "${env:ProgramFiles(x86)}\Windows Kits\10\bin\*\x64\makeappx.exe" |
  Sort-Object FullName -Descending | Select-Object -First 1
if (-not $makeappx) { throw 'makeappx.exe not found (Windows SDK)' }
New-Item -ItemType Directory -Force -Path (Split-Path -Parent $Out) | Out-Null
& $makeappx.FullName pack /o /d $stage /p $Out
if ($LASTEXITCODE -ne 0) { throw "makeappx failed ($LASTEXITCODE)" }
Remove-Item $stage -Recurse -Force
Write-Host $Out
