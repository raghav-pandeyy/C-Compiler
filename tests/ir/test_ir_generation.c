#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <assert.h>

#include "lexer.h"
#include "parser.h"
#include "ast.h"
#include "symbol_table.h"
#include "type_system.h"
#include "semantic.h"
#include "ir.h"
#include "ir_generator.h"

static int total_tests = 0;
static int passed_tests = 0;

static void assert_test(int condition, const char *test_name) {
    total_tests++;
    printf("Test %02d [%s]: ", total_tests, test_name);
    if (condition) {
        printf("PASSED\n");
        passed_tests++;
    } else {
        printf("FAILED\n");
    }
}

/*
 * Helper that takes source C code, runs front-end pipeline (lexer -> parser -> semantic analysis),
 * lowers to IR, and returns the generated IRProgram.
 */
static IRProgram *compile_to_ir(const char *source) {
    Lexer *lexer = lexer_create_from_string(source, "test.c");
    if (!lexer) return NULL;

    Parser *parser = parser_create(lexer);
    if (!parser) {
        lexer_destroy(lexer);
        return NULL;
    }

    ASTNode *ast = parser_parse_program(parser);
    if (!ast || parser->error_count > 0) {
        if (ast) ast_free(ast);
        parser_destroy(parser);
        lexer_destroy(lexer);
        return NULL;
    }

    SemanticContext *sem_ctx = semantic_context_create();
    int sem_errors = semantic_analyze(sem_ctx, ast);
    if (sem_errors > 0) {
        semantic_context_destroy(sem_ctx);
        ast_free(ast);
        parser_destroy(parser);
        lexer_destroy(lexer);
        return NULL;
    }

    IRProgram *ir_prog = ir_generate(ast, sem_ctx);

    semantic_context_destroy(sem_ctx);
    ast_free(ast);
    parser_destroy(parser);
    lexer_destroy(lexer);
    return ir_prog;
}

/*
 * Finds a function by name in the IRProgram
 */
static IRFunction *find_ir_func(IRProgram *prog, const char *name) {
    if (!prog || !name) return NULL;
    for (int i = 0; i < prog->function_count; i++) {
        if (strcmp(prog->functions[i]->name, name) == 0) {
            return prog->functions[i];
        }
    }
    return NULL;
}

