# Fennec test runner (PowerShell). Compiles every tests/cases/*.fnc with the
# Fennec compiler, compiles the generated C, runs it and compares stdout with
# the matching .expected file. Exits 1 if anything fails.
$ErrorActionPreference = "Stop"

$root = Split-Path -Parent $MyInvocation.MyCommand.Path
$proj = Split-Path -Parent $root
$exeExt = if ($env:OS -eq "Windows_NT") { ".exe" } else { "" }
$fennec = Join-Path $proj "fennec$exeExt"
$build = Join-Path $root "build"

if (-not (Test-Path -LiteralPath $fennec)) {
    Write-Host "fennec$exeExt not found; building the compiler..."
    Push-Location $proj
    gcc -std=c11 -O2 -Wall fennec_lexer.c fennec_parser.c fennec_semantic.c fennec_codegen.c fennec_compiler.c -o "fennec$exeExt" -lm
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
    $exe = Join-Path $build "$name$exeExt"
    $expectedFile = Join-Path $root "cases/$name.expected"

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

# Static library build + C header + C-host <-> Fennec round trip.
$libsrc = Join-Path $root "lib/protocol.fnc"
$libhost = Join-Path $root "lib/host.c"
$libexpectedFile = Join-Path $root "lib/host.expected"
$libdir = Join-Path $build "lib"
New-Item -ItemType Directory -Path $libdir -Force | Out-Null
$libout = Join-Path $libdir "protocol.a"
$out = & $fennec lib $libsrc -o $libout 2>&1
if ($LASTEXITCODE -ne 0) {
    Write-Host "FAIL lib_static (fennec lib): $out"
    $fail++
} else {
    $libexe = Join-Path $libdir "host$exeExt"
    $cc = gcc -std=c11 -Wall -Wextra -I $libdir $libhost $libout -o $libexe -lm 2>&1
    if ($LASTEXITCODE -ne 0) {
        Write-Host "FAIL lib_static (gcc): $cc"
        $fail++
    } elseif ($cc) {
        Write-Host "FAIL lib_static (gcc warnings): $cc"
        $fail++
    } else {
        $actual = Normalize (& $libexe 2>&1 | Out-String)
        $expected = Normalize (Get-Content -LiteralPath $libexpectedFile -Raw)
        if ($actual -ne $expected) {
            Write-Host "FAIL lib_static (output mismatch)"
            Write-Host "  expected: '$expected'"
            Write-Host "  actual:   '$actual'"
            $fail++
        } else {
            Write-Host "ok   lib_static"
            $pass++
        }
    }
}

# Reference Modbus RTU/TCP component: C header + static library + fuzz harness.
$mbdir = Join-Path $build "fuzz_modbus"
New-Item -ItemType Directory -Path $mbdir -Force | Out-Null
$mbsrc = Join-Path $proj "lib/modbus.fncx"
$mbfuzz = Join-Path $root "modbus/fuzz.c"
$mbexp = Join-Path $root "modbus/fuzz.expected"
$mbout = Join-Path $mbdir "modbus.a"
$out = & $fennec lib $mbsrc -o $mbout 2>&1
if ($LASTEXITCODE -ne 0) {
    Write-Host "FAIL modbus_fuzz (fennec lib): $out"
    $fail++
} else {
    $mbexe = Join-Path $mbdir "fuzz$exeExt"
    $cc = gcc -std=c11 -O2 -Wall -Wextra -I $mbdir $mbfuzz $mbout -o $mbexe -lm 2>&1
    if ($LASTEXITCODE -ne 0) {
        Write-Host "FAIL modbus_fuzz (gcc): $cc"
        $fail++
    } elseif ($cc) {
        Write-Host "FAIL modbus_fuzz (gcc warnings): $cc"
        $fail++
    } else {
        $actual = Normalize (& $mbexe 200000 2>&1 | Out-String)
        $expected = Normalize (Get-Content -LiteralPath $mbexp -Raw)
        if ($actual -ne $expected) {
            Write-Host "FAIL modbus_fuzz (output mismatch)"
            Write-Host "  expected: '$expected'"
            Write-Host "  actual:   '$actual'"
            $fail++
        } else {
            Write-Host "ok   modbus_fuzz"
            $pass++
        }
    }
}

# Reference OTA/config TLV component: C header + static library + fuzz harness.
$otadir = Join-Path $build "fuzz_ota"
New-Item -ItemType Directory -Path $otadir -Force | Out-Null
$otasrc = Join-Path $proj "lib/ota.fncx"
$otafuzz = Join-Path $root "ota/fuzz.c"
$otaexp = Join-Path $root "ota/fuzz.expected"
$otaout = Join-Path $otadir "ota.a"
$out = & $fennec lib $otasrc -o $otaout 2>&1
if ($LASTEXITCODE -ne 0) {
    Write-Host "FAIL ota_fuzz (fennec lib): $out"
    $fail++
} else {
    $otaexe = Join-Path $otadir "fuzz$exeExt"
    $cc = gcc -std=c11 -O2 -Wall -Wextra -I $otadir $otafuzz $otaout -o $otaexe -lm 2>&1
    if ($LASTEXITCODE -ne 0) {
        Write-Host "FAIL ota_fuzz (gcc): $cc"
        $fail++
    } elseif ($cc) {
        Write-Host "FAIL ota_fuzz (gcc warnings): $cc"
        $fail++
    } else {
        $actual = Normalize (& $otaexe 200000 2>&1 | Out-String)
        $expected = Normalize (Get-Content -LiteralPath $otaexp -Raw)
        if ($actual -ne $expected) {
            Write-Host "FAIL ota_fuzz (output mismatch)"
            Write-Host "  expected: '$expected'"
            Write-Host "  actual:   '$actual'"
            $fail++
        } else {
            Write-Host "ok   ota_fuzz"
            $pass++
        }
    }
}

# Reference COBS/SLIP framing component: static library + deterministic fuzz.
$frmdir = Join-Path $build "fuzz_framing"
New-Item -ItemType Directory -Path $frmdir -Force | Out-Null
$frmsrc = Join-Path $proj "lib/framing.fncx"
$frmfuzz = Join-Path $root "framing/fuzz.c"
$frmexp = Join-Path $root "framing/fuzz.expected"
$frmout = Join-Path $frmdir "framing.a"
$out = & $fennec lib $frmsrc -o $frmout 2>&1
if ($LASTEXITCODE -ne 0) {
    Write-Host "FAIL framing_fuzz (fennec lib): $out"
    $fail++
} else {
    $frmexe = Join-Path $frmdir "fuzz$exeExt"
    $cc = gcc -std=c11 -O2 -Wall -Wextra -I $frmdir $frmfuzz $frmout -o $frmexe -lm 2>&1
    if ($LASTEXITCODE -ne 0) {
        Write-Host "FAIL framing_fuzz (gcc): $cc"
        $fail++
    } elseif ($cc) {
        Write-Host "FAIL framing_fuzz (gcc warnings): $cc"
        $fail++
    } else {
        $actual = Normalize (& $frmexe 200000 2>&1 | Out-String)
        $expected = Normalize (Get-Content -LiteralPath $frmexp -Raw)
        if ($actual -ne $expected) {
            Write-Host "FAIL framing_fuzz (output mismatch)"
            Write-Host "  expected: '$expected'"
            Write-Host "  actual:   '$actual'"
            $fail++
        } else {
            Write-Host "ok   framing_fuzz"
            $pass++
        }
    }
}

# Modbus TCP byte-stream reassembler: static library + deterministic fuzz.
$msdir = Join-Path $build "fuzz_modbus_stream"
New-Item -ItemType Directory -Path $msdir -Force | Out-Null
$mssrc = Join-Path $proj "lib/modbus_stream.fncx"
$msfuzz = Join-Path $root "modbus_stream/fuzz.c"
$msexp = Join-Path $root "modbus_stream/fuzz.expected"
$msout = Join-Path $msdir "modbus_stream.a"
$out = & $fennec lib $mssrc -o $msout 2>&1
if ($LASTEXITCODE -ne 0) {
    Write-Host "FAIL modbus_stream_fuzz (fennec lib): $out"
    $fail++
} else {
    $msexe = Join-Path $msdir "fuzz$exeExt"
    $cc = gcc -std=c11 -O2 -Wall -Wextra -I $msdir $msfuzz $msout -o $msexe -lm 2>&1
    if ($LASTEXITCODE -ne 0) {
        Write-Host "FAIL modbus_stream_fuzz (gcc): $cc"
        $fail++
    } elseif ($cc) {
        Write-Host "FAIL modbus_stream_fuzz (gcc warnings): $cc"
        $fail++
    } else {
        $actual = Normalize (& $msexe 2>&1 | Out-String)
        $expected = Normalize (Get-Content -LiteralPath $msexp -Raw)
        if ($actual -ne $expected) {
            Write-Host "FAIL modbus_stream_fuzz (output mismatch)"
            Write-Host "  expected: '$expected'"
            Write-Host "  actual:   '$actual'"
            $fail++
        } else {
            Write-Host "ok   modbus_stream_fuzz"
            $pass++
        }
    }
}

# Bare-metal cross-compilation + QEMU runs (Cortex-M3 and RV32).
# Toolchains are looked up on PATH, with the common MSYS2 install added as fallback.
foreach ($d in @("C:\msys64\mingw64\bin", "C:\msys64\ucrt64\bin")) {
    if (Test-Path -LiteralPath $d) { $env:Path = "$d;$env:Path" }
}
$crosssrc = Join-Path $root "targets/cross.fnc"
$crossexp = Join-Path $root "targets/cross.expected"
$crossdir = Join-Path $build "targets"
New-Item -ItemType Directory -Path $crossdir -Force | Out-Null
$crossCases = @(
    @{ name = "cross_cortex_m3"; target = "cortex-m3"; cc = "arm-none-eabi-gcc"; qemu = "qemu-system-arm";
       qargs = @("-M", "lm3s6965evb", "-display", "none", "-serial", "stdio", "-monitor", "none", "-semihosting-config", "enable=on,target=native") },
    @{ name = "cross_riscv32"; target = "riscv32"; cc = "riscv64-unknown-elf-gcc"; qemu = "qemu-system-riscv32";
       qargs = @("-M", "virt", "-bios", "none", "-display", "none", "-serial", "stdio", "-monitor", "none") }
)
foreach ($case in $crossCases) {
    if (-not (Get-Command $case.cc -ErrorAction SilentlyContinue)) {
        Write-Host "skip $($case.name) ($($case.cc) not found)"
        continue
    }
    if (-not (Get-Command $case.qemu -ErrorAction SilentlyContinue)) {
        Write-Host "skip $($case.name) ($($case.qemu) not found)"
        continue
    }
    $elf = Join-Path $crossdir ("cross-" + $case.target + ".elf")
    $out = & $fennec cross $crosssrc --target $case.target -o $elf 2>&1
    if ($LASTEXITCODE -ne 0) {
        Write-Host "FAIL $($case.name) (fennec cross): $out"
        $fail++
        continue
    }
    $qargs = @($case.qargs) + @("-kernel", $elf)
    $actual = Normalize (& $case.qemu @qargs 2>&1 | Out-String)
    $qexit = $LASTEXITCODE
    $expected = Normalize (Get-Content -LiteralPath $crossexp -Raw)
    if ($qexit -ne 0) {
        Write-Host "FAIL $($case.name) (qemu exit $qexit)"
        $fail++
    } elseif ($actual -ne $expected) {
        Write-Host "FAIL $($case.name) (output mismatch)"
        Write-Host "  expected: '$expected'"
        Write-Host "  actual:   '$actual'"
        $fail++
    } else {
        Write-Host "ok   $($case.name)"
        $pass++
    }
}

# Goal 3: minimal freestanding static libraries (--freestanding).
# Each library must compile cleanly with -ffreestanding, contain no libc or
# allocation/printf runtime unless requested, and drive a C host correctly.
$minimaldir = Join-Path $build "minimal"
New-Item -ItemType Directory -Path $minimaldir -Force | Out-Null
$minimalCases = @(
    @{ name = "minimal_modbus"; stem = "modbus"; src = (Join-Path $proj "lib/modbus.fncx");
       host = (Join-Path $root "minimal/modbus_host.c"); expected = (Join-Path $root "minimal/modbus.expected") },
    @{ name = "minimal_ota"; stem = "ota"; src = (Join-Path $proj "lib/ota.fncx");
       host = (Join-Path $root "minimal/ota_host.c"); expected = (Join-Path $root "minimal/ota.expected") },
    @{ name = "minimal_framing"; stem = "framing"; src = (Join-Path $proj "lib/framing.fncx");
       host = (Join-Path $root "framing/host.c"); expected = (Join-Path $root "framing/host.expected") },
    @{ name = "minimal_modbus_stream"; stem = "modbus_stream"; src = (Join-Path $proj "lib/modbus_stream.fncx");
       host = (Join-Path $root "modbus_stream/host.c"); expected = (Join-Path $root "modbus_stream/host.expected") }
)
foreach ($mc in $minimalCases) {
    $lib = Join-Path $minimaldir ($mc.stem + ".a")
    $cfile = Join-Path $minimaldir ($mc.stem + ".c")
    $hfile = Join-Path $minimaldir ($mc.stem + ".h")
    $out = & $fennec lib $mc.src -o $lib --freestanding 2>&1
    if ($LASTEXITCODE -ne 0) {
        Write-Host "FAIL $($mc.name) (fennec lib): $out"
        $fail++
        continue
    }
    $srcText = Get-Content -LiteralPath $cfile -Raw
    $bad = @()
    if (-not $srcText.Contains("Fennec minimal runtime")) { $bad += "missing minimal runtime marker" }
    foreach ($pat in @("#include <stdio.h>", "#include <stdlib.h>", "#include <string.h>",
                       "#include <math.h>", "#include <stdarg.h>", "__fennec_user_main",
                       "__fennec_entry", "__fennec_alloc", "__fennec_printf", "__fennec_b64",
                       "__fennec_arena_cleanup", "__fennec_read_file", "__fennec_str_concat",
                       "malloc(", "fopen(")) {
        if ($srcText.Contains($pat)) { $bad += "forbidden '$pat'" }
    }
    if ($bad.Count -gt 0) {
        Write-Host "FAIL $($mc.name) (generated C check): $($bad -join ', ')"
        $fail++
        continue
    }
    $obj = Join-Path $minimaldir ($mc.stem + ".o")
    $cc = gcc -std=c11 -O2 -Wall -Wextra -ffreestanding -c $cfile -o $obj 2>&1
    if ($LASTEXITCODE -ne 0 -or $cc) {
        Write-Host "FAIL $($mc.name) (generated C compile): $cc"
        $fail++
        continue
    }
    $exe = Join-Path $minimaldir ($mc.stem + "_host" + $exeExt)
    $cc = gcc -std=c11 -O2 -Wall -Wextra -I $minimaldir $mc.host $lib -o $exe -lm 2>&1
    if ($LASTEXITCODE -ne 0 -or $cc) {
        Write-Host "FAIL $($mc.name) (host compile): $cc"
        $fail++
        continue
    }
    $actual = Normalize (& $exe 2>&1 | Out-String)
    $expected = Normalize (Get-Content -LiteralPath $mc.expected -Raw)
    if ($actual -ne $expected) {
        Write-Host "FAIL $($mc.name) (output mismatch)"
        Write-Host "  expected: '$expected'"
        Write-Host "  actual:   '$actual'"
        $fail++
    } else {
        Write-Host "ok   $($mc.name)"
        $pass++
    }
}

# Kernel profile: library-only, no runtime services or libc fallbacks, weak
# fennec_kernel_panic hook only.
$kdir = Join-Path $build "kernel"
New-Item -ItemType Directory -Path $kdir -Force | Out-Null
$kernelCases = @(
    @{ name = "kernel_modbus"; stem = "modbus"; src = (Join-Path $proj "lib/modbus.fncx");
       host = (Join-Path $root "kernel/modbus_host.c"); expected = (Join-Path $root "minimal/modbus.expected") },
    @{ name = "kernel_ota"; stem = "ota"; src = (Join-Path $proj "lib/ota.fncx");
       host = (Join-Path $root "kernel/ota_host.c"); expected = (Join-Path $root "minimal/ota.expected") },
    @{ name = "kernel_atomics"; stem = "atomics"; src = (Join-Path $root "kernel/atomics.fncx");
       host = (Join-Path $root "kernel/atomics_host.c"); expected = (Join-Path $root "kernel/atomics.expected") },
    @{ name = "kernel_framing"; stem = "framing"; src = (Join-Path $proj "lib/framing.fncx");
       host = (Join-Path $root "framing/host.c"); expected = (Join-Path $root "framing/host.expected") },
    @{ name = "kernel_modbus_stream"; stem = "modbus_stream"; src = (Join-Path $proj "lib/modbus_stream.fncx");
       host = (Join-Path $root "modbus_stream/host.c"); expected = (Join-Path $root "modbus_stream/host.expected") }
)
foreach ($kc in $kernelCases) {
    $lib = Join-Path $kdir ($kc.stem + ".a")
    $cfile = Join-Path $kdir ($kc.stem + ".c")
    $hfile = Join-Path $kdir ($kc.stem + ".h")
    $out = & $fennec lib $kc.src -o $lib --kernel 2>&1
    if ($LASTEXITCODE -ne 0) {
        Write-Host "FAIL $($kc.name) (fennec lib --kernel): $out"
        $fail++
        continue
    }
    $srcText = Get-Content -LiteralPath $cfile -Raw
    $hdrText = Get-Content -LiteralPath $hfile -Raw
    $bad = @()
    if (-not $srcText.Contains("Fennec minimal runtime")) { $bad += "missing minimal runtime marker" }
    if (-not $srcText.Contains("fennec_kernel_panic")) { $bad += "missing weak panic hook" }
    if (-not $hdrText.Contains("fennec_kernel_panic")) { $bad += "header missing kernel panic hook" }
    if ($hdrText.Contains("fennec_set_panic_hook")) { $bad += "header exposes panic hook setter" }
    if ($hdrText.Contains("fennec_runtime_init") -or $hdrText.Contains("fennec_runtime_cleanup")) { $bad += "header exposes runtime lifecycle" }
    foreach ($pat in @("#include <stdio.h>", "#include <stdlib.h>", "#include <string.h>",
                       "#include <math.h>", "#include <stdarg.h>", "__fennec_user_main",
                       "__fennec_entry", "int main(", "_start", "__fennec_alloc", "__fennec_printf",
                       "__fennec_b64", "__fennec_arena_cleanup", "__fennec_read_file",
                       "__fennec_str_concat", "malloc(", "fopen(", "printf(", "fennec_set_panic_hook",
                       "fennec_runtime_init", "fennec_runtime_cleanup", "__fennec_set_panic")) {
        if ($srcText.Contains($pat)) { $bad += "forbidden '$pat'" }
    }
    if ($bad.Count -gt 0) {
        Write-Host "FAIL $($kc.name) (generated kernel check): $($bad -join ', ')"
        $fail++
        continue
    }
    $obj = Join-Path $kdir ($kc.stem + ".o")
    $cc = gcc -std=c11 -O2 -Wall -Wextra -ffreestanding -c $cfile -o $obj 2>&1
    if ($LASTEXITCODE -ne 0 -or $cc) {
        Write-Host "FAIL $($kc.name) (generated C compile): $cc"
        $fail++
        continue
    }
    $exe = Join-Path $kdir ($kc.stem + "_host" + $exeExt)
    $cc = gcc -std=c11 -O2 -Wall -Wextra -I $kdir $kc.host $lib -o $exe -lm 2>&1
    if ($LASTEXITCODE -ne 0 -or $cc) {
        Write-Host "FAIL $($kc.name) (host compile): $cc"
        $fail++
        continue
    }
    $actual = Normalize (& $exe 2>&1 | Out-String)
    $expected = Normalize (Get-Content -LiteralPath $kc.expected -Raw)
    if ($actual -ne $expected) {
        Write-Host "FAIL $($kc.name) (output mismatch)"
        Write-Host "  expected: '$expected'"
        Write-Host "  actual:   '$actual'"
        $fail++
    } else {
        Write-Host "ok   $($kc.name)"
        $pass++
    }
}

# Industrial C/Fennec gateway example: kernel-profile bridge library built
# from the framing, Modbus and stream components, called from a C host.
$ibdir = Join-Path $build "industrial_bridge"
New-Item -ItemType Directory -Path $ibdir -Force | Out-Null
$ibsrc = Join-Path $proj "examples/industrial_bridge/bridge.fncx"
$ibhost = Join-Path $root "industrial_bridge/host.c"
$ibexp = Join-Path $root "industrial_bridge/host.expected"
$iblib = Join-Path $ibdir "bridge.a"
$out = & $fennec lib $ibsrc -o $iblib --kernel 2>&1
if ($LASTEXITCODE -ne 0) {
    Write-Host "FAIL industrial_bridge (fennec lib): $out"
    $fail++
} else {
    $ibc = Join-Path $ibdir "bridge.c"
    $ibobj = Join-Path $ibdir "bridge.o"
    $cc = gcc -std=c11 -O2 -Wall -Wextra -ffreestanding -c $ibc -o $ibobj 2>&1
    if ($LASTEXITCODE -ne 0 -or $cc) {
        Write-Host "FAIL industrial_bridge (generated C): $cc"
        $fail++
    } else {
        $ibexe = Join-Path $ibdir "host$exeExt"
        $cc = gcc -std=c11 -O2 -Wall -Wextra -I $ibdir $ibhost $iblib -o $ibexe -lm 2>&1
        if ($LASTEXITCODE -ne 0 -or $cc) {
            Write-Host "FAIL industrial_bridge (host): $cc"
            $fail++
        } else {
            $actual = Normalize (& $ibexe 2>&1 | Out-String)
            $expected = Normalize (Get-Content -LiteralPath $ibexp -Raw)
            if ($actual -ne $expected) {
                Write-Host "FAIL industrial_bridge (output mismatch)"
                Write-Host "  expected: '$expected'"
                Write-Host "  actual:   '$actual'"
                $fail++
            } else {
                Write-Host "ok   industrial_bridge"
                $pass++
            }
        }
    }
}

# Realistic single-slave RS-485 Modbus RTU <-> Modbus TCP gateway state
# machine: explicit register map, mapping, retries, noise filtering and
# synthesized Modbus exception responses behind the C ABI.
$mgdir = Join-Path $build "modbus_gateway"
New-Item -ItemType Directory -Path $mgdir -Force | Out-Null
$mgsrc = Join-Path $proj "examples/modbus_gateway/gateway.fncx"
$mghost = Join-Path $root "modbus_gateway/host.c"
$mgexp = Join-Path $root "modbus_gateway/host.expected"
$mglib = Join-Path $mgdir "gateway.a"
$out = & $fennec lib $mgsrc -o $mglib --kernel 2>&1
if ($LASTEXITCODE -ne 0) {
    Write-Host "FAIL modbus_gateway (fennec lib): $out"
    $fail++
} else {
    $mgc = Join-Path $mgdir "gateway.c"
    $mgobj = Join-Path $mgdir "gateway.o"
    $cc = gcc -std=c11 -O2 -Wall -Wextra -ffreestanding -c $mgc -o $mgobj 2>&1
    if ($LASTEXITCODE -ne 0 -or $cc) {
        Write-Host "FAIL modbus_gateway (generated C): $cc"
        $fail++
    } else {
        $mgexe = Join-Path $mgdir "host$exeExt"
        $cc = gcc -std=c11 -O2 -Wall -Wextra -I $mgdir $mghost $mglib -o $mgexe -lm 2>&1
        if ($LASTEXITCODE -ne 0 -or $cc) {
            Write-Host "FAIL modbus_gateway (host): $cc"
            $fail++
        } else {
            $actual = Normalize (& $mgexe 2>&1 | Out-String)
            $expected = Normalize (Get-Content -LiteralPath $mgexp -Raw)
            if ($actual -ne $expected) {
                Write-Host "FAIL modbus_gateway (output mismatch)"
                Write-Host "  expected: '$expected'"
                Write-Host "  actual:   '$actual'"
                $fail++
            } else {
                Write-Host "ok   modbus_gateway"
                $pass++
            }
        }
    }
}

# Deterministic fuzz harness for the RS-485 Modbus RTU/TCP gateway state machine.
$mgfdir = Join-Path $build "fuzz_modbus_gateway"
New-Item -ItemType Directory -Path $mgfdir -Force | Out-Null
$mgflib = Join-Path $mgfdir "gateway.a"
$out = & $fennec lib $mgsrc -o $mgflib --kernel 2>&1
if ($LASTEXITCODE -ne 0) {
    Write-Host "FAIL modbus_gateway_fuzz (fennec lib): $out"
    $fail++
} else {
    $mgffuzz = Join-Path $root "modbus_gateway/fuzz.c"
    $mgfexp = Join-Path $root "modbus_gateway/fuzz.expected"
    $mgfexe = Join-Path $mgfdir "fuzz$exeExt"
    $cc = gcc -std=c11 -O2 -Wall -Wextra -I $mgfdir $mgffuzz $mgflib -o $mgfexe -lm 2>&1
    if ($LASTEXITCODE -ne 0 -or $cc) {
        Write-Host "FAIL modbus_gateway_fuzz (gcc): $cc"
        $fail++
    } else {
        $actual = Normalize (& $mgfexe 2>&1 | Out-String)
        $expected = Normalize (Get-Content -LiteralPath $mgfexp -Raw)
        if ($actual -ne $expected) {
            Write-Host "FAIL modbus_gateway_fuzz (output mismatch)"
            Write-Host "  expected: '$expected'"
            Write-Host "  actual:   '$actual'"
            $fail++
        } else {
            Write-Host "ok   modbus_gateway_fuzz"
            $pass++
        }
    }
}

# Streaming OTA/FOTA updater: header/payload state machine with incremental
# CRC-32, strict length limits and a C host owning payload storage.
$oudir = Join-Path $build "ota_updater"
New-Item -ItemType Directory -Path $oudir -Force | Out-Null
$ousrc = Join-Path $proj "examples/ota_updater/updater.fncx"
$ouhost = Join-Path $root "ota_updater/host.c"
$ouexp = Join-Path $root "ota_updater/host.expected"
$oulib = Join-Path $oudir "updater.a"
$out = & $fennec lib $ousrc -o $oulib --kernel 2>&1
if ($LASTEXITCODE -ne 0) {
    Write-Host "FAIL ota_updater (fennec lib): $out"
    $fail++
} else {
    $ouc = Join-Path $oudir "updater.c"
    $ouobj = Join-Path $oudir "updater.o"
    $cc = gcc -std=c11 -O2 -Wall -Wextra -ffreestanding -c $ouc -o $ouobj 2>&1
    if ($LASTEXITCODE -ne 0 -or $cc) {
        Write-Host "FAIL ota_updater (generated C): $cc"
        $fail++
    } else {
        $ouexe = Join-Path $oudir "host$exeExt"
        $cc = gcc -std=c11 -O2 -Wall -Wextra -I $oudir $ouhost $oulib -o $ouexe -lm 2>&1
        if ($LASTEXITCODE -ne 0 -or $cc) {
            Write-Host "FAIL ota_updater (host): $cc"
            $fail++
        } else {
            $actual = Normalize (& $ouexe 2>&1 | Out-String)
            $expected = Normalize (Get-Content -LiteralPath $ouexp -Raw)
            if ($actual -ne $expected) {
                Write-Host "FAIL ota_updater (output mismatch)"
                Write-Host "  expected: '$expected'"
                Write-Host "  actual:   '$actual'"
                $fail++
            } else {
                Write-Host "ok   ota_updater"
                $pass++
            }
        }
    }
}

# Deterministic fuzz harness for the streaming OTA updater state machine.
$oufdir = Join-Path $build "fuzz_ota_updater"
New-Item -ItemType Directory -Path $oufdir -Force | Out-Null
$ouflib = Join-Path $oufdir "updater.a"
$out = & $fennec lib $ousrc -o $ouflib --kernel 2>&1
if ($LASTEXITCODE -ne 0) {
    Write-Host "FAIL ota_updater_fuzz (fennec lib): $out"
    $fail++
} else {
    $ouffuzz = Join-Path $root "ota_updater/fuzz.c"
    $oufexp = Join-Path $root "ota_updater/fuzz.expected"
    $oufexe = Join-Path $oufdir "fuzz$exeExt"
    $cc = gcc -std=c11 -O2 -Wall -Wextra -I $oufdir $ouffuzz $ouflib -o $oufexe -lm 2>&1
    if ($LASTEXITCODE -ne 0 -or $cc) {
        Write-Host "FAIL ota_updater_fuzz (gcc): $cc"
        $fail++
    } else {
        $actual = Normalize (& $oufexe 2>&1 | Out-String)
        $expected = Normalize (Get-Content -LiteralPath $oufexp -Raw)
        if ($actual -ne $expected) {
            Write-Host "FAIL ota_updater_fuzz (output mismatch)"
            Write-Host "  expected: '$expected'"
            Write-Host "  actual:   '$actual'"
            $fail++
        } else {
            Write-Host "ok   ota_updater_fuzz"
            $pass++
        }
    }
}

Write-Host ""
Write-Host "$pass passed, $fail failed"
if ($fail -ne 0) { exit 1 }
exit 0

