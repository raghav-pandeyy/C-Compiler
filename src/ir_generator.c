#include "ir_generator.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/*
 * Scope structure used during AST -> IR lowering.
 * Maintains symbol bindings and enables lexical shadowing resolution.
 */
typedef struct IRGenScope {
    struct IRGenScope *parent;
    IRVar **vars;
    int var_count;
    int var_capacity;
    int level;
} IRGenScope;

/*
 * Loop context stack for break / continue statement lowering.
 */
typedef struct LoopContext {
    int break_label_id;
    int continue_label_id;
    struct LoopContext *parent;
} LoopContext;

/*
 * State container for the IR generator.
 */
typedef struct {
    IRProgram *program;
    IRFunction *current_function;
    IRGenScope *current_scope;
    LoopContext *loop_stack;
    const SemanticContext *sem_ctx;

    int next_temp_id;
    int next_label_id;
    int next_var_id;

    int error_count;
} IRGenerator;

/*
 * Scope helpers
 */
static IRGenScope *ir_gen_scope_create(IRGenScope *parent, int level) {
    IRGenScope *scope = (IRGenScope *)malloc(sizeof(IRGenScope));
    if (!scope) {
        fprintf(stderr, "Fatal error: Out of memory allocating IRGenScope\n");
        exit(1);
    }
    scope->parent = parent;
    scope->level = level;
    scope->var_capacity = 8;
    scope->var_count = 0;
    scope->vars = (IRVar **)malloc(sizeof(IRVar *) * scope->var_capacity);
    return scope;
}

static void ir_gen_scope_destroy(IRGenScope *scope) {
    if (!scope) return;
    free(scope->vars);
    free(scope);
}

static void ir_gen_scope_insert(IRGenScope *scope, IRVar *var) {
    if (!scope || !var) return;
    if (scope->var_count >= scope->var_capacity) {
        scope->var_capacity *= 2;
        scope->vars = (IRVar **)realloc(scope->vars, sizeof(IRVar *) * scope->var_capacity);
        if (!scope->vars) {
            fprintf(stderr, "Fatal error: Out of memory reallocating IRGenScope vars\n");
            exit(1);
        }
    }
    scope->vars[scope->var_count++] = var;
}

static IRVar *ir_gen_scope_lookup(IRGenScope *scope, const char *name) {
    for (IRGenScope *s = scope; s != NULL; s = s->parent) {
        for (int i = s->var_count - 1; i >= 0; i--) {
            if (strcmp(s->vars[i]->name, name) == 0) {
                return s->vars[i];
            }
        }
    }
    return NULL;
}

/*
 * Temporary and Label generators
 */
static IROperand gen_temp(IRGenerator *gen, SemType type) {
    int id = gen->next_temp_id++;
    if (gen->current_function) {
        gen->current_function->temp_count++;
    }
    return ir_operand_temp(id, type);
}

static int gen_label(IRGenerator *gen) {
    return gen->next_label_id++;
}

static void emit(IRGenerator *gen, IRInstruction *instr) {
    if (!gen || !gen->current_function || !instr) {
        if (instr) ir_instruction_free(instr);
        return;
    }
    ir_function_emit(gen->current_function, instr);
}

/*
 * Returns function return type from semantic context or program
 */
static SemType get_function_return_type(IRGenerator *gen, const char *name) {
    if (gen->sem_ctx && gen->sem_ctx->global_scope) {
        Symbol *sym = scope_lookup(gen->sem_ctx->global_scope, name);
        if (sym) {
            return sem_type_from_ast_type(sym->return_type);
        }
    }
    for (int i = 0; i < gen->program->function_count; i++) {
        if (strcmp(gen->program->functions[i]->name, name) == 0) {
            return gen->program->functions[i]->return_type;
        }
    }
    return SEM_TYPE_INT; /* Fallback */
}

/*
 * Opcode mapping helpers
 */
static IROpcode get_comparison_opcode(TokenType op) {
    switch (op) {
        case TOKEN_LESS:          return IR_LT;
        case TOKEN_LESS_EQUAL:    return IR_LE;
        case TOKEN_GREATER:       return IR_GT;
        case TOKEN_GREATER_EQUAL: return IR_GE;
        case TOKEN_EQUAL:         return IR_EQ;
        case TOKEN_NOT_EQUAL:     return IR_NE;
        default:                  return IR_NOP;
    }
}

static IROpcode get_arithmetic_opcode(TokenType op) {
    switch (op) {
        case TOKEN_PLUS:     return IR_ADD;
        case TOKEN_MINUS:    return IR_SUB;
        case TOKEN_MULTIPLY: return IR_MUL;
        case TOKEN_DIVIDE:   return IR_DIV;
        case TOKEN_MODULO:   return IR_MOD;
        default:             return IR_NOP;
    }
}

