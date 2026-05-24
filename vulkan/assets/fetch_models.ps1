# Fetch the CC0 test models used by the v1.0 mini-playable level.
# Source: github.com/alecjacobson/common-3d-test-models (public domain / CC0).
# Run from anywhere: pwsh vulkan/assets/fetch_models.ps1
$dir  = Split-Path -Parent $MyInvocation.MyCommand.Path
$base = "https://raw.githubusercontent.com/alecjacobson/common-3d-test-models/master/data"
foreach ($m in @("spot.obj", "suzanne.obj", "teapot.obj")) {
    try {
        Invoke-WebRequest -Uri "$base/$m" -OutFile (Join-Path $dir $m) -TimeoutSec 30 -ErrorAction Stop
        Write-Host "OK   $m"
    } catch {
        Write-Host "FAIL $m  $($_.Exception.Message)"
    }
}
