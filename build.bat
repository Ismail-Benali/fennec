@echo off
setlocal
echo Building the Fennec compiler...
gcc -std=c11 -O2 -Wall fennec_lexer.c fennec_parser.c fennec_semantic.c fennec_codegen.c fennec_compiler.c -o fennec.exe -lm
if errorlevel 1 (
    echo Build failed.
    exit /b 1
)
echo Built fennec.exe