static IROpcode get_compound_opcode(TokenType op) {
    switch (op) {
        case TOKEN_PLUS_ASSIGN:     return IR_ADD;
        case TOKEN_MINUS_ASSIGN:    return IR_SUB;
        case TOKEN_MULTIPLY_ASSIGN: return IR_MUL;
        case TOKEN_DIVIDE_ASSIGN:   return IR_DIV;
        case TOKEN_MODULO_ASSIGN:   return IR_MOD;
        default:                    return IR_NOP;
    }
}

/* Forward declarations */
static IROperand ir_gen_expression(IRGenerator *gen, const ASTNode *expr);
static void ir_gen_statement(IRGenerator *gen, const ASTNode *stmt);

/*
 * Expression Lowering
 */
static IROperand ir_gen_expression(IRGenerator *gen, const ASTNode *expr) {
    if (!gen || !expr) return ir_operand_none();

    switch (expr->kind) {
        case AST_LITERAL: {
            switch (expr->data.literal.literal_type) {
                case LITERAL_INT:
                    return ir_operand_const_int(expr->data.literal.val.int_val);
                case LITERAL_FLOAT:
                    return ir_operand_const_float(expr->data.literal.val.float_val);
                case LITERAL_CHAR:
                    return ir_operand_const_char(expr->data.literal.val.char_val);
                case LITERAL_STRING: {
                    int sid = ir_program_add_string(gen->program, expr->data.literal.val.string_val);
                    return ir_operand_string(sid);
                }
            }
            return ir_operand_none();
        }

        case AST_IDENTIFIER: {
            const char *name = expr->data.identifier.name;
            IRVar *var = ir_gen_scope_lookup(gen->current_scope, name);
            if (!var) {
                /* Identifier might be function reference */
                return ir_operand_function(name, get_function_return_type(gen, name));
            }
            if (var->is_global) {
                return ir_operand_global(var->name, var->var_id, var->type);
            } else if (var->is_param) {
                return ir_operand_param(var->name, var->var_id, var->type);
            } else {
                return ir_operand_local(var->name, var->var_id, var->type);
            }
        }

        case AST_ARRAY_ACCESS: {
            IROperand arr_op = ir_gen_expression(gen, expr->data.array_access.array_expr);
            IROperand idx_op = ir_gen_expression(gen, expr->data.array_access.index_expr);
            IROperand tmp = gen_temp(gen, arr_op.type);
            emit(gen, ir_instruction_create(IR_ARRAY_LOAD, tmp, arr_op, idx_op, expr->line, expr->column));
            return tmp;
        }

        case AST_ASSIGNMENT: {
            TokenType op = expr->data.assignment.op;
            ASTNode *lhs = expr->data.assignment.left;
            ASTNode *rhs = expr->data.assignment.right;

            if (op == TOKEN_ASSIGN) {
                if (lhs->kind == AST_IDENTIFIER) {
                    IROperand lhs_op = ir_gen_expression(gen, lhs);
                    IROperand rhs_op = ir_gen_expression(gen, rhs);
                    emit(gen, ir_instruction_create(IR_MOVE, lhs_op, rhs_op, ir_operand_none(), expr->line, expr->column));
                    return ir_operand_copy(&lhs_op);
                } else if (lhs->kind == AST_ARRAY_ACCESS) {
                    IROperand arr_op = ir_gen_expression(gen, lhs->data.array_access.array_expr);
                    IROperand idx_op = ir_gen_expression(gen, lhs->data.array_access.index_expr);
                    IROperand rhs_op = ir_gen_expression(gen, rhs);
                    emit(gen, ir_instruction_create(IR_ARRAY_STORE, arr_op, idx_op, rhs_op, expr->line, expr->column));
                    return ir_operand_copy(&rhs_op);
                }
            } else {
                /* Compound assignment (+=, -=, *=, /=, %=) */
                IROpcode arith_op = get_compound_opcode(op);
                if (lhs->kind == AST_IDENTIFIER) {
                    IROperand lhs_op = ir_gen_expression(gen, lhs);
                    IROperand rhs_op = ir_gen_expression(gen, rhs);
                    IROperand tmp = gen_temp(gen, lhs_op.type);
                    emit(gen, ir_instruction_create(arith_op, tmp, ir_operand_copy(&lhs_op), rhs_op, expr->line, expr->column));
                    emit(gen, ir_instruction_create(IR_MOVE, lhs_op, tmp, ir_operand_none(), expr->line, expr->column));
                    return ir_operand_copy(&lhs_op);
                } else if (lhs->kind == AST_ARRAY_ACCESS) {
                    IROperand arr_op = ir_gen_expression(gen, lhs->data.array_access.array_expr);
                    IROperand idx_op = ir_gen_expression(gen, lhs->data.array_access.index_expr);
                    IROperand old_val = gen_temp(gen, arr_op.type);
                    emit(gen, ir_instruction_create(IR_ARRAY_LOAD, old_val, ir_operand_copy(&arr_op), ir_operand_copy(&idx_op), expr->line, expr->column));
                    IROperand rhs_op = ir_gen_expression(gen, rhs);
                    IROperand res = gen_temp(gen, arr_op.type);
                    emit(gen, ir_instruction_create(arith_op, res, old_val, rhs_op, expr->line, expr->column));
                    emit(gen, ir_instruction_create(IR_ARRAY_STORE, arr_op, idx_op, res, expr->line, expr->column));
                    return res;
                }
            }
            return ir_operand_none();
        }

        case AST_BINARY_EXPR: {
            TokenType op = expr->data.binary_expr.op;

            /* Logical AND (&&) with short-circuit evaluation */
            if (op == TOKEN_LOGICAL_AND) {
                int L_false = gen_label(gen);
                int L_end = gen_label(gen);
                IROperand res = gen_temp(gen, SEM_TYPE_BOOL);

                IROperand left_op = ir_gen_expression(gen, expr->data.binary_expr.left);
                emit(gen, ir_instruction_create(IR_BRANCH_FALSE, ir_operand_none(), left_op,
                    ir_operand_label(L_false), expr->line, expr->column));

                IROperand right_op = ir_gen_expression(gen, expr->data.binary_expr.right);
                emit(gen, ir_instruction_create(IR_BRANCH_FALSE, ir_operand_none(), right_op,
                    ir_operand_label(L_false), expr->line, expr->column));

                emit(gen, ir_instruction_create(IR_MOVE, res, ir_operand_const_int(1),
                    ir_operand_none(), expr->line, expr->column));
                emit(gen, ir_instruction_create(IR_JUMP, ir_operand_none(),
                    ir_operand_label(L_end), ir_operand_none(), expr->line, expr->column));

                emit(gen, ir_instruction_create(IR_LABEL, ir_operand_label(L_false),
                    ir_operand_none(), ir_operand_none(), expr->line, expr->column));
                emit(gen, ir_instruction_create(IR_MOVE, res, ir_operand_const_int(0),
                    ir_operand_none(), expr->line, expr->column));

                emit(gen, ir_instruction_create(IR_LABEL, ir_operand_label(L_end),
                    ir_operand_none(), ir_operand_none(), expr->line, expr->column));
                return res;
            }

            /* Logical OR (||) with short-circuit evaluation */
            if (op == TOKEN_LOGICAL_OR) {
                int L_true = gen_label(gen);
                int L_end = gen_label(gen);
                IROperand res = gen_temp(gen, SEM_TYPE_BOOL);

                IROperand left_op = ir_gen_expression(gen, expr->data.binary_expr.left);
                emit(gen, ir_instruction_create(IR_BRANCH_TRUE, ir_operand_none(), left_op,
                    ir_operand_label(L_true), expr->line, expr->column));

                IROperand right_op = ir_gen_expression(gen, expr->data.binary_expr.right);
                emit(gen, ir_instruction_create(IR_BRANCH_TRUE, ir_operand_none(), right_op,
                    ir_operand_label(L_true), expr->line, expr->column));

                emit(gen, ir_instruction_create(IR_MOVE, res, ir_operand_const_int(0),
                    ir_operand_none(), expr->line, expr->column));
                emit(gen, ir_instruction_create(IR_JUMP, ir_operand_none(),
                    ir_operand_label(L_end), ir_operand_none(), expr->line, expr->column));

                emit(gen, ir_instruction_create(IR_LABEL, ir_operand_label(L_true),
                    ir_operand_none(), ir_operand_none(), expr->line, expr->column));
                emit(gen, ir_instruction_create(IR_MOVE, res, ir_operand_const_int(1),
                    ir_operand_none(), expr->line, expr->column));

                emit(gen, ir_instruction_create(IR_LABEL, ir_operand_label(L_end),
                    ir_operand_none(), ir_operand_none(), expr->line, expr->column));
                return res;
            }

            /* Relational and Equality comparisons */
            if (op == TOKEN_LESS || op == TOKEN_LESS_EQUAL || op == TOKEN_GREATER ||
                op == TOKEN_GREATER_EQUAL || op == TOKEN_EQUAL || op == TOKEN_NOT_EQUAL) {
                IROperand left_op = ir_gen_expression(gen, expr->data.binary_expr.left);
                IROperand right_op = ir_gen_expression(gen, expr->data.binary_expr.right);
                IROperand res = gen_temp(gen, SEM_TYPE_BOOL);
                IROpcode cmp_op = get_comparison_opcode(op);
                emit(gen, ir_instruction_create(cmp_op, res, left_op, right_op, expr->line, expr->column));
                return res;
            }

            /* Arithmetic operations (+, -, *, /, %) */
            IROperand left_op = ir_gen_expression(gen, expr->data.binary_expr.left);
            IROperand right_op = ir_gen_expression(gen, expr->data.binary_expr.right);
            SemType res_t = (op == TOKEN_MODULO) ? SEM_TYPE_INT :
                            type_arithmetic_result(op, left_op.type, right_op.type);
            IROperand res = gen_temp(gen, res_t);
            IROpcode arith_op = get_arithmetic_opcode(op);
            emit(gen, ir_instruction_create(arith_op, res, left_op, right_op, expr->line, expr->column));
            return res;
        }

        case AST_UNARY_EXPR: {
            TokenType op = expr->data.unary_expr.op;
            int is_postfix = expr->data.unary_expr.is_postfix;
            ASTNode *operand = expr->data.unary_expr.operand;

            if (op == TOKEN_PLUS) {
                return ir_gen_expression(gen, operand);
            }
            if (op == TOKEN_MINUS) {
                IROperand sub_op = ir_gen_expression(gen, operand);
                IROperand res = gen_temp(gen, sub_op.type);
                emit(gen, ir_instruction_create(IR_NEG, res, sub_op, ir_operand_none(), expr->line, expr->column));
                return res;
            }
            if (op == TOKEN_LOGICAL_NOT) {
                IROperand sub_op = ir_gen_expression(gen, operand);
                IROperand res = gen_temp(gen, SEM_TYPE_BOOL);
                emit(gen, ir_instruction_create(IR_NOT, res, sub_op, ir_operand_none(), expr->line, expr->column));
                return res;
            }
            if (op == TOKEN_INCREMENT || op == TOKEN_DECREMENT) {
                IROpcode step_op = (op == TOKEN_INCREMENT) ? IR_ADD : IR_SUB;
                if (operand->kind == AST_IDENTIFIER) {
                    IROperand var_op = ir_gen_expression(gen, operand);
                    IROperand one = (var_op.type == SEM_TYPE_FLOAT) ?
                                    ir_operand_const_float(1.0) : ir_operand_const_int(1);
                    if (is_postfix) {
                        IROperand t_old = gen_temp(gen, var_op.type);
                        emit(gen, ir_instruction_create(IR_MOVE, t_old, ir_operand_copy(&var_op), ir_operand_none(), expr->line, expr->column));
                        IROperand t_new = gen_temp(gen, var_op.type);
                        emit(gen, ir_instruction_create(step_op, t_new, ir_operand_copy(&var_op), one, expr->line, expr->column));
                        emit(gen, ir_instruction_create(IR_MOVE, var_op, t_new, ir_operand_none(), expr->line, expr->column));
                        return t_old;
                    } else {
                        IROperand t_new = gen_temp(gen, var_op.type);
                        emit(gen, ir_instruction_create(step_op, t_new, ir_operand_copy(&var_op), one, expr->line, expr->column));
                        emit(gen, ir_instruction_create(IR_MOVE, var_op, t_new, ir_operand_none(), expr->line, expr->column));
                        return t_new;
                    }
                } else if (operand->kind == AST_ARRAY_ACCESS) {
                    IROperand arr_op = ir_gen_expression(gen, operand->data.array_access.array_expr);
                    IROperand idx_op = ir_gen_expression(gen, operand->data.array_access.index_expr);
                    IROperand t_old = gen_temp(gen, arr_op.type);
                    emit(gen, ir_instruction_create(IR_ARRAY_LOAD, t_old, ir_operand_copy(&arr_op), ir_operand_copy(&idx_op), expr->line, expr->column));
                    IROperand one = (arr_op.type == SEM_TYPE_FLOAT) ?
                                    ir_operand_const_float(1.0) : ir_operand_const_int(1);
                    IROperand t_new = gen_temp(gen, arr_op.type);
                    emit(gen, ir_instruction_create(step_op, t_new, t_old, one, expr->line, expr->column));
                    emit(gen, ir_instruction_create(IR_ARRAY_STORE, arr_op, idx_op, t_new, expr->line, expr->column));
                    return is_postfix ? t_old : t_new;
                }
            }
            return ir_operand_none();
        }

        case AST_CAST: {
            IROperand sub_op = ir_gen_expression(gen, expr->data.cast.operand);
            SemType target_t = sem_type_from_ast_type(expr->data.cast.target_type);
            IROperand res = gen_temp(gen, target_t);
            emit(gen, ir_instruction_create(IR_CAST, res, sub_op, ir_operand_none(), expr->line, expr->column));
            return res;
        }

        case AST_CALL: {
            const char *callee = expr->data.call.callee;
            int arg_count = expr->data.call.arg_count;

            if (strcmp(callee, "printf") == 0) {
                const char *format_str = expr->data.call.args[0]->data.literal.val.string_val;
                ir_program_add_string(gen->program, format_str);
                int io_count = arg_count - 1;
                IROperand *io_args = NULL;
                if (io_count > 0) {
                    io_args = (IROperand *)malloc(sizeof(IROperand) * io_count);
                    for (int i = 0; i < io_count; i++) {
                        io_args[i] = ir_gen_expression(gen, expr->data.call.args[i + 1]);
                    }
                }
                emit(gen, ir_instruction_create_io(IR_PRINTF, format_str, io_args, io_count, expr->line, expr->column));
                if (io_args) free(io_args);
                return ir_operand_none();
            }

            if (strcmp(callee, "scanf") == 0) {
                const char *format_str = expr->data.call.args[0]->data.literal.val.string_val;
                ir_program_add_string(gen->program, format_str);
                int io_count = arg_count - 1;
                IROperand *io_args = NULL;
                if (io_count > 0) {
                    io_args = (IROperand *)malloc(sizeof(IROperand) * io_count);
                    for (int i = 0; i < io_count; i++) {
                        /* In scanf, argument is &identifier: extract identifier operand directly */
                        ASTNode *dest_node = expr->data.call.args[i + 1]->data.unary_expr.operand;
                        io_args[i] = ir_gen_expression(gen, dest_node);
                    }
                }
                emit(gen, ir_instruction_create_io(IR_SCANF, format_str, io_args, io_count, expr->line, expr->column));
                if (io_args) free(io_args);
                return ir_operand_none();
            }

            /* User-defined or general function call */
            IROperand *call_args = NULL;
            if (arg_count > 0) {
                call_args = (IROperand *)malloc(sizeof(IROperand) * arg_count);
                for (int i = 0; i < arg_count; i++) {
                    call_args[i] = ir_gen_expression(gen, expr->data.call.args[i]);
                }
            }
            for (int i = 0; i < arg_count; i++) {
                emit(gen, ir_instruction_create(IR_PARAM, ir_operand_none(), call_args[i],
                    ir_operand_none(), expr->line, expr->column));
            }
            if (call_args) free(call_args);

            SemType ret_t = get_function_return_type(gen, callee);
            if (ret_t == SEM_TYPE_VOID) {
                emit(gen, ir_instruction_create_call(ir_operand_none(), callee, arg_count, ret_t, expr->line, expr->column));
                return ir_operand_none();
            } else {
                IROperand ret_tmp = gen_temp(gen, ret_t);
                emit(gen, ir_instruction_create_call(ret_tmp, callee, arg_count, ret_t, expr->line, expr->column));
                return ret_tmp;
            }
        }

        default:
            return ir_operand_none();
    }
}

