# Negative tests. Every tests/negative/*.fnc must be REJECTED by the compiler
# (non-zero exit), except runtime_bounds.fnc which must compile but abort at
# run time with a "fennec: ..." message from a generated runtime check.
$ErrorActionPreference = "Continue"

$root = Split-Path -Parent $MyInvocation.MyCommand.Path
$proj = Split-Path -Parent $root
$fennec = Join-Path $proj "fennec.exe"
$build = Join-Path $root "build\neg"

if (-not (Test-Path -LiteralPath $fennec)) {
    Write-Host "fennec.exe not found; run tests\run.ps1 first"
    exit 1
}

if (Test-Path -LiteralPath $build) { Remove-Item -LiteralPath $build -Recurse -Force }
New-Item -ItemType Directory -Path $build | Out-Null

$pass = 0
$fail = 0

Get-ChildItem -LiteralPath (Join-Path $root "negative") -Filter *.fnc | Sort-Object Name | ForEach-Object {
    $name = $_.BaseName
    $cfile = Join-Path $build "$name.c"

    if ($name -like "runtime_*") {
        $out = & $fennec $_.FullName $cfile 2>&1 | Out-String
        if ($LASTEXITCODE -ne 0) {
            Write-Host "FAIL $name (should compile): $out"
            $script:fail++
            return
        }
        $exe = Join-Path $build "$name.exe"
        gcc -std=c11 -Wall -Wextra $cfile -o $exe -lm 2>$null | Out-Null
        if ($LASTEXITCODE -ne 0) {
            Write-Host "FAIL $name (gcc failed)"
            $script:fail++
            return
        }
        $run = (& $exe 2>&1 | Out-String)
        if ($LASTEXITCODE -ne 0 -and $run -match "fennec:") {
            Write-Host "ok   $name (runtime check fired)"
            $script:pass++
        } else {
            Write-Host "FAIL $name (no runtime fault): $run"
            $script:fail++
        }
        return
    }

    & $fennec $_.FullName $cfile 2>$null | Out-Null
    if ($LASTEXITCODE -ne 0) {
        Write-Host "ok   $name (rejected)"
        $script:pass++
    } else {
        Write-Host "FAIL $name (compiler accepted invalid program)"
        $script:fail++
    }
}

Write-Host ""
Write-Host "$pass passed, $fail failed"
if ($fail -ne 0) { exit 1 }
exit 0