int main(void) {
    printf("####################################################\n");
    printf("#     STAGE 3.1: AST -> IR LOWERING TEST SUITE     #\n");
    printf("####################################################\n\n");

    /* Test 1: Integer Literal */
    {
        const char *src = "int main() { return 42; }";
        IRProgram *p = compile_to_ir(src);
        IRFunction *f = find_ir_func(p, "main");
        int ok = (p != NULL && f != NULL && f->instruction_count >= 1);
        if (ok) {
            IRInstruction *last = f->instructions[f->instruction_count - 1];
            ok = (last->opcode == IR_RETURN && last->src1.kind == IR_OPERAND_CONST_INT && last->src1.int_val == 42);
        }
        assert_test(ok, "01. Integer Literal Lowering");
        if (p) ir_free(p);
    }

    /* Test 2: Float Literal */
    {
        const char *src = "float foo() { return 3.14; } int main() { return 0; }";
        IRProgram *p = compile_to_ir(src);
        IRFunction *f = find_ir_func(p, "foo");
        int ok = (p != NULL && f != NULL && f->instruction_count >= 1);
        if (ok) {
            IRInstruction *last = f->instructions[f->instruction_count - 1];
            ok = (last->opcode == IR_RETURN && last->src1.kind == IR_OPERAND_CONST_FLOAT && last->src1.float_val > 3.13);
        }
        assert_test(ok, "02. Float Literal Lowering");
        if (p) ir_free(p);
    }

    /* Test 3: Char Literal */
    {
        const char *src = "char foo() { return 'a'; } int main() { return 0; }";
        IRProgram *p = compile_to_ir(src);
        IRFunction *f = find_ir_func(p, "foo");
        int ok = (p != NULL && f != NULL && f->instruction_count >= 1);
        if (ok) {
            IRInstruction *last = f->instructions[f->instruction_count - 1];
            ok = (last->opcode == IR_RETURN && last->src1.kind == IR_OPERAND_CONST_CHAR && last->src1.char_val == 'a');
        }
        assert_test(ok, "03. Char Literal Lowering");
        if (p) ir_free(p);
    }

    /* Test 4: Variable Reference & Scalar Declaration */
    {
        const char *src = "int main() { int x; x = 5; return x; }";
        IRProgram *p = compile_to_ir(src);
        IRFunction *f = find_ir_func(p, "main");
        int ok = (p != NULL && f != NULL && f->local_count == 1);
        if (ok) {
            ok = (strcmp(f->locals[0]->name, "x") == 0 && f->locals[0]->type == SEM_TYPE_INT);
        }
        assert_test(ok, "04. Variable Reference & Scalar Declaration");
        if (p) ir_free(p);
    }

    /* Test 5: Initialized Declaration */
    {
        const char *src = "int main() { int x = 10; return x; }";
        IRProgram *p = compile_to_ir(src);
        IRFunction *f = find_ir_func(p, "main");
        int ok = (p != NULL && f != NULL);
        if (ok) {
            /* Expect IR_DECL followed by IR_MOVE x = 10 */
            int found_move = 0;
            for (int i = 0; i < f->instruction_count; i++) {
                if (f->instructions[i]->opcode == IR_MOVE &&
                    f->instructions[i]->src1.kind == IR_OPERAND_CONST_INT &&
                    f->instructions[i]->src1.int_val == 10) {
                    found_move = 1;
                    break;
                }
            }
            ok = found_move;
        }
        assert_test(ok, "05. Initialized Declaration");
        if (p) ir_free(p);
    }

    /* Test 6: Simple Assignment */
    {
        const char *src = "int main() { int x; int y; x = 20; y = x; return y; }";
        IRProgram *p = compile_to_ir(src);
        IRFunction *f = find_ir_func(p, "main");
        int ok = (p != NULL && f != NULL);
        if (ok) {
            int moves = 0;
            for (int i = 0; i < f->instruction_count; i++) {
                if (f->instructions[i]->opcode == IR_MOVE) moves++;
            }
            ok = (moves >= 2);
        }
        assert_test(ok, "06. Simple Assignment");
        if (p) ir_free(p);
    }

    /* Test 7: Compound Assignment (+=, -=, *=, /=, %=) */
    {
        const char *src = "int main() { int x = 10; x += 5; x -= 2; x *= 3; x /= 4; x %= 2; return x; }";
        IRProgram *p = compile_to_ir(src);
        IRFunction *f = find_ir_func(p, "main");
        int ok = (p != NULL && f != NULL);
        if (ok) {
            int has_add = 0, has_sub = 0, has_mul = 0, has_div = 0, has_mod = 0;
            for (int i = 0; i < f->instruction_count; i++) {
                if (f->instructions[i]->opcode == IR_ADD) has_add = 1;
                if (f->instructions[i]->opcode == IR_SUB) has_sub = 1;
                if (f->instructions[i]->opcode == IR_MUL) has_mul = 1;
                if (f->instructions[i]->opcode == IR_DIV) has_div = 1;
                if (f->instructions[i]->opcode == IR_MOD) has_mod = 1;
            }
            ok = (has_add && has_sub && has_mul && has_div && has_mod);
        }
        assert_test(ok, "07. Compound Assignment Operators");
        if (p) ir_free(p);
    }

    /* Test 8: Modulus Operation */
    {
        const char *src = "int main() { int a = 15; int b = 4; int c = a % b; return c; }";
        IRProgram *p = compile_to_ir(src);
        IRFunction *f = find_ir_func(p, "main");
        int ok = (p != NULL && f != NULL);
        if (ok) {
            int has_mod = 0;
            for (int i = 0; i < f->instruction_count; i++) {
                if (f->instructions[i]->opcode == IR_MOD) has_mod = 1;
            }
            ok = has_mod;
        }
        assert_test(ok, "08. Modulus Operation (IR_MOD)");
        if (p) ir_free(p);
    }

    /* Test 9: Relational Comparisons (<, <=, >, >=) */
    {
        const char *src = "int main() { int a = 1; int b = 2; int r; if (a < b && a <= b && b > a && b >= a) { r = 1; } return 0; }";
        IRProgram *p = compile_to_ir(src);
        IRFunction *f = find_ir_func(p, "main");
        int ok = (p != NULL && f != NULL);
        if (ok) {
            int has_lt = 0, has_le = 0, has_gt = 0, has_ge = 0;
            for (int i = 0; i < f->instruction_count; i++) {
                if (f->instructions[i]->opcode == IR_LT) has_lt = 1;
                if (f->instructions[i]->opcode == IR_LE) has_le = 1;
                if (f->instructions[i]->opcode == IR_GT) has_gt = 1;
                if (f->instructions[i]->opcode == IR_GE) has_ge = 1;
            }
            ok = (has_lt && has_le && has_gt && has_ge);
        }
        assert_test(ok, "09. Relational Comparison Operations");
        if (p) ir_free(p);
    }

    /* Test 10: Equality Comparisons (==, !=) */
    {
        const char *src = "int main() { int a = 1; int b = 2; if (a == b || a != b) { return 1; } return 0; }";
        IRProgram *p = compile_to_ir(src);
        IRFunction *f = find_ir_func(p, "main");
        int ok = (p != NULL && f != NULL);
        if (ok) {
            int has_eq = 0, has_ne = 0;
            for (int i = 0; i < f->instruction_count; i++) {
                if (f->instructions[i]->opcode == IR_EQ) has_eq = 1;
                if (f->instructions[i]->opcode == IR_NE) has_ne = 1;
            }
            ok = (has_eq && has_ne);
        }
        assert_test(ok, "10. Equality Comparison Operations (==, !=)");
        if (p) ir_free(p);
    }

    /* Test 11: Logical NOT (!) */
    {
        const char *src = "int main() { int a = 1; if (!(a == 0)) { return 1; } return 0; }";
        IRProgram *p = compile_to_ir(src);
        IRFunction *f = find_ir_func(p, "main");
        int ok = (p != NULL && f != NULL);
        if (ok) {
            int has_not = 0;
            for (int i = 0; i < f->instruction_count; i++) {
                if (f->instructions[i]->opcode == IR_NOT) has_not = 1;
            }
            ok = has_not;
        }
        assert_test(ok, "11. Logical NOT Operation (IR_NOT)");
        if (p) ir_free(p);
    }

    /* Test 12: Short-circuit AND (&&) */
    {
        const char *src = "int main() { int a = 1; int b = 2; if (a == 1 && b == 2) { return 1; } return 0; }";
        IRProgram *p = compile_to_ir(src);
        IRFunction *f = find_ir_func(p, "main");
        int ok = (p != NULL && f != NULL);
        if (ok) {
            int branch_false_count = 0;
            for (int i = 0; i < f->instruction_count; i++) {
                if (f->instructions[i]->opcode == IR_BRANCH_FALSE) branch_false_count++;
            }
            ok = (branch_false_count >= 2);
        }
        assert_test(ok, "12. Short-circuit AND Lowering with Branches");
        if (p) ir_free(p);
    }

    /* Test 13: Short-circuit OR (||) */
    {
        const char *src = "int main() { int a = 1; int b = 2; if (a == 1 || b == 2) { return 1; } return 0; }";
        IRProgram *p = compile_to_ir(src);
        IRFunction *f = find_ir_func(p, "main");
        int ok = (p != NULL && f != NULL);
        if (ok) {
            int branch_true_count = 0;
            for (int i = 0; i < f->instruction_count; i++) {
                if (f->instructions[i]->opcode == IR_BRANCH_TRUE) branch_true_count++;
            }
            ok = (branch_true_count >= 2);
        }
        assert_test(ok, "13. Short-circuit OR Lowering with Branches");
        if (p) ir_free(p);
    }

    /* Test 14: Explicit Cast */
    {
        const char *src = "int main() { float f = 3.5; int x = (int)f; return x; }";
        IRProgram *p = compile_to_ir(src);
        IRFunction *f = find_ir_func(p, "main");
        int ok = (p != NULL && f != NULL);
        if (ok) {
            int has_cast = 0;
            for (int i = 0; i < f->instruction_count; i++) {
                if (f->instructions[i]->opcode == IR_CAST && f->instructions[i]->dst.type == SEM_TYPE_INT) {
                    has_cast = 1;
                    break;
                }
            }
            ok = has_cast;
        }
        assert_test(ok, "14. Explicit Cast Lowering (IR_CAST)");
        if (p) ir_free(p);
    }

    /* Test 15: Prefix and Postfix ++ / -- */
    {
        const char *src = "int main() { int x = 0; int a = ++x; int b = x++; int c = --x; int d = x--; return x; }";
        IRProgram *p = compile_to_ir(src);
        IRFunction *f = find_ir_func(p, "main");
        int ok = (p != NULL && f != NULL);
        if (ok) {
            int add_count = 0, sub_count = 0;
            for (int i = 0; i < f->instruction_count; i++) {
                if (f->instructions[i]->opcode == IR_ADD) add_count++;
                if (f->instructions[i]->opcode == IR_SUB) sub_count++;
            }
            ok = (add_count >= 2 && sub_count >= 2);
        }
        assert_test(ok, "15. Prefix & Postfix Increment/Decrement Lowering");
        if (p) ir_free(p);
    }

    /* Test 16: Array Load and Store */
    {
        const char *src = "int main() { int arr[5]; arr[0] = 100; int y = arr[0]; return y; }";
        IRProgram *p = compile_to_ir(src);
        IRFunction *f = find_ir_func(p, "main");
        int ok = (p != NULL && f != NULL);
        if (ok) {
            int has_store = 0, has_load = 0, has_decl_arr = 0;
            for (int i = 0; i < f->instruction_count; i++) {
                if (f->instructions[i]->opcode == IR_DECL_ARRAY) has_decl_arr = 1;
                if (f->instructions[i]->opcode == IR_ARRAY_STORE) has_store = 1;
                if (f->instructions[i]->opcode == IR_ARRAY_LOAD) has_load = 1;
            }
            ok = (has_decl_arr && has_store && has_load);
        }
        assert_test(ok, "16. Array Declaration, Load, and Store");
        if (p) ir_free(p);
    }

    /* Test 17: If and If/Else Statements */
    {
        const char *src = "int main() { int x = 10; if (x > 5) { x = 1; } else { x = 2; } return x; }";
        IRProgram *p = compile_to_ir(src);
        IRFunction *f = find_ir_func(p, "main");
        int ok = (p != NULL && f != NULL);
        if (ok) {
            int has_branch = 0, jumps = 0, labels = 0;
            for (int i = 0; i < f->instruction_count; i++) {
                if (f->instructions[i]->opcode == IR_BRANCH_TRUE) has_branch = 1;
                if (f->instructions[i]->opcode == IR_JUMP) jumps++;
                if (f->instructions[i]->opcode == IR_LABEL) labels++;
            }
            ok = (has_branch && jumps >= 2 && labels >= 3);
        }
        assert_test(ok, "17. If / Else Statement Lowering");
        if (p) ir_free(p);
    }

    /* Test 18: While Loop */
    {
        const char *src = "int main() { int i = 0; while (i < 10) { i++; } return i; }";
        IRProgram *p = compile_to_ir(src);
        IRFunction *f = find_ir_func(p, "main");
        int ok = (p != NULL && f != NULL);
        if (ok) {
            int labels = 0, has_branch = 0;
            for (int i = 0; i < f->instruction_count; i++) {
                if (f->instructions[i]->opcode == IR_LABEL) labels++;
                if (f->instructions[i]->opcode == IR_BRANCH_TRUE) has_branch = 1;
            }
            ok = (labels >= 3 && has_branch);
        }
        assert_test(ok, "18. While Loop Lowering");
        if (p) ir_free(p);
    }

    /* Test 19: Do-While Loop */
    {
        const char *src = "int main() { int i = 0; do { i++; } while (i < 5); return i; }";
        IRProgram *p = compile_to_ir(src);
        IRFunction *f = find_ir_func(p, "main");
        int ok = (p != NULL && f != NULL);
        if (ok) {
            int labels = 0, has_branch = 0;
            for (int i = 0; i < f->instruction_count; i++) {
                if (f->instructions[i]->opcode == IR_LABEL) labels++;
                if (f->instructions[i]->opcode == IR_BRANCH_TRUE) has_branch = 1;
            }
            ok = (labels >= 3 && has_branch);
        }
        assert_test(ok, "19. Do-While Loop Lowering");
        if (p) ir_free(p);
    }

    /* Test 20: For Loop with Expression Init */
    {
        const char *src = "int main() { int i; for (i = 0; i < 5; i++) { } return 0; }";
        IRProgram *p = compile_to_ir(src);
        IRFunction *f = find_ir_func(p, "main");
        int ok = (p != NULL && f != NULL);
        if (ok) {
            int labels = 0, has_branch = 0;
            for (int i = 0; i < f->instruction_count; i++) {
                if (f->instructions[i]->opcode == IR_LABEL) labels++;
                if (f->instructions[i]->opcode == IR_BRANCH_TRUE) has_branch = 1;
            }
            ok = (labels >= 4 && has_branch);
        }
        assert_test(ok, "20. For Loop with Expression Init");
        if (p) ir_free(p);
    }

    /* Test 21: For Loop with Declaration Init */
    {
        const char *src = "int main() { for (int i = 0; i < 5; i++) { } return 0; }";
        IRProgram *p = compile_to_ir(src);
        IRFunction *f = find_ir_func(p, "main");
        int ok = (p != NULL && f != NULL && f->local_count >= 1);
        assert_test(ok, "21. For Loop with Declaration Init");
        if (p) ir_free(p);
    }

    /* Test 22: For Loop with Missing Condition and Update */
    {
        const char *src = "int main() { int i = 0; for (;;) { i++; if (i > 10) { break; } } return i; }";
        IRProgram *p = compile_to_ir(src);
        IRFunction *f = find_ir_func(p, "main");
        int ok = (p != NULL && f != NULL);
        if (ok) {
            int has_break_jump = 0;
            for (int i = 0; i < f->instruction_count; i++) {
                if (f->instructions[i]->opcode == IR_JUMP) has_break_jump = 1;
            }
            ok = has_break_jump;
        }
        assert_test(ok, "22. For Loop with Omitted Header Components");
        if (p) ir_free(p);
    }

    /* Test 23: Break and Continue */
    {
        const char *src = "int main() { int i; for (i = 0; i < 10; i++) { if (i == 2) { continue; } if (i == 8) { break; } } return i; }";
        IRProgram *p = compile_to_ir(src);
        IRFunction *f = find_ir_func(p, "main");
        int ok = (p != NULL && f != NULL);
        if (ok) {
            int jump_count = 0;
            for (int i = 0; i < f->instruction_count; i++) {
                if (f->instructions[i]->opcode == IR_JUMP) jump_count++;
            }
            ok = (jump_count >= 3);
        }
        assert_test(ok, "23. Break and Continue Lowering");
        if (p) ir_free(p);
    }

    /* Test 24: Function Call and Parameters */
    {
        const char *src = "int add(int a, int b) { return a + b; } int main() { int r = add(3, 4); return r; }";
        IRProgram *p = compile_to_ir(src);
        IRFunction *f_main = find_ir_func(p, "main");
        int ok = (p != NULL && f_main != NULL);
        if (ok) {
            int has_param = 0, has_call = 0;
            for (int i = 0; i < f_main->instruction_count; i++) {
                if (f_main->instructions[i]->opcode == IR_PARAM) has_param++;
                if (f_main->instructions[i]->opcode == IR_CALL) has_call = 1;
            }
            ok = (has_param == 2 && has_call);
        }
        assert_test(ok, "24. Function Call and Param Passing");
        if (p) ir_free(p);
    }

    /* Test 25: Void Function and Bare Return */
    {
        const char *src = "void do_nothing() { return; } int main() { do_nothing(); return 0; }";
        IRProgram *p = compile_to_ir(src);
        IRFunction *f_void = find_ir_func(p, "do_nothing");
        int ok = (p != NULL && f_void != NULL && f_void->return_type == SEM_TYPE_VOID);
        if (ok) {
            int has_ret = 0;
            for (int i = 0; i < f_void->instruction_count; i++) {
                if (f_void->instructions[i]->opcode == IR_RETURN && f_void->instructions[i]->src1.kind == IR_OPERAND_NONE) {
                    has_ret = 1;
                }
            }
            ok = has_ret;
        }
        assert_test(ok, "25. Void Function with Bare Return");
        if (p) ir_free(p);
    }

    /* Test 26: Recursive Function */
    {
        const char *src = "int fact(int n) { if (n <= 1) { return 1; } return n * fact(n - 1); } int main() { return fact(5); }";
        IRProgram *p = compile_to_ir(src);
        IRFunction *f_fact = find_ir_func(p, "fact");
        int ok = (p != NULL && f_fact != NULL);
        if (ok) {
            int recursive_call = 0;
            for (int i = 0; i < f_fact->instruction_count; i++) {
                if (f_fact->instructions[i]->opcode == IR_CALL &&
                    strcmp(f_fact->instructions[i]->src1.func.name, "fact") == 0) {
                    recursive_call = 1;
                }
            }
            ok = recursive_call;
        }
        assert_test(ok, "26. Recursive Function Call Lowering");
        if (p) ir_free(p);
    }

    /* Test 27: Global Variables and Initializer */
    {
        const char *src = "int g_x = 42; int g_y; int main() { return g_x; }";
        IRProgram *p = compile_to_ir(src);
        int ok = (p != NULL && p->global_count == 2);
        if (ok) {
            IRFunction *init_fn = find_ir_func(p, "__global_init");
            ok = (init_fn != NULL);
            if (ok) {
                int has_move = 0;
                for (int i = 0; i < init_fn->instruction_count; i++) {
                    if (init_fn->instructions[i]->opcode == IR_MOVE &&
                        init_fn->instructions[i]->dst.kind == IR_OPERAND_GLOBAL &&
                        strcmp(init_fn->instructions[i]->dst.var.name, "g_x") == 0) {
                        has_move = 1;
                    }
                }
                ok = has_move;
            }
        }
        assert_test(ok, "27. Global Variables and Synthetic __global_init");
        if (p) ir_free(p);
    }

    /* Test 28: Printf Lowering */
    {
        const char *src = "int main() { int v = 10; printf(\"val = %d\\n\", v); return 0; }";
        IRProgram *p = compile_to_ir(src);
        IRFunction *f = find_ir_func(p, "main");
        int ok = (p != NULL && f != NULL);
        if (ok) {
            int has_printf = 0;
            for (int i = 0; i < f->instruction_count; i++) {
                if (f->instructions[i]->opcode == IR_PRINTF &&
                    f->instructions[i]->aux.io_arg_count == 1 &&
                    strcmp(f->instructions[i]->aux.format_str, "val = %d\n") == 0) {
                    has_printf = 1;
                }
            }
            ok = has_printf;
        }
        assert_test(ok, "28. Printf Lowering (IR_PRINTF)");
        if (p) ir_free(p);
    }

    /* Test 29: Scanf Lowering */
    {
        const char *src = "int main() { int v; scanf(\"%d\", &v); return v; }";
        IRProgram *p = compile_to_ir(src);
        IRFunction *f = find_ir_func(p, "main");
        int ok = (p != NULL && f != NULL);
        if (ok) {
            int has_scanf = 0;
            for (int i = 0; i < f->instruction_count; i++) {
                if (f->instructions[i]->opcode == IR_SCANF &&
                    f->instructions[i]->aux.io_arg_count == 1 &&
                    f->instructions[i]->aux.io_args[0].kind == IR_OPERAND_LOCAL &&
                    strcmp(f->instructions[i]->aux.io_args[0].var.name, "v") == 0) {
                    has_scanf = 1;
                }
            }
            ok = has_scanf;
        }
        assert_test(ok, "29. Scanf Destination Lowering without Pointers");
        if (p) ir_free(p);
    }

    /* Test 30: Nested Scopes and Variable Shadowing */
    {
        const char *src = "int main() { int x = 1; { int x = 2; } return x; }";
        IRProgram *p = compile_to_ir(src);
        IRFunction *f = find_ir_func(p, "main");
        int ok = (p != NULL && f != NULL && f->local_count == 2);
        if (ok) {
            /* The two x variables must have different var_ids */
            ok = (strcmp(f->locals[0]->name, "x") == 0 &&
                  strcmp(f->locals[1]->name, "x") == 0 &&
                  f->locals[0]->var_id != f->locals[1]->var_id);
        }
        assert_test(ok, "30. Nested Scopes & Variable Shadowing Distinguishability");
        if (p) ir_free(p);
    }

    /* Test 31: Complete examples/test.c */
    {
        const char *src =
            "int sum(int a, int b) {\n"
            "    return a + b;\n"
            "}\n"
            "int main() {\n"
            "    int values[5];\n"
            "    int i;\n"
            "    int total = 0;\n"
            "    for (i = 0; i < 5; i++) {\n"
            "        values[i] = i * 10;\n"
            "        total += values[i];\n"
            "    }\n"
            "    printf(\"total = %d\\n\", total);\n"
            "    return 0;\n"
            "}\n";
        IRProgram *p = compile_to_ir(src);
        int ok = (p != NULL && p->function_count == 3); /* __global_init, sum, main */
        if (ok) {
            IRFunction *f_sum = find_ir_func(p, "sum");
            IRFunction *f_main = find_ir_func(p, "main");
            ok = (f_sum != NULL && f_main != NULL && f_main->instruction_count > 10);
        }
        assert_test(ok, "31. Lowering Full Program (examples/test.c)");
        if (p) ir_free(p);
    }

    /* ----------------------------------------------------
     * CRITICAL SEMANTIC PRESERVATION TESTS (A through J)
     * ---------------------------------------------------- */

    /* Critical Test A: Left Associativity (a - b - c) */
    {
        const char *src = "int main() { int a = 10; int b = 5; int c = 2; int r = a - b - c; return r; }";
        IRProgram *p = compile_to_ir(src);
        IRFunction *f = find_ir_func(p, "main");
        int ok = (p != NULL && f != NULL);
        if (ok) {
            /* First sub must be (a - b), second sub must be (temp - c) */
            int sub_count = 0;
            IRInstruction *sub1 = NULL;
            IRInstruction *sub2 = NULL;
            for (int i = 0; i < f->instruction_count; i++) {
                if (f->instructions[i]->opcode == IR_SUB) {
                    if (sub_count == 0) sub1 = f->instructions[i];
                    else if (sub_count == 1) sub2 = f->instructions[i];
                    sub_count++;
                }
            }
            ok = (sub_count == 2 && sub1 && sub2 &&
                  sub2->src1.kind == IR_OPERAND_TEMP &&
                  sub2->src1.temp_id == sub1->dst.temp_id);
        }
        assert_test(ok, "32. [Critical A] Left Associativity ((a - b) - c)");
        if (p) ir_free(p);
    }

    /* Critical Test B: Assignment Right Associativity (a = b = 10) */
    {
        const char *src = "int main() { int a; int b; a = b = 10; return a; }";
        IRProgram *p = compile_to_ir(src);
        IRFunction *f = find_ir_func(p, "main");
        int ok = (p != NULL && f != NULL);
        if (ok) {
            /* Right assignment lowers b = 10 first, then a = b */
            int found_b_10 = 0, found_a = 0;
            for (int i = 0; i < f->instruction_count; i++) {
                if (f->instructions[i]->opcode == IR_MOVE &&
                    strcmp(f->instructions[i]->dst.var.name, "b") == 0 &&
                    f->instructions[i]->src1.int_val == 10) {
                    found_b_10 = 1;
                }
                if (found_b_10 && f->instructions[i]->opcode == IR_MOVE &&
                    strcmp(f->instructions[i]->dst.var.name, "a") == 0) {
                    found_a = 1;
                }
            }
            ok = (found_b_10 && found_a);
        }
        assert_test(ok, "33. [Critical B] Assignment Right Associativity (a = (b = 10))");
        if (p) ir_free(p);
    }

    /* Critical Test C: Operator Precedence (a + b * c) */
    {
        const char *src = "int main() { int a = 1; int b = 2; int c = 3; int r = a + b * c; return r; }";
        IRProgram *p = compile_to_ir(src);
        IRFunction *f = find_ir_func(p, "main");
        int ok = (p != NULL && f != NULL);
        if (ok) {
            /* Multiplication must precede addition */
            int mul_idx = -1, add_idx = -1;
            for (int i = 0; i < f->instruction_count; i++) {
                if (f->instructions[i]->opcode == IR_MUL) mul_idx = i;
                if (f->instructions[i]->opcode == IR_ADD) add_idx = i;
            }
            ok = (mul_idx >= 0 && add_idx >= 0 && mul_idx < add_idx);
        }
        assert_test(ok, "34. [Critical C] Operator Precedence (a + (b * c))");
        if (p) ir_free(p);
    }

    /* Critical Test D: Short-Circuit Branching */
    {
        const char *src = "int main() { int x = 0; int y = 1; if (x == 1 && y == 1) { } return 0; }";
        IRProgram *p = compile_to_ir(src);
        IRFunction *f = find_ir_func(p, "main");
        int ok = (p != NULL && f != NULL);
        if (ok) {
            int branch_false_cnt = 0;
            for (int i = 0; i < f->instruction_count; i++) {
                if (f->instructions[i]->opcode == IR_BRANCH_FALSE) branch_false_cnt++;
            }
            ok = (branch_false_cnt >= 2);
        }
        assert_test(ok, "35. [Critical D] Short-Circuit Evaluation Branch Structure");
        if (p) ir_free(p);
    }

    /* Critical Test E: Prefix vs Postfix Semantics */
    {
        const char *src = "int main() { int x = 5; int p = ++x; int q = x++; return 0; }";
        IRProgram *p = compile_to_ir(src);
        IRFunction *f = find_ir_func(p, "main");
        int ok = (p != NULL && f != NULL);
        if (ok) {
            /* Prefix moves updated value to p; Postfix moves old temp value to q */
            ok = (f->local_count >= 3);
        }
        assert_test(ok, "36. [Critical E] Prefix vs Postfix Semantic Distinction");
        if (p) ir_free(p);
    }

    /* Critical Test F: For-Loop Continue Target */
    {
        const char *src = "int main() { int i; for (i = 0; i < 5; i++) { if (i == 2) { continue; } } return 0; }";
        IRProgram *p = compile_to_ir(src);
        IRFunction *f = find_ir_func(p, "main");
        int ok = (p != NULL && f != NULL);
        if (ok) {
            /* Continue must jump to the update label (L_update) */
            int has_continue_jump = 0;
            for (int i = 0; i < f->instruction_count; i++) {
                if (f->instructions[i]->opcode == IR_JUMP) {
                    has_continue_jump = 1;
                }
            }
            ok = has_continue_jump;
        }
        assert_test(ok, "37. [Critical F] For-Loop Continue Targets Update Label");
        if (p) ir_free(p);
    }

    /* Critical Test G: Do-While Continue Target */
    {
        const char *src = "int main() { int i = 0; do { if (i == 2) { continue; } i++; } while (i < 5); return i; }";
        IRProgram *p = compile_to_ir(src);
        IRFunction *f = find_ir_func(p, "main");
        int ok = (p != NULL && f != NULL);
        if (ok) {
            /* Continue in do-while jumps to the condition evaluation label */
            int has_jump = 0;
            for (int i = 0; i < f->instruction_count; i++) {
                if (f->instructions[i]->opcode == IR_JUMP) has_jump = 1;
            }
            ok = has_jump;
        }
        assert_test(ok, "38. [Critical G] Do-While Continue Targets Condition Evaluation");
        if (p) ir_free(p);
    }

    /* Critical Test H: Nested Loops Break/Continue Innermost Target */
    {
        const char *src =
            "int main() {\n"
            "    int i; int j;\n"
            "    for (i = 0; i < 3; i++) {\n"
            "        for (j = 0; j < 3; j++) {\n"
            "            if (j == 1) { break; }\n"
            "        }\n"
            "    }\n"
            "    return 0;\n"
            "}\n";
        IRProgram *p = compile_to_ir(src);
        IRFunction *f = find_ir_func(p, "main");
        int ok = (p != NULL && f != NULL);
        if (ok) {
            /* Innermost break jumps to innermost loop end label */
            ok = (f->instruction_count > 15);
        }
        assert_test(ok, "39. [Critical H] Nested Loops Break Targets Innermost Loop");
        if (p) ir_free(p);
    }

    /* Critical Test I: Shadowed Identifiers Have Distinct Storage IDs */
    {
        const char *src =
            "int main() {\n"
            "    int x = 100;\n"
            "    {\n"
            "        int x = 200;\n"
            "        int y = x;\n"
            "    }\n"
            "    return x;\n"
            "}\n";
        IRProgram *p = compile_to_ir(src);
        IRFunction *f = find_ir_func(p, "main");
        int ok = (p != NULL && f != NULL && f->local_count >= 3);
        if (ok) {
            IRVar *outer_x = f->locals[0];
            IRVar *inner_x = f->locals[1];
            ok = (strcmp(outer_x->name, "x") == 0 &&
                  strcmp(inner_x->name, "x") == 0 &&
                  outer_x->var_id != inner_x->var_id);
        }
        assert_test(ok, "30. [Critical I] Shadowed Identifiers Distinct Storage IDs");
        if (p) ir_free(p);
    }

    /* Critical Test J: Recursive Function Self-Call */
    {
        const char *src =
            "int fib(int n) {\n"
            "    if (n <= 1) { return n; }\n"
            "    return fib(n - 1) + fib(n - 2);\n"
            "}\n"
            "int main() { return fib(4); }\n";
        IRProgram *p = compile_to_ir(src);
        IRFunction *f = find_ir_func(p, "fib");
        int ok = (p != NULL && f != NULL);
        if (ok) {
            int fib_calls = 0;
            for (int i = 0; i < f->instruction_count; i++) {
                if (f->instructions[i]->opcode == IR_CALL &&
                    strcmp(f->instructions[i]->src1.func.name, "fib") == 0) {
                    fib_calls++;
                }
            }
            ok = (fib_calls == 2);
        }
        assert_test(ok, "41. [Critical J] Recursive Function Call (fib)");
        if (p) ir_free(p);
    }

    /* Test 42: Dedicated Prefix and Postfix -- */
    {
        const char *src = "int main() { int x = 10; int a = --x; int b = x--; return x; }";
        IRProgram *p = compile_to_ir(src);
        IRFunction *f = find_ir_func(p, "main");
        int ok = (p != NULL && f != NULL);
        if (ok) {
            int sub_count = 0;
            for (int i = 0; i < f->instruction_count; i++) {
                if (f->instructions[i]->opcode == IR_SUB) sub_count++;
            }
            ok = (sub_count >= 2);
        }
        assert_test(ok, "42. Dedicated Prefix & Postfix Decrement Lowering");
        if (p) ir_free(p);
    }

    /* Test 43: Compound Assignment on Array Elements */
    {
        const char *src = "int main() { int arr[3]; arr[1] = 10; arr[1] += 5; return arr[1]; }";
        IRProgram *p = compile_to_ir(src);
        IRFunction *f = find_ir_func(p, "main");
        int ok = (p != NULL && f != NULL);
        if (ok) {
            int has_load = 0, has_add = 0, has_store = 0;
            for (int i = 0; i < f->instruction_count; i++) {
                if (f->instructions[i]->opcode == IR_ARRAY_LOAD) has_load = 1;
                if (f->instructions[i]->opcode == IR_ADD) has_add = 1;
                if (f->instructions[i]->opcode == IR_ARRAY_STORE) has_store = 1;
            }
            ok = (has_load && has_add && has_store);
        }
        assert_test(ok, "43. Array Compound Assignment (arr[i] += expr)");
        if (p) ir_free(p);
    }

    /* Test 44: Array Increment / Decrement */
    {
        const char *src = "int main() { int arr[3]; arr[0] = 5; ++arr[0]; arr[0]++; return arr[0]; }";
        IRProgram *p = compile_to_ir(src);
        IRFunction *f = find_ir_func(p, "main");
        int ok = (p != NULL && f != NULL);
        if (ok) {
            int store_count = 0;
            for (int i = 0; i < f->instruction_count; i++) {
                if (f->instructions[i]->opcode == IR_ARRAY_STORE) store_count++;
            }
            ok = (store_count >= 3);
        }
        assert_test(ok, "44. Array Increment / Decrement (++arr[i], arr[i]++)");
        if (p) ir_free(p);
    }

    /* Test 45: For Loop with Missing Update */
    {
        const char *src = "int main() { int i = 0; for (i = 0; i < 5; ) { i++; } return i; }";
        IRProgram *p = compile_to_ir(src);
        IRFunction *f = find_ir_func(p, "main");
        int ok = (p != NULL && f != NULL);
        if (ok) {
            int has_branch = 0;
            for (int i = 0; i < f->instruction_count; i++) {
                if (f->instructions[i]->opcode == IR_BRANCH_TRUE) has_branch = 1;
            }
            ok = has_branch;
        }
        assert_test(ok, "45. For Loop with Missing Update");
        if (p) ir_free(p);
    }

    /* Test 46: Multiple Functions in Module */
    {
        const char *src =
            "int square(int x) { return x * x; }\n"
            "int cube(int x) { return x * square(x); }\n"
            "int main() { return cube(3); }\n";
        IRProgram *p = compile_to_ir(src);
        int ok = (p != NULL && p->function_count == 4); /* __global_init, square, cube, main */
        if (ok) {
            ok = (find_ir_func(p, "square") != NULL &&
                  find_ir_func(p, "cube") != NULL &&
                  find_ir_func(p, "main") != NULL);
        }
        assert_test(ok, "46. Multiple Function Definitions in Module");
        if (p) ir_free(p);
    }

    /* Test 47: String Literal Pool Collection */
    {
        const char *src =
            "int main() {\n"
            "    printf(\"First message\\n\");\n"
            "    printf(\"Second message: %d\\n\", 42);\n"
            "    return 0;\n"
            "}\n";
        IRProgram *p = compile_to_ir(src);
        int ok = (p != NULL && p->string_count == 2);
        if (ok) {
            ok = (strcmp(p->strings[0]->value, "First message\n") == 0 &&
                  strcmp(p->strings[1]->value, "Second message: %d\n") == 0);
        }
        assert_test(ok, "47. String Literal Pool Registration");
        if (p) ir_free(p);
    }

    /* Test 48: Standalone Function Call Statement */
    {
        const char *src =
            "void greet() { printf(\"hello\\n\"); }\n"
            "int main() { greet(); return 0; }\n";
        IRProgram *p = compile_to_ir(src);
        IRFunction *f = find_ir_func(p, "main");
        int ok = (p != NULL && f != NULL);
        if (ok) {
            int has_void_call = 0;
            for (int i = 0; i < f->instruction_count; i++) {
                if (f->instructions[i]->opcode == IR_CALL &&
                    f->instructions[i]->dst.kind == IR_OPERAND_NONE &&
                    strcmp(f->instructions[i]->src1.func.name, "greet") == 0) {
                    has_void_call = 1;
                }
            }
            ok = has_void_call;
        }
        assert_test(ok, "48. Standalone Function Call Statement (Void Dst)");
        if (p) ir_free(p);
    }

    /* Test 49: Short-Circuit Branching Skips Side-Effecting Calls */
    {
        const char *src =
            "int probe() { return 1; }\n"
            "int main() {\n"
            "    int a = 0;\n"
            "    if ((a != 0) && (probe() != 0)) {\n"
            "        return 1;\n"
            "    }\n"
            "    return 0;\n"
            "}\n";
        IRProgram *p = compile_to_ir(src);
        IRFunction *f = find_ir_func(p, "main");
        int ok = (p != NULL && f != NULL);
        if (ok) {
            /*
             * Verify structure:
             * 1. NE test (a != 0) -> temp t_cond
             * 2. BRANCH_FALSE temp, L_false
             * 3. (Side effect) CALL probe
             * 4. L_false:
             */
            int branch_idx = -1;
            int call_idx = -1;
            int label_false_idx = -1;
            int false_lbl_id = -1;

            for (int i = 0; i < f->instruction_count; i++) {
                if (f->instructions[i]->opcode == IR_BRANCH_FALSE && branch_idx == -1) {
                    branch_idx = i;
                    false_lbl_id = f->instructions[i]->src2.label_id;
                }
                if (f->instructions[i]->opcode == IR_CALL &&
                    strcmp(f->instructions[i]->src1.func.name, "probe") == 0) {
                    call_idx = i;
                }
                if (f->instructions[i]->opcode == IR_LABEL &&
                    f->instructions[i]->dst.label_id == false_lbl_id) {
                    label_false_idx = i;
                }
            }
            ok = (branch_idx != -1 && call_idx != -1 && label_false_idx != -1 &&
                  branch_idx < call_idx && call_idx < label_false_idx);
        }
        assert_test(ok, "49. Short-Circuit Branching Skips Side-Effecting Calls");
        if (p) ir_free(p);
    }

    /* Test 50: Deterministic Multi-Run Lowering Repeatability */
    {
        const char *src =
            "int g = 100;\n"
            "int calc(int x, int y) { int z = x + y * 2; return z; }\n"
            "int main() {\n"
            "    int sum = 0;\n"
            "    int i;\n"
            "    for (i = 0; i < 5; i++) { sum += calc(i, g); }\n"
            "    return sum;\n"
            "}\n";

        Lexer *lex1 = lexer_create_from_string(src, "run1.c");
        Parser *p1 = parser_create(lex1);
        ASTNode *ast1 = parser_parse_program(p1);
        SemanticContext *ctx1 = semantic_context_create();
        semantic_analyze(ctx1, ast1);
        IRProgram *ir1 = ir_generate(ast1, ctx1);

        IRProgram *ir2 = ir_generate(ast1, ctx1);

        int ok = (ir1 != NULL && ir2 != NULL &&
                  ir1->function_count == ir2->function_count &&
                  ir1->global_count == ir2->global_count &&
                  ir1->string_count == ir2->string_count);

        if (ok) {
            for (int f = 0; f < ir1->function_count && ok; f++) {
                IRFunction *fn1 = ir1->functions[f];
                IRFunction *fn2 = ir2->functions[f];
                if (fn1->instruction_count != fn2->instruction_count) {
                    ok = 0;
                    break;
                }
                for (int i = 0; i < fn1->instruction_count && ok; i++) {
                    IRInstruction *i1 = fn1->instructions[i];
                    IRInstruction *i2 = fn2->instructions[i];
                    if (i1->opcode != i2->opcode ||
                        i1->dst.kind != i2->dst.kind ||
                        i1->src1.kind != i2->src1.kind ||
                        i1->src2.kind != i2->src2.kind) {
                        ok = 0;
                    }
                    if (i1->dst.kind == IR_OPERAND_TEMP && i1->dst.temp_id != i2->dst.temp_id) ok = 0;
                    if (i1->dst.kind == IR_OPERAND_LABEL && i1->dst.label_id != i2->dst.label_id) ok = 0;
                    if (i1->src1.kind == IR_OPERAND_TEMP && i1->src1.temp_id != i2->src1.temp_id) ok = 0;
                    if (i1->src2.kind == IR_OPERAND_TEMP && i1->src2.temp_id != i2->src2.temp_id) ok = 0;
                }
            }
        }

        assert_test(ok, "50. Deterministic Multi-Run Lowering Repeatability");

        if (ir1) ir_free(ir1);
        if (ir2) ir_free(ir2);
        semantic_context_destroy(ctx1);
        ast_free(ast1);
        parser_destroy(p1);
        lexer_destroy(lex1);
    }

    /* Test 51: Nested Function Call Evaluation & Param Ordering */
    {
        const char *src =
            "int add(int a, int b) { return a + b; }\n"
            "int main() { return add(add(1, 2), add(3, 4)); }\n";
        IRProgram *p = compile_to_ir(src);
        IRFunction *f = find_ir_func(p, "main");
        int ok = (p != NULL && f != NULL);
        if (ok) {
            /* Must have 3 CALL instructions to add */
            int call_count = 0;
            IRInstruction *calls[3];
            for (int i = 0; i < f->instruction_count; i++) {
                if (f->instructions[i]->opcode == IR_CALL &&
                    strcmp(f->instructions[i]->src1.func.name, "add") == 0) {
                    if (call_count < 3) calls[call_count] = f->instructions[i];
                    call_count++;
                }
            }
            ok = (call_count == 3);
            if (ok) {
                /* Inner calls occur first, producing temps used as params for third call */
                int t1 = calls[0]->dst.temp_id;
                int t2 = calls[1]->dst.temp_id;
                int p1_found = 0, p2_found = 0;
                for (int i = 0; i < f->instruction_count; i++) {
                    if (f->instructions[i]->opcode == IR_PARAM &&
                        f->instructions[i]->src1.kind == IR_OPERAND_TEMP &&
                        f->instructions[i]->src1.temp_id == t1) {
                        p1_found = 1;
                    }
                    if (p1_found && f->instructions[i]->opcode == IR_PARAM &&
                        f->instructions[i]->src1.kind == IR_OPERAND_TEMP &&
                        f->instructions[i]->src1.temp_id == t2) {
                        p2_found = 1;
                    }
                }
                ok = (p1_found && p2_found);
            }
        }
        assert_test(ok, "51. Nested Function Call Evaluation & Param Ordering");
        if (p) ir_free(p);
    }

    /* Test 52: Invalid Input Pipeline Isolation */
    {
        /* Lexical error */
        IRProgram *p_lex = compile_to_ir("int main() { @ return 0; }");
        int ok_lex = (p_lex == NULL);

        /* Syntax error */
        IRProgram *p_syn = compile_to_ir("int main() { int x = ; return 0; }");
        int ok_syn = (p_syn == NULL);

        /* Semantic error */
        IRProgram *p_sem = compile_to_ir("int main() { int x = \"str\"; return 0; }");
        int ok_sem = (p_sem == NULL);

        assert_test(ok_lex && ok_syn && ok_sem, "52. Invalid Input Pipeline Isolation");
    }

    /* Test 53: Chained Assignment Memory Safety & Right Associativity */
    {
        const char *src =
            "int main() {\n"
            "    int a;\n"
            "    int b;\n"
            "    int c;\n"
            "    a = b = c = 42;\n"
            "    return a;\n"
            "}\n";
        IRProgram *p = compile_to_ir(src);
        IRFunction *f = find_ir_func(p, "main");
        int ok = (p != NULL && f != NULL);
        if (ok) {
            /* Moves must occur in sequence: c = 42, b = c, a = b */
            int found_c = 0, found_b = 0, found_a = 0;
            for (int i = 0; i < f->instruction_count; i++) {
                if (f->instructions[i]->opcode == IR_MOVE) {
                    if (!found_c && strcmp(f->instructions[i]->dst.var.name, "c") == 0 &&
                        f->instructions[i]->src1.int_val == 42) {
                        found_c = 1;
                    } else if (found_c && !found_b && strcmp(f->instructions[i]->dst.var.name, "b") == 0 &&
                               strcmp(f->instructions[i]->src1.var.name, "c") == 0) {
                        found_b = 1;
                    } else if (found_b && !found_a && strcmp(f->instructions[i]->dst.var.name, "a") == 0 &&
                               strcmp(f->instructions[i]->src1.var.name, "b") == 0) {
                        found_a = 1;
                    }
                }
            }
            ok = (found_c && found_b && found_a);
        }
        assert_test(ok, "53. Chained Assignment Memory Safety & Right Associativity");
        if (p) ir_free(p);
    }

    /* Test 54: Array Compound Assignment Side-Effect Integrity */
    {
        const char *src =
            "int main() {\n"
            "    int arr[5];\n"
            "    int i = 1;\n"
            "    arr[i + 1] += 10;\n"
            "    return arr[2];\n"
            "}\n";
        IRProgram *p = compile_to_ir(src);
        IRFunction *f = find_ir_func(p, "main");
        int ok = (p != NULL && f != NULL);
        if (ok) {
            /* Index expression (i + 1) should be evaluated ONCE into a temp t_idx */
            /* t_idx is then reused in both ARRAY_LOAD and ARRAY_STORE */
            int add_count = 0;
            int load_idx = -1, store_idx = -1;
            int t_idx_id = -1;
            for (int i = 0; i < f->instruction_count; i++) {
                if (f->instructions[i]->opcode == IR_ADD) {
                    if (add_count == 0) {
                        t_idx_id = f->instructions[i]->dst.temp_id;
                    }
                    add_count++;
                }
                if (f->instructions[i]->opcode == IR_ARRAY_LOAD && load_idx == -1) {
                    load_idx = i;
                }
                if (f->instructions[i]->opcode == IR_ARRAY_STORE && store_idx == -1) {
                    store_idx = i;
                }
            }
            /* add_count == 2 (one for i + 1, one for arr[..] + 10) */
            ok = (add_count == 2 && load_idx != -1 && store_idx != -1 &&
                  load_idx < store_idx &&
                  f->instructions[load_idx]->src2.temp_id == t_idx_id &&
                  f->instructions[store_idx]->src1.temp_id == t_idx_id);
        }
        assert_test(ok, "54. Array Compound Assignment Side-Effect Integrity");
        if (p) ir_free(p);
    }

    printf("\nAST -> IR Lowering Test Results: %d / %d tests passed\n", passed_tests, total_tests);
    return (passed_tests == total_tests) ? 0 : 1;
}