/*
 * Statement Lowering
 */
static void ir_gen_statement(IRGenerator *gen, const ASTNode *stmt) {
    if (!gen || !stmt) return;

    switch (stmt->kind) {
        case AST_DECLARATION: {
            SemType type = sem_type_from_ast_type(stmt->data.declaration.type);
            const char *name = stmt->data.declaration.name;
            int is_array = stmt->data.declaration.is_array;
            int array_size = stmt->data.declaration.array_size;

            IRVar *var = ir_var_create(name, gen->next_var_id++, type, 0, 0, is_array,
                array_size, gen->current_scope->level);
            ir_function_add_local(gen->current_function, var);
            ir_gen_scope_insert(gen->current_scope, var);

            IROperand var_op = ir_operand_local(var->name, var->var_id, var->type);
            if (is_array) {
                emit(gen, ir_instruction_create(IR_DECL_ARRAY, var_op,
                    ir_operand_const_int(array_size), ir_operand_none(), stmt->line, stmt->column));
            } else {
                emit(gen, ir_instruction_create(IR_DECL, var_op,
                    ir_operand_none(), ir_operand_none(), stmt->line, stmt->column));
                if (stmt->data.declaration.initializer) {
                    IROperand init_op = ir_gen_expression(gen, stmt->data.declaration.initializer);
                    emit(gen, ir_instruction_create(IR_MOVE, var_op, init_op,
                        ir_operand_none(), stmt->line, stmt->column));
                }
            }
            break;
        }

        case AST_BLOCK: {
            gen->current_scope = ir_gen_scope_create(gen->current_scope, gen->current_scope->level + 1);
            for (int i = 0; i < stmt->data.block.stmt_count; i++) {
                ir_gen_statement(gen, stmt->data.block.statements[i]);
            }
            IRGenScope *parent = gen->current_scope->parent;
            ir_gen_scope_destroy(gen->current_scope);
            gen->current_scope = parent;
            break;
        }

        case AST_IF: {
            IROperand cond_op = ir_gen_expression(gen, stmt->data.if_stmt.condition);
            int L_then = gen_label(gen);
            int L_end = gen_label(gen);

            if (stmt->data.if_stmt.else_branch) {
                int L_else = gen_label(gen);
                emit(gen, ir_instruction_create(IR_BRANCH_TRUE, ir_operand_none(), cond_op,
                    ir_operand_label(L_then), stmt->line, stmt->column));
                emit(gen, ir_instruction_create(IR_JUMP, ir_operand_none(),
                    ir_operand_label(L_else), ir_operand_none(), stmt->line, stmt->column));

                emit(gen, ir_instruction_create(IR_LABEL, ir_operand_label(L_then),
                    ir_operand_none(), ir_operand_none(), stmt->line, stmt->column));
                ir_gen_statement(gen, stmt->data.if_stmt.then_branch);
                emit(gen, ir_instruction_create(IR_JUMP, ir_operand_none(),
                    ir_operand_label(L_end), ir_operand_none(), stmt->line, stmt->column));

                emit(gen, ir_instruction_create(IR_LABEL, ir_operand_label(L_else),
                    ir_operand_none(), ir_operand_none(), stmt->line, stmt->column));
                ir_gen_statement(gen, stmt->data.if_stmt.else_branch);

                emit(gen, ir_instruction_create(IR_LABEL, ir_operand_label(L_end),
                    ir_operand_none(), ir_operand_none(), stmt->line, stmt->column));
            } else {
                emit(gen, ir_instruction_create(IR_BRANCH_TRUE, ir_operand_none(), cond_op,
                    ir_operand_label(L_then), stmt->line, stmt->column));
                emit(gen, ir_instruction_create(IR_JUMP, ir_operand_none(),
                    ir_operand_label(L_end), ir_operand_none(), stmt->line, stmt->column));

                emit(gen, ir_instruction_create(IR_LABEL, ir_operand_label(L_then),
                    ir_operand_none(), ir_operand_none(), stmt->line, stmt->column));
                ir_gen_statement(gen, stmt->data.if_stmt.then_branch);

                emit(gen, ir_instruction_create(IR_LABEL, ir_operand_label(L_end),
                    ir_operand_none(), ir_operand_none(), stmt->line, stmt->column));
            }
            break;
        }

        case AST_WHILE: {
            int L_cond = gen_label(gen);
            int L_body = gen_label(gen);
            int L_end = gen_label(gen);

            LoopContext loop_ctx;
            loop_ctx.break_label_id = L_end;
            loop_ctx.continue_label_id = L_cond;
            loop_ctx.parent = gen->loop_stack;
            gen->loop_stack = &loop_ctx;

            emit(gen, ir_instruction_create(IR_LABEL, ir_operand_label(L_cond),
                ir_operand_none(), ir_operand_none(), stmt->line, stmt->column));
            IROperand cond_op = ir_gen_expression(gen, stmt->data.while_stmt.condition);
            emit(gen, ir_instruction_create(IR_BRANCH_TRUE, ir_operand_none(), cond_op,
                ir_operand_label(L_body), stmt->line, stmt->column));
            emit(gen, ir_instruction_create(IR_JUMP, ir_operand_none(),
                ir_operand_label(L_end), ir_operand_none(), stmt->line, stmt->column));

            emit(gen, ir_instruction_create(IR_LABEL, ir_operand_label(L_body),
                ir_operand_none(), ir_operand_none(), stmt->line, stmt->column));
            ir_gen_statement(gen, stmt->data.while_stmt.body);
            emit(gen, ir_instruction_create(IR_JUMP, ir_operand_none(),
                ir_operand_label(L_cond), ir_operand_none(), stmt->line, stmt->column));

            emit(gen, ir_instruction_create(IR_LABEL, ir_operand_label(L_end),
                ir_operand_none(), ir_operand_none(), stmt->line, stmt->column));

            gen->loop_stack = loop_ctx.parent;
            break;
        }

        case AST_DO_WHILE: {
            int L_body = gen_label(gen);
            int L_cond = gen_label(gen);
            int L_end = gen_label(gen);

            LoopContext loop_ctx;
            loop_ctx.break_label_id = L_end;
            loop_ctx.continue_label_id = L_cond;
            loop_ctx.parent = gen->loop_stack;
            gen->loop_stack = &loop_ctx;

            emit(gen, ir_instruction_create(IR_LABEL, ir_operand_label(L_body),
                ir_operand_none(), ir_operand_none(), stmt->line, stmt->column));
            ir_gen_statement(gen, stmt->data.while_stmt.body);

            emit(gen, ir_instruction_create(IR_LABEL, ir_operand_label(L_cond),
                ir_operand_none(), ir_operand_none(), stmt->line, stmt->column));
            IROperand cond_op = ir_gen_expression(gen, stmt->data.while_stmt.condition);
            emit(gen, ir_instruction_create(IR_BRANCH_TRUE, ir_operand_none(), cond_op,
                ir_operand_label(L_body), stmt->line, stmt->column));

            emit(gen, ir_instruction_create(IR_LABEL, ir_operand_label(L_end),
                ir_operand_none(), ir_operand_none(), stmt->line, stmt->column));

            gen->loop_stack = loop_ctx.parent;
            break;
        }

        case AST_FOR: {
            int has_decl_init = (stmt->data.for_stmt.init &&
                                 stmt->data.for_stmt.init->kind == AST_DECLARATION);
            if (has_decl_init) {
                gen->current_scope = ir_gen_scope_create(gen->current_scope, gen->current_scope->level + 1);
                ir_gen_statement(gen, stmt->data.for_stmt.init);
            } else if (stmt->data.for_stmt.init) {
                IROperand init_op = ir_gen_expression(gen, stmt->data.for_stmt.init);
                ir_operand_free(&init_op);
            }

            int L_cond = gen_label(gen);
            int L_body = gen_label(gen);
            int L_update = (stmt->data.for_stmt.update != NULL) ? gen_label(gen) : L_cond;
            int L_end = gen_label(gen);

            LoopContext loop_ctx;
            loop_ctx.break_label_id = L_end;
            loop_ctx.continue_label_id = L_update;
            loop_ctx.parent = gen->loop_stack;
            gen->loop_stack = &loop_ctx;

            emit(gen, ir_instruction_create(IR_LABEL, ir_operand_label(L_cond),
                ir_operand_none(), ir_operand_none(), stmt->line, stmt->column));
            if (stmt->data.for_stmt.condition) {
                IROperand cond_op = ir_gen_expression(gen, stmt->data.for_stmt.condition);
                emit(gen, ir_instruction_create(IR_BRANCH_TRUE, ir_operand_none(), cond_op,
                    ir_operand_label(L_body), stmt->line, stmt->column));
                emit(gen, ir_instruction_create(IR_JUMP, ir_operand_none(),
                    ir_operand_label(L_end), ir_operand_none(), stmt->line, stmt->column));
            } else {
                emit(gen, ir_instruction_create(IR_JUMP, ir_operand_none(),
                    ir_operand_label(L_body), ir_operand_none(), stmt->line, stmt->column));
            }

            emit(gen, ir_instruction_create(IR_LABEL, ir_operand_label(L_body),
                ir_operand_none(), ir_operand_none(), stmt->line, stmt->column));
            ir_gen_statement(gen, stmt->data.for_stmt.body);

            if (stmt->data.for_stmt.update) {
                emit(gen, ir_instruction_create(IR_LABEL, ir_operand_label(L_update),
                    ir_operand_none(), ir_operand_none(), stmt->line, stmt->column));
                IROperand upd_op = ir_gen_expression(gen, stmt->data.for_stmt.update);
                ir_operand_free(&upd_op);
            }

            emit(gen, ir_instruction_create(IR_JUMP, ir_operand_none(),
                ir_operand_label(L_cond), ir_operand_none(), stmt->line, stmt->column));
            emit(gen, ir_instruction_create(IR_LABEL, ir_operand_label(L_end),
                ir_operand_none(), ir_operand_none(), stmt->line, stmt->column));

            gen->loop_stack = loop_ctx.parent;

            if (has_decl_init) {
                IRGenScope *parent = gen->current_scope->parent;
                ir_gen_scope_destroy(gen->current_scope);
                gen->current_scope = parent;
            }
            break;
        }

        case AST_RETURN: {
            if (stmt->data.return_stmt.expression) {
                IROperand val = ir_gen_expression(gen, stmt->data.return_stmt.expression);
                emit(gen, ir_instruction_create(IR_RETURN, ir_operand_none(), val,
                    ir_operand_none(), stmt->line, stmt->column));
            } else {
                emit(gen, ir_instruction_create(IR_RETURN, ir_operand_none(),
                    ir_operand_none(), ir_operand_none(), stmt->line, stmt->column));
            }
            break;
        }

        case AST_BREAK: {
            if (gen->loop_stack) {
                emit(gen, ir_instruction_create(IR_JUMP, ir_operand_none(),
                    ir_operand_label(gen->loop_stack->break_label_id), ir_operand_none(),
                    stmt->line, stmt->column));
            }
            break;
        }

        case AST_CONTINUE: {
            if (gen->loop_stack) {
                emit(gen, ir_instruction_create(IR_JUMP, ir_operand_none(),
                    ir_operand_label(gen->loop_stack->continue_label_id), ir_operand_none(),
                    stmt->line, stmt->column));
            }
            break;
        }

        default: {
            IROperand expr_op = ir_gen_expression(gen, stmt);
            ir_operand_free(&expr_op);
            break;
        }
    }
}

