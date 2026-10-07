#ifndef IR_GENERATOR_H
#define IR_GENERATOR_H

#include "ast.h"
#include "semantic.h"
#include "ir.h"

/*
 * Lowers a validated AST into Three-Address Code (TAC) Intermediate Representation.
 * Precondition: The input program must have passed all lexical, syntax, and semantic checks.
 *
 * Returns a pointer to the generated IRProgram on success, or NULL on lowering error.
 */
IRProgram *ir_generate(const ASTNode *program, const SemanticContext *semantic_ctx);
void ir_free(IRProgram *program);

#endif /* IR_GENERATOR_H */
