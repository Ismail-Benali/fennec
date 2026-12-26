# Fennec test runner (PowerShell). Compiles every tests/cases/*.fnc with the
# Fennec compiler, compiles the generated C, runs it and compares stdout with
# the matching .expected file. Exits 1 if anything fails.
$ErrorActionPreference = "Stop"

$root = Split-Path -Parent $MyInvocation.MyCommand.Path
$proj = Split-Path -Parent $root
$exeExt = if ($env:OS -eq "Windows_NT") { ".exe" } else { "" }
$fennec = Join-Path $proj "fennec$exeExt"
$build = Join-Path $root "build"
$hostcc = if ($env:FENNEC_HOST_CC) { $env:FENNEC_HOST_CC } else { "gcc" }

if (-not (Test-Path -LiteralPath $fennec)) {
    Write-Host "fennec$exeExt not found; building the compiler..."
    Push-Location $proj
    & $hostcc -std=c11 -O2 -Wall fennec_lexer.c fennec_parser.c fennec_semantic.c fennec_codegen.c fennec_compiler.c -o "fennec$exeExt" -lm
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

    if ($name -like "freestanding_*") { $cc = & $hostcc -std=c11 -Wall -Wextra -ffreestanding $cfile -o $exe -lm 2>&1 } else { $cc = & $hostcc -std=c11 -Wall -Wextra $cfile -o $exe -lm 2>&1 }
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

# Compile-only positive cases (for example, extern declarations without a host).
$okdir = Join-Path $root "compile_ok"
if (Test-Path -LiteralPath $okdir) {
    $okbuild = Join-Path $build "compile_ok"
    New-Item -ItemType Directory -Path $okbuild -Force | Out-Null
    foreach ($file in (Get-ChildItem -LiteralPath $okdir -Filter *.fnc | Sort-Object Name)) {
        $name = $file.BaseName
        $cfile = Join-Path $okbuild "$name.c"
        $obj = Join-Path $okbuild "$name.o"
        $out = & $fennec $file.FullName $cfile 2>&1
        if ($LASTEXITCODE -ne 0) {
            Write-Host "FAIL ok_$name (fennec): $out"
            $fail++
            continue
        }
        $cc = & $hostcc -std=c11 -Wall -Wextra -Werror -c $cfile -o $obj 2>&1
        if ($LASTEXITCODE -ne 0 -or $cc) {
            Write-Host "FAIL ok_$name (gcc): $cc"
            $fail++
            continue
        }
        Write-Host "ok   ok_$name"
        $pass++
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
    $cc = & $hostcc -std=c11 -Wall -Wextra -I $libdir $libhost $libout -o $libexe -lm 2>&1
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
    $cc = & $hostcc -std=c11 -O2 -Wall -Wextra -I $mbdir $mbfuzz $mbout -o $mbexe -lm 2>&1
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
    $cc = & $hostcc -std=c11 -O2 -Wall -Wextra -I $otadir $otafuzz $otaout -o $otaexe -lm 2>&1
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
    $cc = & $hostcc -std=c11 -O2 -Wall -Wextra -I $frmdir $frmfuzz $frmout -o $frmexe -lm 2>&1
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
    $cc = & $hostcc -std=c11 -O2 -Wall -Wextra -I $msdir $msfuzz $msout -o $msexe -lm 2>&1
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

# Architecture wrappers and external .S link tests.
# WFI wrappers are compiled and linked only; executing them needs a wake source.
$archdir = Join-Path $build "arch"
New-Item -ItemType Directory -Path $archdir -Force | Out-Null
$archCases = @(
    @{ name = "arch_arm"; target = "cortex-m3"; cc = "arm-none-eabi-gcc";
       flags = @("-mthumb", "-mcpu=cortex-m3"); qemu = "qemu-system-arm";
       qargs = @("-M", "lm3s6965evb", "-display", "none", "-serial", "stdio", "-monitor", "none", "-semihosting-config", "enable=on,target=native");
       run = "arch_arm/run.fnc"; wfi = "arch_arm/wfi.fnc"; runexp = "arch_arm/run.expected";
       ext = "asm_external/asm_add_arm.S"; extexp = "asm_external/app.expected" },
    @{ name = "arch_rv32"; target = "riscv32"; cc = "riscv64-unknown-elf-gcc";
       flags = @("-march=rv32i", "-mabi=ilp32"); qemu = "qemu-system-riscv32";
       qargs = @("-M", "virt", "-bios", "none", "-display", "none", "-serial", "stdio", "-monitor", "none");
       run = "arch_rv32/run.fnc"; wfi = "arch_rv32/wfi.fnc"; runexp = "arch_rv32/run.expected";
       ext = "asm_external/asm_add_rv32.S"; extexp = "asm_external/app.expected" }
)
foreach ($ac in $archCases) {
    if (-not (Get-Command $ac.cc -ErrorAction SilentlyContinue)) {
        Write-Host "skip $($ac.name) ($($ac.cc) not found)"
        continue
    }
    if (-not (Get-Command $ac.qemu -ErrorAction SilentlyContinue)) {
        Write-Host "skip $($ac.name) ($($ac.qemu) not found)"
        continue
    }
    $wfielf = Join-Path $archdir ($ac.name + "_wfi.elf")
    $out = & $fennec cross (Join-Path $root $ac.wfi) --target $ac.target -o $wfielf 2>&1
    if ($LASTEXITCODE -ne 0) {
        Write-Host "FAIL $($ac.name)_wfi (fennec cross): $out"
        $fail++
    } else {
        Write-Host "ok   $($ac.name)_wfi"
        $pass++
    }
    $elf = Join-Path $archdir ($ac.name + ".elf")
    $out = & $fennec cross (Join-Path $root $ac.run) --target $ac.target -o $elf 2>&1
    if ($LASTEXITCODE -ne 0) {
        Write-Host "FAIL $($ac.name) (fennec cross): $out"
        $fail++
    } else {
        $qargs = @($ac.qargs) + @("-kernel", $elf)
        $actual = Normalize (& $ac.qemu @qargs 2>&1 | Out-String)
        $qexit = $LASTEXITCODE
        $expected = Normalize (Get-Content -LiteralPath (Join-Path $root $ac.runexp) -Raw)
        if ($qexit -ne 0) {
            Write-Host "FAIL $($ac.name) (qemu exit $qexit)"
            $fail++
        } elseif ($actual -ne $expected) {
            Write-Host "FAIL $($ac.name) (output mismatch)"
            Write-Host "  expected: '$expected'"
            Write-Host "  actual:   '$actual'"
            $fail++
        } else {
            Write-Host "ok   $($ac.name)"
            $pass++
        }
    }
    $extc = Join-Path $archdir ($ac.name + "_asm_external.c")
    $out = & $fennec --freestanding (Join-Path $root "asm_external/app.fnc") $extc 2>&1
    if ($LASTEXITCODE -ne 0) {
        Write-Host "FAIL asm_external_$($ac.name) (fennec): $out"
        $fail++
        continue
    }
    $extelf = Join-Path $archdir ($ac.name + "_asm_external.elf")
    $tbase = Join-Path $proj ("targets/" + $ac.target)
    $ccArgs = @("-std=c11", "-O2", "-ffreestanding", "-nostdlib", "-ffunction-sections", "-fdata-sections") +
              @($ac.flags) +
              @("-Wl,--gc-sections", "-Wl,--no-warn-rwx-segments", ("-Wl,-T," + (Join-Path $tbase "link.ld")),
                "-o", $extelf, $extc, (Join-Path $root $ac.ext),
                (Join-Path $tbase "startup.S"), (Join-Path $tbase "support.c"), "-lgcc")
    $cc = & $ac.cc @ccArgs 2>&1
    if ($LASTEXITCODE -ne 0) {
        Write-Host "FAIL asm_external_$($ac.name) (link): $cc"
        $fail++
        continue
    }
    $qargs = @($ac.qargs) + @("-kernel", $extelf)
    $actual = Normalize (& $ac.qemu @qargs 2>&1 | Out-String)
    $qexit = $LASTEXITCODE
    $expected = Normalize (Get-Content -LiteralPath (Join-Path $root $ac.extexp) -Raw)
    if ($qexit -ne 0) {
        Write-Host "FAIL asm_external_$($ac.name) (qemu exit $qexit)"
        $fail++
    } elseif ($actual -ne $expected) {
        Write-Host "FAIL asm_external_$($ac.name) (output mismatch)"
        Write-Host "  expected: '$expected'"
        Write-Host "  actual:   '$actual'"
        $fail++
    } else {
        Write-Host "ok   asm_external_$($ac.name)"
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
       host = (Join-Path $root "modbus_stream/host.c"); expected = (Join-Path $root "modbus_stream/host.expected") },
    @{ name = "minimal_isotp"; stem = "isotp"; src = (Join-Path $proj "lib/isotp.fncx");
       host = (Join-Path $root "isotp/host.c"); expected = (Join-Path $root "isotp/host.expected") },
    @{ name = "minimal_sha256"; stem = "sha256"; src = (Join-Path $proj "lib/sha256.fncx");
       host = (Join-Path $root "sha256/host.c"); expected = (Join-Path $root "sha256/host.expected") }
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
    $cc = & $hostcc -std=c11 -O2 -Wall -Wextra -ffreestanding -c $cfile -o $obj 2>&1
    if ($LASTEXITCODE -ne 0 -or $cc) {
        Write-Host "FAIL $($mc.name) (generated C compile): $cc"
        $fail++
        continue
    }
    $exe = Join-Path $minimaldir ($mc.stem + "_host" + $exeExt)
    $cc = & $hostcc -std=c11 -O2 -Wall -Wextra -I $minimaldir $mc.host $lib -o $exe -lm 2>&1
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
       host = (Join-Path $root "modbus_stream/host.c"); expected = (Join-Path $root "modbus_stream/host.expected") },
    @{ name = "kernel_isotp"; stem = "isotp"; src = (Join-Path $proj "lib/isotp.fncx");
       host = (Join-Path $root "isotp/host.c"); expected = (Join-Path $root "isotp/host.expected") },
    @{ name = "kernel_sha256"; stem = "sha256"; src = (Join-Path $proj "lib/sha256.fncx");
       host = (Join-Path $root "sha256/host.c"); expected = (Join-Path $root "sha256/host.expected") },
    @{ name = "kernel_modbus_ascii"; stem = "modbus_ascii"; src = (Join-Path $proj "lib/modbus_ascii.fncx");
       host = (Join-Path $root "modbus_ascii/host.c"); expected = (Join-Path $root "modbus_ascii/host.expected") },
    @{ name = "kernel_crc"; stem = "crc"; src = (Join-Path $proj "lib/crc.fncx");
       host = (Join-Path $root "crc/host.c"); expected = (Join-Path $root "crc/host.expected") },
    @{ name = "kernel_bytes"; stem = "bytes"; src = (Join-Path $proj "lib/bytes.fncx");
       host = (Join-Path $root "bytes/host.c"); expected = (Join-Path $root "bytes/host.expected") }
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
    $cc = & $hostcc -std=c11 -O2 -Wall -Wextra -ffreestanding -c $cfile -o $obj 2>&1
    if ($LASTEXITCODE -ne 0 -or $cc) {
        Write-Host "FAIL $($kc.name) (generated C compile): $cc"
        $fail++
        continue
    }
    $exe = Join-Path $kdir ($kc.stem + "_host" + $exeExt)
    $cc = & $hostcc -std=c11 -O2 -Wall -Wextra -I $kdir $kc.host $lib -o $exe -lm 2>&1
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
    $cc = & $hostcc -std=c11 -O2 -Wall -Wextra -ffreestanding -c $ibc -o $ibobj 2>&1
    if ($LASTEXITCODE -ne 0 -or $cc) {
        Write-Host "FAIL industrial_bridge (generated C): $cc"
        $fail++
    } else {
        $ibexe = Join-Path $ibdir "host$exeExt"
        $cc = & $hostcc -std=c11 -O2 -Wall -Wextra -I $ibdir $ibhost $iblib -o $ibexe -lm 2>&1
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
    $cc = & $hostcc -std=c11 -O2 -Wall -Wextra -ffreestanding -c $mgc -o $mgobj 2>&1
    if ($LASTEXITCODE -ne 0 -or $cc) {
        Write-Host "FAIL modbus_gateway (generated C): $cc"
        $fail++
    } else {
        $mgexe = Join-Path $mgdir "host$exeExt"
        $cc = & $hostcc -std=c11 -O2 -Wall -Wextra -I $mgdir $mghost $mglib -o $mgexe -lm 2>&1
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

# Independent libmodbus C client interoperability check against the gateway.
# Skipped when the host C toolchain cannot find <modbus/modbus.h>.
$null | & $hostcc -E -x c -include modbus/modbus.h - > $null 2>&1
if ($LASTEXITCODE -eq 0) {
    $mgidir = Join-Path $build "modbus_gateway_interop"
    New-Item -ItemType Directory -Path $mgidir -Force | Out-Null
    $mgilib = Join-Path $mgidir "gateway.a"
    $mgiout = & $fennec lib $mgsrc -o $mgilib --kernel 2>&1
    if ($LASTEXITCODE -ne 0) {
        Write-Host "FAIL modbus_gateway_interop (fennec lib): $mgiout"
        $fail++
    } else {
        $mgihost = Join-Path $root "modbus_gateway_interop/host.c"
        $mgiexp = Join-Path $root "modbus_gateway_interop/host.expected"
        $mgiexe = Join-Path $mgidir "host$exeExt"
        if ($IsWindows -or $env:OS -eq "Windows_NT") {
            $mgilink = @("-lmodbus", "-lws2_32")
        } else {
            $mgilink = @("-lmodbus", "-pthread")
        }
        $cc = & $hostcc -std=c11 -O2 -Wall -Wextra -Werror -I $mgidir $mgihost $mgilib -o $mgiexe @mgilink 2>&1
        if ($LASTEXITCODE -ne 0 -or $cc) {
            Write-Host "FAIL modbus_gateway_interop (gcc): $cc"
            $fail++
        } else {
            $actual = Normalize (& $mgiexe 2>&1 | Out-String)
            $expected = Normalize (Get-Content -LiteralPath $mgiexp -Raw)
            if ($actual -ne $expected) {
                Write-Host "FAIL modbus_gateway_interop (output mismatch)"
                Write-Host "  expected: '$expected'"
                Write-Host "  actual:   '$actual'"
                $fail++
            } else {
                Write-Host "ok   modbus_gateway_interop"
                $pass++
            }
        }
    }
} else {
    Write-Host "skip modbus_gateway_interop (libmodbus header not found)"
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
    $cc = & $hostcc -std=c11 -O2 -Wall -Wextra -I $mgfdir $mgffuzz $mgflib -o $mgfexe -lm 2>&1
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
    $cc = & $hostcc -std=c11 -O2 -Wall -Wextra -ffreestanding -c $ouc -o $ouobj 2>&1
    if ($LASTEXITCODE -ne 0 -or $cc) {
        Write-Host "FAIL ota_updater (generated C): $cc"
        $fail++
    } else {
        $ouexe = Join-Path $oudir "host$exeExt"
        $cc = & $hostcc -std=c11 -O2 -Wall -Wextra -I $oudir $ouhost $oulib -o $ouexe -lm 2>&1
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
    $cc = & $hostcc -std=c11 -O2 -Wall -Wextra -I $oufdir $ouffuzz $ouflib -o $oufexe -lm 2>&1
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

# ISO-TP component: classic-CAN ISO 15765-2 framing, flow control and
# reassembly logic, allocation-free and kernel-profile only.
$isdir = Join-Path $build "isotp"
New-Item -ItemType Directory -Path $isdir -Force | Out-Null
$issrc = Join-Path $proj "lib/isotp.fncx"
$ishost = Join-Path $root "isotp/host.c"
$isexp = Join-Path $root "isotp/host.expected"
$islib = Join-Path $isdir "isotp.a"
$out = & $fennec lib $issrc -o $islib --kernel 2>&1
if ($LASTEXITCODE -ne 0) {
    Write-Host "FAIL isotp (fennec lib): $out"
    $fail++
} else {
    $isc = Join-Path $isdir "isotp.c"
    $isobj = Join-Path $isdir "isotp.o"
    $cc = & $hostcc -std=c11 -O2 -Wall -Wextra -ffreestanding -c $isc -o $isobj 2>&1
    if ($LASTEXITCODE -ne 0 -or $cc) {
        Write-Host "FAIL isotp (generated C): $cc"
        $fail++
    } else {
        $isexe = Join-Path $isdir "host$exeExt"
        $cc = & $hostcc -std=c11 -O2 -Wall -Wextra -I $isdir $ishost $islib -o $isexe -lm 2>&1
        if ($LASTEXITCODE -ne 0 -or $cc) {
            Write-Host "FAIL isotp (host): $cc"
            $fail++
        } else {
            $actual = Normalize (& $isexe 2>&1 | Out-String)
            $expected = Normalize (Get-Content -LiteralPath $isexp -Raw)
            if ($actual -ne $expected) {
                Write-Host "FAIL isotp (output mismatch)"
                Write-Host "  expected: '$expected'"
                Write-Host "  actual:   '$actual'"
                $fail++
            } else {
                Write-Host "ok   isotp"
                $pass++
            }
        }
    }
}

# Deterministic fuzz harness for ISO-TP transmit, flow control and receive.
$isfdir = Join-Path $build "fuzz_isotp"
New-Item -ItemType Directory -Path $isfdir -Force | Out-Null
$isflib = Join-Path $isfdir "isotp.a"
$out = & $fennec lib $issrc -o $isflib --kernel 2>&1
if ($LASTEXITCODE -ne 0) {
    Write-Host "FAIL isotp_fuzz (fennec lib): $out"
    $fail++
} else {
    $isfuzz = Join-Path $root "isotp/fuzz.c"
    $isfexp = Join-Path $root "isotp/fuzz.expected"
    $isfexe = Join-Path $isfdir "fuzz$exeExt"
    $cc = & $hostcc -std=c11 -O2 -Wall -Wextra -I $isfdir $isfuzz $isflib -o $isfexe -lm 2>&1
    if ($LASTEXITCODE -ne 0 -or $cc) {
        Write-Host "FAIL isotp_fuzz (gcc): $cc"
        $fail++
    } else {
        $actual = Normalize (& $isfexe 2>&1 | Out-String)
        $expected = Normalize (Get-Content -LiteralPath $isfexp -Raw)
        if ($actual -ne $expected) {
            Write-Host "FAIL isotp_fuzz (output mismatch)"
            Write-Host "  expected: '$expected'"
            Write-Host "  actual:   '$actual'"
            $fail++
        } else {
            Write-Host "ok   isotp_fuzz"
            $pass++
        }
    }
}

# Deterministic fuzz harness for classic and CAN FD ISO-TP framing.
$isfdfdir = Join-Path $build "fuzz_isotp_fd"
New-Item -ItemType Directory -Path $isfdfdir -Force | Out-Null
$isfdflib = Join-Path $isfdfdir "isotp.a"
$out = & $fennec lib $issrc -o $isfdflib --kernel 2>&1
if ($LASTEXITCODE -ne 0) {
    Write-Host "FAIL isotp_fd_fuzz (fennec lib): $out"
    $fail++
} else {
    $isfdfuzz = Join-Path $root "isotp/fuzz_fd.c"
    $isfdfexp = Join-Path $root "isotp/fuzz_fd.expected"
    $isfdfexe = Join-Path $isfdfdir "fuzz_fd$exeExt"
    $cc = & $hostcc -std=c11 -O2 -Wall -Wextra -I $isfdfdir $isfdfuzz $isfdflib -o $isfdfexe -lm 2>&1
    if ($LASTEXITCODE -ne 0 -or $cc) {
        Write-Host "FAIL isotp_fd_fuzz (gcc): $cc"
        $fail++
    } else {
        $actual = Normalize (& $isfdfexe 2>&1 | Out-String)
        $expected = Normalize (Get-Content -LiteralPath $isfdfexp -Raw)
        if ($actual -ne $expected) {
            Write-Host "FAIL isotp_fd_fuzz (output mismatch)"
            Write-Host "  expected: '$expected'"
            Write-Host "  actual:   '$actual'"
            $fail++
        } else {
            Write-Host "ok   isotp_fd_fuzz"
            $pass++
        }
    }
}

# Integrated OTA installer host example: dual-bank flash, persistent OtaAB
# records, boot selection, power-loss points, trial boot and rollback.
$oidir = Join-Path $build "ota_installer"
New-Item -ItemType Directory -Path $oidir -Force | Out-Null
$oisrc = Join-Path $proj "examples/ota_updater/updater.fncx"
$oihost = Join-Path $root "ota_installer/host.c"
$oiexp = Join-Path $root "ota_installer/host.expected"
$oilib = Join-Path $oidir "updater.a"
$out = & $fennec lib $oisrc -o $oilib --kernel 2>&1
if ($LASTEXITCODE -ne 0) {
    Write-Host "FAIL ota_installer (fennec lib): $out"
    $fail++
} else {
    $oic = Join-Path $oidir "updater.c"
    $oiobj = Join-Path $oidir "updater.o"
    $cc = & $hostcc -std=c11 -O2 -Wall -Wextra -ffreestanding -c $oic -o $oiobj 2>&1
    if ($LASTEXITCODE -ne 0 -or $cc) {
        Write-Host "FAIL ota_installer (generated C): $cc"
        $fail++
    } else {
        $oiexe = Join-Path $oidir "host$exeExt"
        $cc = & $hostcc -std=c11 -O2 -Wall -Wextra -I $oidir $oihost $oilib -o $oiexe -lm 2>&1
        if ($LASTEXITCODE -ne 0 -or $cc) {
            Write-Host "FAIL ota_installer (host): $cc"
            $fail++
        } else {
            $actual = Normalize (& $oiexe 2>&1 | Out-String)
            $expected = Normalize (Get-Content -LiteralPath $oiexp -Raw)
            if ($actual -ne $expected) {
                Write-Host "FAIL ota_installer (output mismatch)"
                Write-Host "  expected: '$expected'"
                Write-Host "  actual:   '$actual'"
                $fail++
            } else {
                Write-Host "ok   ota_installer"
                $pass++
            }
        }
    }
}

# Power-loss host for the NOR dual-bank journal and ota_boot_decide.
$oiplhost = Join-Path $root "ota_installer/powerloss.c"
$oipl_exp = Join-Path $root "ota_installer/powerloss.expected"
$oipl_exe = Join-Path $oidir "powerloss$exeExt"
$cc = & $hostcc -std=c11 -O2 -Wall -Wextra -I $oidir $oiplhost $oilib -o $oipl_exe -lm 2>&1
if ($LASTEXITCODE -ne 0 -or $cc) {
    Write-Host "FAIL ota_installer_powerloss (gcc): $cc"
    $fail++
} else {
    $actual = Normalize (& $oipl_exe 2>&1 | Out-String)
    $expected = Normalize (Get-Content -LiteralPath $oipl_exp -Raw)
    if ($actual -ne $expected) {
        Write-Host "FAIL ota_installer_powerloss (output mismatch)"
        Write-Host "  expected: '$expected'"
        Write-Host "  actual:   '$actual'"
        $fail++
    } else {
        Write-Host "ok   ota_installer_powerloss"
        $pass++
    }
}

# End-to-end OTA over ISO-TP: classic CAN + CAN FD links, flow control,
# COBS/SLIP framing, updater, policy validation and A/B staging.
$oi2dir = Join-Path $build "ota_isotp"
New-Item -ItemType Directory -Path $oi2dir -Force | Out-Null
$oi2src = Join-Path $proj "examples/ota_updater/updater.fncx"
$oi2isrc = Join-Path $proj "lib/isotp.fncx"
$oi2host = Join-Path $root "ota_isotp/host.c"
$oi2exp = Join-Path $root "ota_isotp/host.expected"
$oi2ilib = Join-Path $oi2dir "isotp.a"
$oi2ulib = Join-Path $oi2dir "updater.a"
$oi2out1 = & $fennec lib $oi2isrc -o $oi2ilib --kernel 2>&1
if ($LASTEXITCODE -ne 0) {
    Write-Host "FAIL ota_isotp (isotp lib): $oi2out1"
    $fail++
} else {
    $oi2out2 = & $fennec lib $oi2src -o $oi2ulib --kernel 2>&1
    if ($LASTEXITCODE -ne 0) {
        Write-Host "FAIL ota_isotp (updater lib): $oi2out2"
        $fail++
    } else {
        $oi2exe = Join-Path $oi2dir "host$exeExt"
        $cc = & $hostcc -std=c11 -O2 -Wall -Wextra -I $oi2dir $oi2host $oi2ilib $oi2ulib -o $oi2exe -lm 2>&1
        if ($LASTEXITCODE -ne 0 -or $cc) {
            Write-Host "FAIL ota_isotp (gcc): $cc"
            $fail++
        } else {
            $actual = Normalize (& $oi2exe 2>&1 | Out-String)
            $expected = Normalize (Get-Content -LiteralPath $oi2exp -Raw)
            if ($actual -ne $expected) {
                Write-Host "FAIL ota_isotp (output mismatch)"
                Write-Host "  expected: '$expected'"
                Write-Host "  actual:   '$actual'"
                $fail++
            } else {
                Write-Host "ok   ota_isotp"
                $pass++
            }
        }
    }
}

# Signed OTA policy verification over the kernel-profile OTA library.
$oadir = Join-Path $build "ota_auth"
New-Item -ItemType Directory -Path $oadir -Force | Out-Null
$oalib = Join-Path $oadir "ota.a"
$oaout = & $fennec lib (Join-Path $proj "lib/ota.fncx") -o $oalib --kernel 2>&1
if ($LASTEXITCODE -ne 0) {
    Write-Host "FAIL ota_auth (fennec lib): $oaout"
    $fail++
} else {
    $oaexe = Join-Path $oadir "host$exeExt"
    $cc = & $hostcc -std=c11 -O2 -Wall -Wextra -I $oadir (Join-Path $root "ota_auth/host.c") $oalib -o $oaexe -lm 2>&1
    if ($LASTEXITCODE -ne 0 -or $cc) {
        Write-Host "FAIL ota_auth (gcc): $cc"
        $fail++
    } else {
        $actual = Normalize (& $oaexe 2>&1 | Out-String)
        $expected = Normalize (Get-Content -LiteralPath (Join-Path $root "ota_auth/host.expected") -Raw)
        if ($actual -ne $expected) {
            Write-Host "FAIL ota_auth (output mismatch)"
            Write-Host "  expected: '$expected'"
            Write-Host "  actual:   '$actual'"
            $fail++
        } else {
            Write-Host "ok   ota_auth"
            $pass++
        }
    }
}

# Ed25519 signature verification over the kernel-profile crypto libraries.
$eddir = Join-Path $build "ed25519"
New-Item -ItemType Directory -Path $eddir -Force | Out-Null
$edlib = Join-Path $eddir "ed25519.a"
$edout = & $fennec lib (Join-Path $proj "lib/ed25519.fncx") -o $edlib --kernel 2>&1
if ($LASTEXITCODE -ne 0) {
    Write-Host "FAIL ed25519 (fennec lib): $edout"
    $fail++
} else {
    $edexe = Join-Path $eddir "host$exeExt"
    $cc = & $hostcc -std=c11 -O2 -Wall -Wextra -Werror -I $eddir (Join-Path $root "ed25519/host.c") $edlib -o $edexe 2>&1
    if ($LASTEXITCODE -ne 0 -or $cc) {
        Write-Host "FAIL ed25519 (gcc): $cc"
        $fail++
    } else {
        $actual = Normalize (& $edexe 2>&1 | Out-String)
        $expected = Normalize (Get-Content -LiteralPath (Join-Path $root "ed25519/host.expected") -Raw)
        if ($actual -ne $expected) {
            Write-Host "FAIL ed25519 (output mismatch)"
            Write-Host "  expected: '$expected'"
            Write-Host "  actual:   '$actual'"
            $fail++
        } else {
            Write-Host "ok   ed25519"
            $pass++
        }
    }
}

# Ed25519-signed OTA policy verification integrated with the OTA TLV library.
$oeadir = Join-Path $build "ota_ed25519"
New-Item -ItemType Directory -Path $oeadir -Force | Out-Null
$oealib = Join-Path $oeadir "ota_ed25519.a"
$oeaout = & $fennec lib (Join-Path $proj "lib/ota_ed25519.fncx") -o $oealib --kernel 2>&1
if ($LASTEXITCODE -ne 0) {
    Write-Host "FAIL ota_ed25519 (fennec lib): $oeaout"
    $fail++
} else {
    $oeaexe = Join-Path $oeadir "host$exeExt"
    $cc = & $hostcc -std=c11 -O2 -Wall -Wextra -Werror -I $oeadir (Join-Path $root "ota_ed25519/host.c") $oealib -o $oeaexe 2>&1
    if ($LASTEXITCODE -ne 0 -or $cc) {
        Write-Host "FAIL ota_ed25519 (gcc): $cc"
        $fail++
    } else {
        $actual = Normalize (& $oeaexe 2>&1 | Out-String)
        $expected = Normalize (Get-Content -LiteralPath (Join-Path $root "ota_ed25519/host.expected") -Raw)
        if ($actual -ne $expected) {
            Write-Host "FAIL ota_ed25519 (output mismatch)"
            Write-Host "  expected: '$expected'"
            Write-Host "  actual:   '$actual'"
            $fail++
        } else {
            Write-Host "ok   ota_ed25519"
            $pass++
        }
    }
}

# C ABI library round trip and `ffi` risk report.
$exdir = Join-Path $build "extern_abi"
New-Item -ItemType Directory -Path $exdir -Force | Out-Null
$exsrc = Join-Path $root "extern_abi/bridge.fncx"
$exlib = Join-Path $exdir "bridge.a"
$exout = & $fennec lib $exsrc -o $exlib 2>&1
if ($LASTEXITCODE -ne 0) {
    Write-Host "FAIL extern_abi (fennec lib): $exout"
    $fail++
} else {
    $exexe = Join-Path $exdir "host$exeExt"
    $cc = & $hostcc -std=c11 -Wall -Wextra -I $exdir (Join-Path $root "extern_abi/host.c") $exlib -o $exexe -lm 2>&1
    if ($LASTEXITCODE -ne 0 -or $cc) {
        Write-Host "FAIL extern_abi (gcc): $cc"
        $fail++
    } else {
        $actual = Normalize (& $exexe 2>&1 | Out-String)
        $expected = Normalize (Get-Content -LiteralPath (Join-Path $root "extern_abi/host.expected") -Raw)
        if ($actual -ne $expected) {
            Write-Host "FAIL extern_abi (output mismatch)"
            Write-Host "  expected: '$expected'"
            Write-Host "  actual:   '$actual'"
            $fail++
        } else {
            Write-Host "ok   extern_abi"
            $pass++
        }
    }
}

$ffiOut = & $fennec ffi $exsrc 2>&1 | Out-String
$ffiOk = ($LASTEXITCODE -eq 0) -and ($ffiOut -match 'ffi summary extern=3 export=6 structs=1 risky=8')
$ffiPrevEap = $ErrorActionPreference
$ErrorActionPreference = "Continue"
& $fennec ffi $exsrc --strict 2>$null | Out-Null
$ffiStrict = $LASTEXITCODE
$ErrorActionPreference = $ffiPrevEap
if ($ffiOk -and $ffiStrict -ne 0) {
    Write-Host "ok   ffi_report"
    $pass++
} else {
    Write-Host "FAIL ffi_report (summary or --strict exit code)"
    $fail++
}

# Modbus ASCII: hex framing with LRC, C host and deterministic fuzz harness.
$madir = Join-Path $build "modbus_ascii"
New-Item -ItemType Directory -Path $madir -Force | Out-Null
$masrc = Join-Path $proj "lib/modbus_ascii.fncx"
$malib = Join-Path $madir "modbus_ascii.a"
$out = & $fennec lib $masrc -o $malib --kernel 2>&1
if ($LASTEXITCODE -ne 0) {
    Write-Host "FAIL modbus_ascii (fennec lib): $out"
    $fail++
} else {
    $maexe = Join-Path $madir "host$exeExt"
    $cc = & $hostcc -std=c11 -O2 -Wall -Wextra -I $madir (Join-Path $root "modbus_ascii/host.c") $malib -o $maexe -lm 2>&1
    if ($LASTEXITCODE -ne 0 -or $cc) {
        Write-Host "FAIL modbus_ascii (host compile): $cc"
        $fail++
    } else {
        $actual = Normalize (& $maexe 2>&1 | Out-String)
        $expected = Normalize (Get-Content -LiteralPath (Join-Path $root "modbus_ascii/host.expected") -Raw)
        if ($actual -ne $expected) {
            Write-Host "FAIL modbus_ascii (output mismatch)"
            Write-Host "  expected: '$expected'"
            Write-Host "  actual:   '$actual'"
            $fail++
        } else {
            Write-Host "ok   modbus_ascii"
            $pass++
        }
    }
    $mafexe = Join-Path $madir "fuzz$exeExt"
    $cc = & $hostcc -std=c11 -O2 -Wall -Wextra -I $madir (Join-Path $root "modbus_ascii/fuzz.c") $malib -o $mafexe -lm 2>&1
    if ($LASTEXITCODE -ne 0 -or $cc) {
        Write-Host "FAIL modbus_ascii_fuzz (compile): $cc"
        $fail++
    } else {
        $actual = Normalize (& $mafexe 2>&1 | Out-String)
        $expected = Normalize (Get-Content -LiteralPath (Join-Path $root "modbus_ascii/fuzz.expected") -Raw)
        if ($actual -ne $expected) {
            Write-Host "FAIL modbus_ascii_fuzz (output mismatch)"
            Write-Host "  expected: '$expected'"
            Write-Host "  actual:   '$actual'"
            $fail++
        } else {
            Write-Host "ok   modbus_ascii_fuzz"
            $pass++
        }
    }
}
# Runtime/FFI safety: malformed C-supplied slices must fail through the panic
# hook or be handled, never read or write outside the supplied bounds.
$rsdir = Join-Path $build "runtime_safety"
New-Item -ItemType Directory -Path $rsdir -Force | Out-Null
$rslib = Join-Path $rsdir "probe.a"
$out = & $fennec lib (Join-Path $root "runtime_safety/probe.fncx") -o $rslib 2>&1
if ($LASTEXITCODE -ne 0) {
    Write-Host "FAIL runtime_safety (fennec lib): $out"
    $fail++
} else {
    $rsexe = Join-Path $rsdir "host$exeExt"
    $cc = & $hostcc -std=c11 -O2 -Wall -Wextra -I $rsdir (Join-Path $root "runtime_safety/host.c") $rslib -o $rsexe -lm 2>&1
    if ($LASTEXITCODE -ne 0 -or $cc) {
        Write-Host "FAIL runtime_safety (host compile): $cc"
        $fail++
    } else {
        $actual = Normalize (& $rsexe 2>&1 | Out-String)
        $expected = Normalize (Get-Content -LiteralPath (Join-Path $root "runtime_safety/host.expected") -Raw)
        if ($actual -ne $expected) {
            Write-Host "FAIL runtime_safety (output mismatch)"
            Write-Host "  expected: '$expected'"
            Write-Host "  actual:   '$actual'"
            $fail++
        } else {
            Write-Host "ok   runtime_safety"
            $pass++
        }
    }
}

# External Cortex-M3 project: own startup, linker and BSP, linked against
# generated kernel libraries and run under QEMU.
if (-not (Get-Command arm-none-eabi-gcc -ErrorAction SilentlyContinue)) {
    Write-Host "skip cortex_m_app (arm-none-eabi-gcc not found)"
} elseif (-not (Get-Command qemu-system-arm -ErrorAction SilentlyContinue)) {
    Write-Host "skip cortex_m_app (qemu-system-arm not found)"
} else {
    $cappsrc = Join-Path $proj "examples/cortex_m_app"
    $cappdir = Join-Path $build "cortex_m_app"
    New-Item -ItemType Directory -Path $cappdir -Force | Out-Null
    $g1 = Join-Path $cappdir "gateway.a"
    $g2 = Join-Path $cappdir "updater.a"
    Push-Location $proj
    $caplog1 = & $fennec lib examples/modbus_gateway/gateway.fncx -o $g1 --kernel 2>&1
    $cappret1 = $LASTEXITCODE
    $caplog2 = & $fennec lib examples/ota_updater/updater.fncx -o $g2 --kernel 2>&1
    $cappret2 = $LASTEXITCODE
    Pop-Location
    if ($cappret1 -ne 0 -or $cappret2 -ne 0) {
        Write-Host "FAIL cortex_m_app (fennec lib): $caplog1 $caplog2"
        $fail++
    } else {
        $caplog = ""
        $capok = $true
        $capflags = @(
            "-std=c11", "-O2", "-ffreestanding", "-Wall", "-Wextra", "-Werror",
            "-Wshadow", "-Wconversion", "-Wsign-conversion", "-Wstrict-prototypes",
            "-Wmissing-prototypes", "-mthumb", "-mcpu=cortex-m3",
            "-ffunction-sections", "-fdata-sections",
            ("-I" + $cappdir),
            ("-I" + (Join-Path $cappsrc "include")),
            ("-I" + (Join-Path $cappsrc "bsp"))
        )
        $capsrcs = @(
            @{ src = (Join-Path $cappsrc "main.c"); obj = (Join-Path $cappdir "main.o") },
            @{ src = (Join-Path $cappdir "gateway.c"); obj = (Join-Path $cappdir "gateway.o") },
            @{ src = (Join-Path $cappdir "updater.c"); obj = (Join-Path $cappdir "updater.o") },
            @{ src = (Join-Path $cappsrc "bsp/bsp.c"); obj = (Join-Path $cappdir "bsp.o") },
            @{ src = (Join-Path $cappsrc "bsp/startup.S"); obj = (Join-Path $cappdir "startup.o") }
        )
        $capobjs = @()
        foreach ($item in $capsrcs) {
            $caplog = & arm-none-eabi-gcc @capflags -c $item.src -o $item.obj 2>&1
            if ($LASTEXITCODE -ne 0 -or $caplog) {
                Write-Host "FAIL cortex_m_app (compile $($item.src)): $caplog"
                $capok = $false
                break
            }
            $capobjs += $item.obj
        }
        $capelf = Join-Path $cappdir "app.elf"
        if ($capok) {
            $caplog = & arm-none-eabi-gcc @capflags @capobjs -nostdlib "-Wl,--gc-sections" "-Wl,--no-warn-rwx-segments" ("-Wl,-T," + (Join-Path $cappsrc "bsp/linker.ld")) "-lgcc" -o $capelf 2>&1
            if ($LASTEXITCODE -ne 0 -or $caplog) {
                Write-Host "FAIL cortex_m_app (link): $caplog"
                $capok = $false
            }
        }
        if ($capok) {
            $capqargs = @("-M", "lm3s6965evb", "-display", "none", "-serial", "stdio", "-monitor", "none", "-semihosting-config", "enable=on,target=native", "-kernel", $capelf)
            $actual = Normalize (& qemu-system-arm @capqargs 2>&1 | Out-String)
            $qexit = $LASTEXITCODE
            $expected = Normalize (Get-Content -LiteralPath (Join-Path $cappsrc "expected.txt") -Raw)
            if ($qexit -ne 0) {
                Write-Host "FAIL cortex_m_app (qemu exit $qexit)"
                $fail++
            } elseif ($actual -ne $expected) {
                Write-Host "FAIL cortex_m_app (output mismatch)"
                Write-Host "  expected: '$expected'"
                Write-Host "  actual:   '$actual'"
                $fail++
            } else {
                Write-Host "ok   cortex_m_app"
                $pass++
            }
        } else {
            $fail++
        }
    }
}

# External Cortex-M3 secure OTA project: signed Ed25519 OTA policy over
# ISO-TP + COBS/SLIP + streaming updater, with OtaAB/OtaBoot power-loss
# byte cuts, trial rollback and rollback-floor enforcement under QEMU.
if (-not (Get-Command arm-none-eabi-gcc -ErrorAction SilentlyContinue)) {
    Write-Host "skip cortex_m_ota (arm-none-eabi-gcc not found)"
} elseif (-not (Get-Command qemu-system-arm -ErrorAction SilentlyContinue)) {
    Write-Host "skip cortex_m_ota (qemu-system-arm not found)"
} else {
    $cotasrc = Join-Path $proj "examples/cortex_m_ota"
    $cotadir = Join-Path $build "cortex_m_ota"
    New-Item -ItemType Directory -Path $cotadir -Force | Out-Null
    $cotalib = Join-Path $cotadir "secure_ota.a"
    Push-Location $proj
    $cotalog = & $fennec lib examples/cortex_m_ota/secure_ota.fncx -o $cotalib --kernel 2>&1
    $cotaret = $LASTEXITCODE
    Pop-Location
    if ($cotaret -ne 0) {
        Write-Host "FAIL cortex_m_ota (fennec lib): $cotalog"
        $fail++
    } else {
        $cotalog = ""
        $cotaok = $true
        $cotaflags = @(
            "-std=c11", "-O2", "-ffreestanding", "-Wall", "-Wextra", "-Werror",
            "-Wshadow", "-Wconversion", "-Wsign-conversion", "-Wstrict-prototypes",
            "-Wmissing-prototypes", "-mthumb", "-mcpu=cortex-m3",
            "-ffunction-sections", "-fdata-sections",
            ("-I" + $cotadir),
            ("-I" + (Join-Path $cotasrc "include")),
            ("-I" + (Join-Path $cotasrc "bsp"))
        )
        $cotasrcs = @(
            @{ src = (Join-Path $cotasrc "main.c"); obj = (Join-Path $cotadir "main.o") },
            @{ src = (Join-Path $cotadir "secure_ota.c"); obj = (Join-Path $cotadir "secure_ota.o") },
            @{ src = (Join-Path $cotasrc "bsp/bsp.c"); obj = (Join-Path $cotadir "bsp.o") },
            @{ src = (Join-Path $cotasrc "bsp/startup.S"); obj = (Join-Path $cotadir "startup.o") }
        )
        $cotaobjs = @()
        foreach ($item in $cotasrcs) {
            $cotalog = & arm-none-eabi-gcc @cotaflags -c $item.src -o $item.obj 2>&1
            if ($LASTEXITCODE -ne 0 -or $cotalog) {
                Write-Host "FAIL cortex_m_ota (compile $($item.src)): $cotalog"
                $cotaok = $false
                break
            }
            $cotaobjs += $item.obj
        }
        $cotaelf = Join-Path $cotadir "app.elf"
        if ($cotaok) {
            $cotalog = & arm-none-eabi-gcc @cotaflags @cotaobjs -nostdlib "-Wl,--gc-sections" "-Wl,--no-warn-rwx-segments" ("-Wl,-T," + (Join-Path $cotasrc "bsp/linker.ld")) "-lgcc" -o $cotaelf 2>&1
            if ($LASTEXITCODE -ne 0 -or $cotalog) {
                Write-Host "FAIL cortex_m_ota (link): $cotalog"
                $cotaok = $false
            }
        }
        if ($cotaok) {
            $cotaqargs = @("-M", "lm3s6965evb", "-display", "none", "-serial", "stdio", "-monitor", "none", "-semihosting-config", "enable=on,target=native", "-kernel", $cotaelf)
            $actual = Normalize (& qemu-system-arm @cotaqargs 2>&1 | Out-String)
            $qexit = $LASTEXITCODE
            $expected = Normalize (Get-Content -LiteralPath (Join-Path $cotasrc "expected.txt") -Raw)
            if ($qexit -ne 0) {
                Write-Host "FAIL cortex_m_ota (qemu exit $qexit)"
                $fail++
            } elseif ($actual -ne $expected) {
                Write-Host "FAIL cortex_m_ota (output mismatch)"
                Write-Host "  expected: '$expected'"
                Write-Host "  actual:   '$actual'"
                $fail++
            } else {
                Write-Host "ok   cortex_m_ota"
                $pass++
            }
        } else {
            $fail++
        }
    }
}

# External Cortex-M3 CMake project: toolchain file, custom commands that run
# Fennec to generate kernel libraries, UART transport and QEMU execution.
$cmakeCmd = Get-Command cmake -ErrorAction SilentlyContinue
if (-not $cmakeCmd) {
    Write-Host "skip cortex_m_cmake (cmake not found)"
} elseif (-not (Get-Command arm-none-eabi-gcc -ErrorAction SilentlyContinue)) {
    Write-Host "skip cortex_m_cmake (arm-none-eabi-gcc not found)"
} elseif (-not (Get-Command qemu-system-arm -ErrorAction SilentlyContinue)) {
    Write-Host "skip cortex_m_cmake (qemu-system-arm not found)"
} else {
    $cmsrc = Join-Path $proj "examples/cortex_m_cmake"
    $cmdst = Join-Path $build "cortex_m_cmake"
    $cmtcf = (Resolve-Path -LiteralPath (Join-Path $cmsrc "cmake/arm-none-eabi.cmake")).Path
    $cmfennec = (Resolve-Path -LiteralPath $fennec).Path
    $cmgen = @()
    $cmninja = Get-Command ninja -ErrorAction SilentlyContinue
    $cmmake = Get-Command make -ErrorAction SilentlyContinue
    $cmmignw = Get-Command mingw32-make -ErrorAction SilentlyContinue
    if ($cmninja) {
        $cmgen = @("-G", "Ninja", ("-DCMAKE_MAKE_PROGRAM=" + $cmninja.Source))
    } elseif ($exeExt -eq "" -and $cmmake) {
        $cmgen = @("-G", "Unix Makefiles", ("-DCMAKE_MAKE_PROGRAM=" + $cmmake.Source))
    } elseif ($cmmignw) {
        $cmgen = @("-G", "MinGW Makefiles", ("-DCMAKE_MAKE_PROGRAM=" + $cmmignw.Source))
    }
    if ($cmgen.Count -eq 0) {
        Write-Host "skip cortex_m_cmake (no supported build tool found)"
    } else {
        $cmargs = @("-S", $cmsrc, "-B", $cmdst) + $cmgen + @(("-DCMAKE_TOOLCHAIN_FILE=" + $cmtcf), ("-DFENNEC=" + $cmfennec))
        $prevPref = $ErrorActionPreference
        $ErrorActionPreference = "Continue"
        $cmcfglog = & $cmakeCmd.Source @cmargs 2>&1 | Out-String
        $cmcfgret = $LASTEXITCODE
        $ErrorActionPreference = $prevPref
        if ($cmcfgret -ne 0) {
            Write-Host "FAIL cortex_m_cmake (configure): $cmcfglog"
            $fail++
        } else {
            $prevPref = $ErrorActionPreference
            $ErrorActionPreference = "Continue"
            $cmbuildlog = & $cmakeCmd.Source --build $cmdst 2>&1 | Out-String
            $cmbuildret = $LASTEXITCODE
            $ErrorActionPreference = $prevPref
            if ($cmbuildret -ne 0) {
                Write-Host "FAIL cortex_m_cmake (build): $cmbuildlog"
                $fail++
            } else {
                $cmelf = Join-Path $cmdst "app.elf"
                $cmqargs = @("-M", "lm3s6965evb", "-display", "none", "-serial", "stdio", "-monitor", "none", "-semihosting-config", "enable=on,target=native", "-kernel", $cmelf)
                $actual = Normalize (& qemu-system-arm @cmqargs 2>&1 | Out-String)
                $qexit = $LASTEXITCODE
                $expected = Normalize (Get-Content -LiteralPath (Join-Path $cmsrc "expected.txt") -Raw)
                if ($qexit -ne 0) {
                    Write-Host "FAIL cortex_m_cmake (qemu exit $qexit)"
                    $fail++
                } elseif ($actual -ne $expected) {
                    Write-Host "FAIL cortex_m_cmake (output mismatch)"
                    Write-Host "  expected: '$expected'"
                    Write-Host "  actual:   '$actual'"
                    $fail++
                } else {
                    Write-Host "ok   cortex_m_cmake"
                    $pass++
                }
            }
        }
    }
}

# Generated kernel C quality gate: deterministic output, #line mappings,
# strict warnings and ASan/UBSan compilation.
$qualityFiles = @(
    "lib/modbus.fncx", "lib/ota.fncx", "lib/framing.fncx",
    "lib/modbus_stream.fncx", "lib/isotp.fncx", "lib/sha256.fncx",
    "lib/modbus_ascii.fncx", "lib/crc.fncx", "lib/bytes.fncx", "lib/sha512.fncx",
    "lib/ed25519.fncx", "lib/ota_ed25519.fncx", "tests/kernel/atomics.fncx",
    "examples/industrial_bridge/bridge.fncx",
    "examples/modbus_gateway/gateway.fncx",
    "examples/ota_updater/updater.fncx",
    "examples/cortex_m_ota/secure_ota.fncx"
)
$qoutbase = Join-Path $build "c_quality"
New-Item -ItemType Directory -Path $qoutbase -Force | Out-Null
$qtool = Join-Path $proj "tools/fennec_tools.py"
Push-Location $proj
foreach ($qrel in $qualityFiles) {
    $qsrc = Join-Path $proj $qrel
    $qname = [System.IO.Path]::GetFileNameWithoutExtension($qsrc)
    $qkeep = Join-Path $qoutbase $qname
    $qout = & python $qtool c-quality $qsrc --fennec $fennec --cc $hostcc --keep $qkeep 2>&1
    if ($LASTEXITCODE -ne 0) {
        Write-Host "FAIL c_quality_$qname"
        Write-Host "$qout"
        $fail++
    } else {
        Write-Host "ok   c_quality_$qname"
        $pass++
    }
}
Pop-Location

$targetChecks = @(
    @{ Name = "asm_target_arm_ok"; Target = "cortex-m3"; Source = "tests/targets/asm_target_arm_ok.fnc"; Reject = $false },
    @{ Name = "asm_target_arm_bad"; Target = "cortex-m3"; Source = "tests/targets/asm_target_arm_bad.fnc"; Reject = $true },
    @{ Name = "asm_target_rv32_ok"; Target = "riscv32"; Source = "tests/targets/asm_target_rv32_ok.fnc"; Reject = $false },
    @{ Name = "asm_target_rv32_bad"; Target = "riscv32"; Source = "tests/targets/asm_target_rv32_bad.fnc"; Reject = $true }
)
foreach ($tc in $targetChecks) {
    $tcsrc = Join-Path $proj $tc.Source
    $prevPref = $ErrorActionPreference
    $ErrorActionPreference = "Continue"
    if ($tc.Reject) {
        & $fennec check --target $tc.Target $tcsrc 2>$null | Out-Null
        $tccode = $LASTEXITCODE
        $tcout = ""
    } else {
        $tcout = & $fennec check --target $tc.Target $tcsrc 2>&1 | Out-String
        $tccode = $LASTEXITCODE
    }
    $ErrorActionPreference = $prevPref
    if (($tc.Reject -and $tccode -eq 0) -or (-not $tc.Reject -and $tccode -ne 0)) {
        Write-Host "FAIL $($tc.Name): $tcout"
        $fail++
    } else {
        Write-Host "ok   $($tc.Name)"
        $pass++
    }
}

$prevPref = $ErrorActionPreference
$ErrorActionPreference = "Continue"
$crossRejectOut = & $fennec cross (Join-Path $proj "tests/targets/asm_target_rv32_bad.fnc") --target riscv32 -o (Join-Path $build "asm_target_reject.elf") 2>&1 | Out-String
$crossRejectCode = $LASTEXITCODE
$ErrorActionPreference = $prevPref
if ($crossRejectCode -ne 0 -and $crossRejectOut -match "not allowed for target 'riscv32'") {
    Write-Host "ok   asm_target_cross_reject"
    $pass++
} else {
    Write-Host "FAIL asm_target_cross_reject: $crossRejectOut"
    $fail++
}

# Target-aware library and build validation: --target and fennec.toml target
# must gate inline asm at the semantic layer before C generation.
$tvdir = Join-Path $build "target_validation"
New-Item -ItemType Directory -Path $tvdir -Force | Out-Null
Copy-Item -LiteralPath (Join-Path $proj "tests/targets/build_target.fnc") -Destination $tvdir
Copy-Item -LiteralPath (Join-Path $proj "tests/targets/build_target.toml") -Destination $tvdir
Copy-Item -LiteralPath (Join-Path $proj "tests/targets/build_target_rv.toml") -Destination $tvdir
$targetFixtureCC = if (Get-Command gcc -ErrorAction SilentlyContinue) { "gcc" } else { $hostcc }
$targetValidationCases = @(
    @{ Name = "target_lib_arm_ok"; Reject = $false; Args = @("lib", (Join-Path $proj "tests/targets/asm_target_lib.fnxc"), "--target", "cortex-m3", "--cc", $targetFixtureCC, "-o", (Join-Path $tvdir "asm_arm.a")) },
    @{ Name = "target_lib_rv32_bad"; Reject = $true; Args = @("lib", (Join-Path $proj "tests/targets/asm_target_lib.fnxc"), "--target", "riscv32", "--cc", $targetFixtureCC, "-o", (Join-Path $tvdir "asm_rv_bad.a")) },
    @{ Name = "target_lib_unknown"; Reject = $true; Args = @("lib", (Join-Path $proj "tests/targets/asm_target_lib.fnxc"), "--target", "bogus", "-o", (Join-Path $tvdir "asm_bogus.a")) },
    @{ Name = "target_build_arm_ok"; Reject = $false; Args = @("build", (Join-Path $tvdir "build_target.toml")) },
    @{ Name = "target_build_rv32_bad"; Reject = $true; Args = @("build", (Join-Path $tvdir "build_target_rv.toml")) },
    @{ Name = "target_build_override_bad"; Reject = $true; Args = @("build", (Join-Path $tvdir "build_target.toml"), "--target", "riscv32") },
    @{ Name = "target_build_override_ok"; Reject = $false; Args = @("build", (Join-Path $tvdir "build_target_rv.toml"), "--target", "cortex-m3") }
)
foreach ($tvc in $targetValidationCases) {
    $prevPref = $ErrorActionPreference
    $ErrorActionPreference = "Continue"
    $tvArgs = $tvc.Args
    $tvout = & $fennec @tvArgs 2>&1 | Out-String
    $tvexec = $LASTEXITCODE
    $ErrorActionPreference = $prevPref
    if (($tvc.Reject -and $tvexec -eq 0) -or (-not $tvc.Reject -and $tvexec -ne 0)) {
        Write-Host "FAIL $($tvc.Name): $tvout"
        $fail++
    } else {
        Write-Host "ok   $($tvc.Name)"
        $pass++
    }
}
$prevPref = $ErrorActionPreference
$ErrorActionPreference = "Continue"
& (Join-Path $tvdir "build_target.exe") | Out-Null
$tvrun = $LASTEXITCODE
$ErrorActionPreference = $prevPref
if ($tvrun -ne 0) {
    Write-Host "FAIL target_build_arm_run (exit $tvrun)"
    $fail++
} else {
    Write-Host "ok   target_build_arm_run"
    $pass++
}

# Compiler robustness: deterministic token/byte mutation fuzzer over
# lexer/parser/semantic passes, built against the compiler sources.
$fuzzdir = Join-Path $build "compiler_fuzz"
New-Item -ItemType Directory -Path $fuzzdir -Force | Out-Null
$fuzzExtra = @("-std=c11", "-O1", "-g", "-Wall", "-Wextra", "-I", $proj)
$cc = & $hostcc @fuzzExtra -Dmain=fennec_cli_main -c (Join-Path $proj "fennec_compiler.c") -o (Join-Path $fuzzdir "compiler_cli.o") 2>&1
$fuzzok = ($LASTEXITCODE -eq 0 -and -not $cc)
$fuzzobjs = @((Join-Path $fuzzdir "compiler_cli.o"))
if ($fuzzok) {
    foreach ($unit in @("fennec_lexer", "fennec_parser", "fennec_semantic", "fennec_codegen")) {
        $obj = Join-Path $fuzzdir ($unit + ".o")
        $cc = & $hostcc @fuzzExtra -c (Join-Path $proj ($unit + ".c")) -o $obj 2>&1
        if ($LASTEXITCODE -ne 0 -or $cc) {
            $fuzzok = $false
            Write-Host "FAIL compiler_fuzz_build ($unit): $cc"
            break
        }
        $fuzzobjs += $obj
    }
    if ($fuzzok) {
        $cc = & $hostcc @fuzzExtra -c (Join-Path $root "compiler_fuzz/fuzz.c") -o (Join-Path $fuzzdir "fuzz.o") 2>&1
        if ($LASTEXITCODE -ne 0 -or $cc) {
            $fuzzok = $false
            Write-Host "FAIL compiler_fuzz_build (fuzz.c): $cc"
        } else {
            $fuzzobjs += (Join-Path $fuzzdir "fuzz.o")
            $cc = & $hostcc @fuzzExtra @fuzzobjs -o (Join-Path $fuzzdir "fuzz$exeExt") -lm 2>&1
            if ($LASTEXITCODE -ne 0 -or $cc) {
                $fuzzok = $false
                Write-Host "FAIL compiler_fuzz_build (link): $cc"
            }
        }
    }
}
if ($fuzzok) {
    $fuzzSeeds = @(
        (Join-Path $root "cases/struct_order.fnc"), (Join-Path $root "cases/destructure.fnc"),
        (Join-Path $root "cases/borrow.fnc"), (Join-Path $root "cases/result_match.fnc"),
        (Join-Path $root "cases/asm_multi.fnc"), (Join-Path $root "cases/borrow_loops_match.fnc"),
        (Join-Path $root "cases/match_range.fnc"), (Join-Path $root "cases/if_let.fnc"),
        (Join-Path $root "cases/while_let.fnc"), (Join-Path $root "cases/result_payloads.fnc"),
        (Join-Path $root "compile_ok/destructure_result_scalar.fnc"),
        (Join-Path $root "compile_ok/destructure_scalar_fields.fnc")
    )
    $fuzzexe = Join-Path $fuzzdir "fuzz$exeExt"
    $factual = Normalize (& $fuzzexe 2000 @fuzzSeeds 2>&1 | Out-String)
    $fexpected = Normalize (Get-Content -LiteralPath (Join-Path $root "compiler_fuzz/fuzz.expected") -Raw)
    if ($LASTEXITCODE -ne 0) {
        Write-Host "FAIL compiler_fuzz (exit $LASTEXITCODE): $factual"
        $fail++
    } elseif ($factual -ne $fexpected) {
        Write-Host "FAIL compiler_fuzz (output mismatch)"
        Write-Host "  expected: '$fexpected'"
        Write-Host "  actual:   '$factual'"
        $fail++
    } else {
        Write-Host "ok   compiler_fuzz"
        $pass++
    }
} else {
    $fail++
}

# Property tests: generate deterministic safe programs and require strict C
# compilation. Uses gcc and, where installed, clang.
$fennecAbs = (Resolve-Path -LiteralPath $fennec).Path
$propOut = & python (Join-Path $root "compiler_fuzz/property.py") --fennec $fennecAbs --iterations 32 --work (Join-Path $build "compiler_property") 2>&1 | Out-String
if ($LASTEXITCODE -ne 0 -or $propOut -notmatch "compiler property ok programs=32") {
    Write-Host "FAIL compiler_property: $propOut"
    $fail++
} else {
    Write-Host "ok   compiler_property"
    $pass++
}

Write-Host ""
Write-Host "$pass passed, $fail failed"
if ($fail -ne 0) { exit 1 }
exit 0

