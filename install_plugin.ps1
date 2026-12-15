param(
    [string]$PluginDirectory = "$env:ProgramData\aviutl2\Plugin\KillLogFinder",
    [string]$Python = ""
)
$ErrorActionPreference = 'Stop'
if (Get-Process aviutl2 -ErrorAction SilentlyContinue) { throw 'Close AviUtl2 before installing.' }
if (!$Python) { $Python = & py -3.11 -c 'import sys; print(sys.executable)' }
$Python = (Resolve-Path -LiteralPath $Python).Path
& $Python -I -B -c 'import sys; assert sys.version_info >= (3,10)'
if ($LASTEXITCODE -ne 0) { throw 'Python 3.10+ is required.' }
$ffmpeg = (Get-Command ffmpeg.exe -CommandType Application | Select-Object -First 1).Source
$ffprobe = (Get-Command ffprobe.exe -CommandType Application | Select-Object -First 1).Source
$binary = Join-Path $PSScriptRoot 'dist\KillLogFinder\KillLogFinder.aux2'
if (!(Test-Path -LiteralPath $binary)) { throw 'Download the release ZIP or run build_plugin.cmd first.' }
New-Item -ItemType Directory -Path $PluginDirectory -Force | Out-Null
foreach ($file in @($binary, "$PSScriptRoot\timeline.py", "$PSScriptRoot\LICENSE", "$PSScriptRoot\tools\sdk\license.txt")) {
    $name = Split-Path $file -Leaf
    if ($name -eq 'license.txt') { $name = 'SDK-LICENSE.txt' }
    Copy-Item -LiteralPath $file -Destination (Join-Path $PluginDirectory $name) -Force
}
$ini = "[KillLogFinder]`r`npython=$Python`r`nffmpeg=$ffmpeg`r`nffprobe=$ffprobe`r`n"
[IO.File]::WriteAllText((Join-Path $PluginDirectory 'KillLogFinder.ini'),$ini,[Text.Encoding]::Unicode)
Write-Host "Installed: $PluginDirectory"
