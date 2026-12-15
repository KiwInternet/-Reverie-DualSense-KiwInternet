param([Parameter(Mandatory=$true)][string]$ZigPath)
$ErrorActionPreference='Stop'
$zig=(Resolve-Path -LiteralPath $ZigPath).Path
Set-Location $PSScriptRoot
New-Item -ItemType Directory -Force -Path 'release/DualSense' | Out-Null
& $zig cc -target x86_64-windows-gnu -O2 -std=c11 -municode -Wall -Wextra -Werror -o release/DualSense/Build-Prompts.exe src/install_dualsense.c
if($LASTEXITCODE){throw 'Could not build the package generator'}
& "$env:WINDIR\Microsoft.NET\Framework64\v4.0.30319\csc.exe" /nologo /target:winexe /platform:x64 /optimize+ /out:release\Reverie-DualSense.exe src\Installer.cs
if($LASTEXITCODE){throw 'Could not build the installer'}
Copy-Item -LiteralPath src/vendor/LICENSE.txt -Destination release/DualSense/LICENSE.txt
