# Administrative extraction into the project only; does NOT install Mono system-wide.
$ErrorActionPreference = 'Stop'
$projectRoot = Split-Path -Parent $PSScriptRoot
$monoCache = Join-Path $projectRoot 'out/toolchains/mono'
$monoMsi = Join-Path $monoCache 'mono-6.12.0.206-x64-0.msi'
$monoDestination = Join-Path $monoCache 'extracted'
New-Item -ItemType Directory -Force -Path $monoCache | Out-Null
if (!(Test-Path -LiteralPath $monoMsi)) {
    Invoke-WebRequest -Uri 'https://download.mono-project.com/archive/6.12.0/windows-installer/mono-6.12.0.206-x64-0.msi' -OutFile $monoMsi
}
$signature = Get-AuthenticodeSignature -LiteralPath $monoMsi
if ($signature.Status -ne 'Valid') { throw 'Official Mono MSI signature is not valid' }
$process = Start-Process -FilePath 'msiexec.exe' -ArgumentList @('/a', ('"' + $monoMsi + '"'), '/qn', ('TARGETDIR="' + $monoDestination + '"')) -WindowStyle Hidden -Wait -PassThru
if ($process.ExitCode -ne 0) { throw "Mono extraction failed: $($process.ExitCode)" }
$monoRoot = Join-Path $monoDestination 'Mono'
if (!(Test-Path -LiteralPath (Join-Path $monoRoot 'include/mono-2.0/mono/jit/jit.h'))) { throw 'Extracted SDK is incomplete' }
Write-Output "Mono SDK: $monoRoot"
Write-Output 'Reconfigure/build RME to enable the optional embedded host.'