/*
 * Lowers a function definition AST node
 */
static void ir_gen_function(IRGenerator *gen, const ASTNode *func_node) {
    if (!gen || !func_node || func_node->kind != AST_FUNCTION) return;
    const char *name = func_node->data.function.name;
    SemType ret_t = sem_type_from_ast_type(func_node->data.function.return_type);

    IRFunction *func = ir_function_create(name, ret_t);
    ir_program_add_function(gen->program, func);
    gen->current_function = func;

    gen->current_scope = ir_gen_scope_create(gen->current_scope, 1);

    for (int p = 0; p < func_node->data.function.param_count; p++) {
        const char *pname = func_node->data.function.params[p].name;
        SemType ptype = sem_type_from_ast_type(func_node->data.function.params[p].type);
        IRVar *pvar = ir_var_create(pname, gen->next_var_id++, ptype, 0, 1, 0, 0, 1);
        ir_function_add_param(func, pvar);
        ir_gen_scope_insert(gen->current_scope, pvar);
    }

    if (func_node->data.function.body) {
        ir_gen_statement(gen, func_node->data.function.body);
    }

    /* Void functions ensure trailing RETURN if not explicitly present */
    if (ret_t == SEM_TYPE_VOID) {
        if (func->instruction_count == 0 ||
            func->instructions[func->instruction_count - 1]->opcode != IR_RETURN) {
            emit(gen, ir_instruction_create(IR_RETURN, ir_operand_none(),
                ir_operand_none(), ir_operand_none(), func_node->line, func_node->column));
        }
    }

    IRGenScope *parent = gen->current_scope->parent;
    ir_gen_scope_destroy(gen->current_scope);
    gen->current_scope = parent;
    gen->current_function = NULL;
}

