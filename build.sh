#!/bin/sh
# Build the Fennec compiler (works on Linux, macOS and MSYS/MinGW).
set -e
echo "Building the Fennec compiler..."
gcc -std=c11 -O2 -Wall \
    fennec_lexer.c fennec_parser.c fennec_semantic.c fennec_codegen.c fennec_compiler.c \
    -o fennec -lm
echo "Built ./fennec"
