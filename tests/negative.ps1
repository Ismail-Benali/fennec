# Negative tests. Every tests/negative/*.fnc must be REJECTED by the compiler
# (non-zero exit), except runtime_bounds.fnc which must compile but abort at
# run time with a "fennec: ..." message from a generated runtime check.
# Kernel-profile negative tests under tests/kernel_negative/*.fnxc must be
# rejected by `fennec lib ... --kernel`.
$ErrorActionPreference = "Continue"

$root = Split-Path -Parent $MyInvocation.MyCommand.Path
$proj = Split-Path -Parent $root
$exeExt = if ($env:OS -eq "Windows_NT") { ".exe" } else { "" }
$fennec = Join-Path $proj "fennec$exeExt"
$build = Join-Path $root "build/neg"
$hostcc = if ($env:FENNEC_HOST_CC) { $env:FENNEC_HOST_CC } else { "gcc" }

if (-not (Test-Path -LiteralPath $fennec)) {
    Write-Host "fennec$exeExt not found; run tests/run.ps1 first"
    exit 1
}

if (Test-Path -LiteralPath $build) { Remove-Item -LiteralPath $build -Recurse -Force }
New-Item -ItemType Directory -Path $build | Out-Null

$pass = 0
$fail = 0

$negs = Get-ChildItem -LiteralPath (Join-Path $root "negative") | Where-Object { $_.Extension -eq ".fnc" } | Sort-Object Name
foreach ($file in $negs) {
    $name = $file.BaseName
    $cfile = Join-Path $build ($name + ".c")

    if ($name -like "runtime_*") {
        $out = & $fennec $file.FullName $cfile 2>&1 | Out-String
        if ($LASTEXITCODE -ne 0) {
            Write-Host "FAIL $name (should compile): $out"
            $fail++
            continue
        }
        $exe = Join-Path $build ($name + $exeExt)
        & $hostcc -std=c11 -Wall -Wextra $cfile -o $exe -lm 2>$null | Out-Null
        if ($LASTEXITCODE -ne 0) {
            Write-Host "FAIL $name (gcc failed)"
            $fail++
            continue
        }
        $run = (& $exe 2>&1 | Out-String)
        if ($LASTEXITCODE -ne 0 -and $run -match "fennec:") {
            Write-Host "ok   $name (runtime check fired)"
            $pass++
        } else {
            Write-Host "FAIL $name (no runtime fault): $run"
            $fail++
        }
        continue
    }

    & $fennec $file.FullName $cfile 2>$null | Out-Null
    if ($LASTEXITCODE -ne 0) {
        Write-Host "ok   $name (rejected)"
        $pass++
    } else {
        Write-Host "FAIL $name (compiler accepted invalid program)"
        $fail++
    }
}

$kdir = Join-Path $root "kernel_negative"
if (Test-Path -LiteralPath $kdir) {
    $kn = Get-ChildItem -LiteralPath $kdir | Where-Object { $_.Extension -eq ".fnxc" } | Sort-Object Name
    foreach ($file in $kn) {
        $name = $file.BaseName
        $outlib = Join-Path $build ("kernel_" + $name + ".a")
        & $fennec lib $file.FullName -o $outlib --kernel 2>$null | Out-Null
        if ($LASTEXITCODE -ne 0) {
            Write-Host "ok   kernel_$name (rejected)"
            $pass++
        } else {
            Write-Host "FAIL kernel_$name (kernel profile accepted forbidden feature)"
            $fail++
        }
    }
}

$diagFile = Join-Path $build "diag.fnc"
$diagOut = Join-Path $build "diag.c"
Set-Content -LiteralPath $diagFile -Encoding Ascii -Value @(
    'func main() {',
    '    let x: int = "bad"',
    '}'
)
$diag = & $fennec $diagFile $diagOut 2>&1 | Out-String
if ($LASTEXITCODE -ne 0 -and $diag -match 'diag\.fnc:2:1: error:' -and
    $diag -match 'let x: int = "bad"' -and $diag -match '\|\s*\^') {
    Write-Host "ok   diag_excerpt (line, source and caret)"
    $pass++
} else {
    Write-Host "FAIL diag_excerpt (missing source excerpt or caret): $diag"
    $fail++
}

Write-Host ""
Write-Host "$pass passed, $fail failed"
if ($fail -ne 0) { exit 1 }
exit 0
