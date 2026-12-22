#ifndef MRT_CBACKEND_H
#define MRT_CBACKEND_H

#include "common.h"
#include "ast.h"

/* Emit standalone C11 source code transpiled from the MRT AST. */
bool cbackend_emit_c(const ASTNode *program, FILE *out);

/* Transpile an MRT AST to C11 and compile it into a native executable.
 * If cc is NULL, uses "cc". Returns 0 on success, non-zero on failure. */
int cbackend_build_native(const ASTNode *program, const char *output_path, const char *cc);

#endif /* MRT_CBACKEND_H */
