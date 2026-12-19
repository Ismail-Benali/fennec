# Fennec test runner (PowerShell). Compiles every tests/cases/*.fnc with the
# Fennec compiler, compiles the generated C, runs it and compares stdout with
# the matching .expected file. Exits 1 if anything fails.
$ErrorActionPreference = "Stop"

$root = Split-Path -Parent $MyInvocation.MyCommand.Path
$proj = Split-Path -Parent $root
$fennec = Join-Path $proj "fennec.exe"
$build = Join-Path $root "build"

if (-not (Test-Path -LiteralPath $fennec)) {
    Write-Host "fennec.exe not found; building the compiler..."
    Push-Location $proj
    gcc -std=c11 -O2 -Wall fennec_lexer.c fennec_parser.c fennec_semantic.c fennec_codegen.c fennec_compiler.c -o fennec.exe -lm
    $buildExit = $LASTEXITCODE
    Pop-Location
    if ($buildExit -ne 0) { Write-Host "compiler build failed"; exit 1 }
}

if (Test-Path -LiteralPath $build) { Remove-Item -LiteralPath $build -Recurse -Force }
New-Item -ItemType Directory -Path $build | Out-Null

function Normalize([string]$s) {
    if ($null -eq $s) { return "" }
    return ($s -replace "`r`n", "`n").TrimEnd("`n")
}

$pass = 0
$fail = 0

Get-ChildItem -LiteralPath (Join-Path $root "cases") -Filter *.fnc | Sort-Object Name | ForEach-Object {
    $name = [System.IO.Path]::GetFileNameWithoutExtension($_.Name)
    $src = $_.FullName
    $cfile = Join-Path $build "$name.c"
    $exe = Join-Path $build "$name.exe"
    $expectedFile = Join-Path $root "cases\$name.expected"

    if ($name -like "freestanding_*") { $out = & $fennec --freestanding $src $cfile 2>&1 } else { $out = & $fennec $src $cfile 2>&1 }
    if ($LASTEXITCODE -ne 0) {
        Write-Host "FAIL $name (fennec): $out"
        $script:fail++
        return
    }

    if ($name -like "freestanding_*") { $cc = gcc -std=c11 -Wall -Wextra -ffreestanding $cfile -o $exe -lm 2>&1 } else { $cc = gcc -std=c11 -Wall -Wextra $cfile -o $exe -lm 2>&1 }
    if ($LASTEXITCODE -ne 0) {
        Write-Host "FAIL $name (gcc): $cc"
        $script:fail++
        return
    }
    if ($cc) {
        Write-Host "FAIL $name (gcc warnings): $cc"
        $script:fail++
        return
    }

    $actual = Normalize (& $exe 2>&1 | Out-String)
    $expected = Normalize (Get-Content -LiteralPath $expectedFile -Raw)

    if ($actual -ne $expected) {
        Write-Host "FAIL $name (output mismatch)"
        Write-Host "  expected: '$expected'"
        Write-Host "  actual:   '$actual'"
        $script:fail++
    } else {
        Write-Host "ok   $name"
        $script:pass++
    }
}

Write-Host ""
Write-Host "$pass passed, $fail failed"
if ($fail -ne 0) { exit 1 }
exit 0