/*
 * Public Entry Point
 */
IRProgram *ir_generate(const ASTNode *program, const SemanticContext *semantic_ctx) {
    if (!program || program->kind != AST_PROGRAM) {
        return NULL;
    }

    IRGenerator gen;
    gen.program = ir_program_create();
    gen.current_function = NULL;
    gen.current_scope = ir_gen_scope_create(NULL, 0);
    gen.loop_stack = NULL;
    gen.sem_ctx = semantic_ctx;
    gen.next_temp_id = 0;
    gen.next_label_id = 0;
    gen.next_var_id = 1;
    gen.error_count = 0;

    /*
     * Create synthetic __global_init function to deterministically initialize
     * global variables before main() executes.
     */
    IRFunction *init_func = ir_function_create("__global_init", SEM_TYPE_VOID);
    ir_program_add_function(gen.program, init_func);
    gen.current_function = init_func;

    for (int i = 0; i < program->data.program.decl_count; i++) {
        const ASTNode *decl = program->data.program.declarations[i];
        if (!decl) continue;

        if (decl->kind == AST_DECLARATION) {
            SemType type = sem_type_from_ast_type(decl->data.declaration.type);
            const char *name = decl->data.declaration.name;
            int is_array = decl->data.declaration.is_array;
            int array_size = decl->data.declaration.array_size;

            IRVar *gvar = ir_var_create(name, gen.next_var_id++, type, 1, 0,
                is_array, array_size, 0);
            ir_program_add_global(gen.program, gvar);
            ir_gen_scope_insert(gen.current_scope, gvar);

            if (decl->data.declaration.initializer) {
                IROperand init_op = ir_gen_expression(&gen, decl->data.declaration.initializer);
                IROperand g_op = ir_operand_global(gvar->name, gvar->var_id, gvar->type);
                emit(&gen, ir_instruction_create(IR_MOVE, g_op, init_op,
                    ir_operand_none(), decl->line, decl->column));
            }
        }
    }

    emit(&gen, ir_instruction_create(IR_RETURN, ir_operand_none(),
        ir_operand_none(), ir_operand_none(), 1, 1));
    gen.current_function = NULL;

    /*
     * Lower function definitions
     */
    for (int i = 0; i < program->data.program.decl_count; i++) {
        const ASTNode *decl = program->data.program.declarations[i];
        if (!decl) continue;
        if (decl->kind == AST_FUNCTION) {
            ir_gen_function(&gen, decl);
        }
    }

    ir_gen_scope_destroy(gen.current_scope);
    return gen.program;
}

void ir_free(IRProgram *program) {
    ir_program_free(program);
}
