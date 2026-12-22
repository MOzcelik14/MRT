#ifndef MRT_COMPILER_H
#define MRT_COMPILER_H

#include "common.h"
#include "ast.h"
#include "bytecode.h"

/* Compile an MRT AST into a runnable bytecode VmModule.
 * Returns NULL on compile error (reported via stderr/error system). */
VmModule *compiler_compile(const ASTNode *program, const char *filename, const char *source);

#endif /* MRT_COMPILER_H */
