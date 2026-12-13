$ErrorActionPreference = 'Continue'
$D = 'E:\Dev\PixShot\test'
$exe = "$D\PixShot.exe"
Set-Location $D
Remove-Item "$D\out" -Recurse -Force -ErrorAction SilentlyContinue
$null = New-Item -ItemType Directory "$D\out"
"--- selftest"
& $exe --selftest "$D\out" | Out-String
Get-ChildItem "$D\out" | % { "{0} {1}" -f $_.Name, $_.Length }
"--- shot (service session desktop)"
& $exe --shot "$D\out\shot.png" | Out-String
"--- GUI smoke"
$p = Start-Process $exe -PassThru
Start-Sleep 5
"alive: " + (-not $p.HasExited)
$w = Get-Process -Id $p.Id -ErrorAction SilentlyContinue
if ($w) { "mem MB: " + [int]($w.WorkingSet64 / 1MB); "handles: " + $w.HandleCount }
"--- second instance exits"
$q = Start-Process $exe -PassThru
Start-Sleep 2
"second exited: " + $q.HasExited
if (-not $p.HasExited) { $p | Stop-Process -Force }
Start-Sleep 1
"ini exists: " + (Test-Path "$D\PixShot.ini")
