#include "fennec.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdarg.h>
#include <ctype.h>

/* Codegen is split into cohesive parts and compiled as one unit. */
#include "fennec_codegen_core.h"
#include "fennec_codegen_expr.h"
#include "fennec_codegen_stmt.h"
#include "fennec_codegen_runtime.h"
#include "fennec_codegen_program.h"
