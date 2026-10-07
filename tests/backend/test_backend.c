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
#include "interpreter.h"
#include "backend.h"

static int total_tests = 0;
static int passed_tests = 0;

static void record_result(int condition, const char *test_name) {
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
 * Compile source C code string through lexer -> parser -> semantic analysis -> IR generation.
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
 * Run source with Native Backend
 */
static int run_backend_source(const char *source,
                              const char *stdin_input,
                              char *stdout_buf,
                              size_t buf_size,
                              int *out_exit_code) {
    IRProgram *prog = compile_to_ir(source);
    if (!prog) return -1;

    BackendConfig cfg = backend_default_config();
    int status = backend_compile_and_run_extended(prog, stdin_input, stdout_buf, buf_size, out_exit_code, &cfg);

    ir_free(prog);
    return status;
}

/*
 * Run source with Interpreter
 */
static int run_interp_source(const char *source,
                             const char *stdin_input,
                             char *stdout_buf,
                             size_t buf_size,
                             int *out_exit_code) {
    IRProgram *prog = compile_to_ir(source);
    if (!prog) return -1;

    Interpreter *interp = interpreter_create(prog);
    if (!interp) {
        ir_free(prog);
        return -2;
    }

    FILE *fin = NULL;
    FILE *fout = NULL;
    const char *stdin_path = "build/btest_interp_in.tmp";
    const char *stdout_path = "build/btest_interp_out.tmp";

    if (stdin_input) {
        fin = fopen(stdin_path, "w+");
        if (fin) {
            fputs(stdin_input, fin);
            rewind(fin);
        }
    }

    if (stdout_buf && buf_size > 0) {
        fout = fopen(stdout_path, "w+");
    }

    interpreter_set_streams(interp, fin ? fin : stdin, fout ? fout : stdout, NULL);

    int exit_code = 0;
    int status = interpreter_run(interp, &exit_code);

    if (out_exit_code) {
        *out_exit_code = exit_code;
    }

    if (fout && stdout_buf && buf_size > 0) {
        fflush(fout);
        rewind(fout);
        size_t n = fread(stdout_buf, 1, buf_size - 1, fout);
        stdout_buf[n] = '\0';
        fclose(fout);
        remove(stdout_path);
    }

    if (fin) {
        fclose(fin);
        remove(stdin_path);
    }

    interpreter_destroy(interp);
    ir_free(prog);
    return status;
}

/*
 * Assert that Native execution matches expected exit code and stdout
 */
static void assert_native(const char *test_name,
                          const char *source,
                          const char *stdin_input,
                          int expected_exit,
                          const char *expected_stdout) {
    char out_buf[1024] = {0};
    int exit_code = 0;
    int status = run_backend_source(source, stdin_input, out_buf, sizeof(out_buf), &exit_code);

    int ok = (status == 0 && exit_code == expected_exit);
    if (expected_stdout != NULL) {
        ok = ok && (strcmp(out_buf, expected_stdout) == 0);
    }

    record_result(ok, test_name);
}

/*
 * Assert that Interpreter and Native execution match each other
 */
static void assert_equiv(const char *test_name, const char *source, const char *stdin_input) {
    char interp_out[1024] = {0};
    char native_out[1024] = {0};
    int interp_exit = 0;
    int native_exit = 0;

    int interp_res = run_interp_source(source, stdin_input, interp_out, sizeof(interp_out), &interp_exit);
    int native_res = run_backend_source(source, stdin_input, native_out, sizeof(native_out), &native_exit);

    int ok = (interp_res == 0 && native_res == 0 &&
              interp_exit == native_exit &&
              strcmp(interp_out, native_out) == 0);

    if (!ok) {
        printf("\n  [EQUIV MISMATCH]:\n");
        printf("    Interp: status=%d, exit=%d, out=\"%s\"\n", interp_res, interp_exit, interp_out);
        printf("    Native: status=%d, exit=%d, out=\"%s\"\n", native_res, native_exit, native_out);
    }

    record_result(ok, test_name);
}

/* ========================================================================= */
/* Test Cases                                                                */
/* ========================================================================= */

static void test_01_minimal_main(void) {
    const char *src = "int main() { return 0; }";
    assert_native("Minimal main returning 0", src, NULL, 0, NULL);
}

static void test_02_return_positive_int(void) {
    const char *src = "int main() { return 42; }";
    assert_native("Return positive integer 42", src, NULL, 42, NULL);
}

static void test_03_return_negative_int(void) {
    const char *src = "int main() { return -7; }";
    assert_native("Return negative integer -7", src, NULL, -7, NULL);
}

static void test_04_char_literal_return(void) {
    const char *src = "int main() { char c = 'Z'; return (int)c; }";
    assert_native("Return char literal 'Z' (90)", src, NULL, 90, NULL);
}

static void test_05_simple_arithmetic(void) {
    const char *src = "int main() { int a = 15; int b = 4; return a + b * 2; }";
    assert_native("Simple arithmetic (15 + 4 * 2 = 23)", src, NULL, 23, NULL);
}

static void test_06_arithmetic_all_ops(void) {
    const char *src = "int main() { int a = 20; int b = 6; int c = (a / b) + (a % b) - 1; return c; }";
    assert_native("All arithmetic ops (20/6 + 20%6 - 1 = 4)", src, NULL, 4, NULL);
}

static void test_07_unary_neg_pos_not(void) {
    const char *src =
        "int main() {\n"
        "    int a = 5;\n"
        "    int b = -a;\n"
        "    int c = +b;\n"
        "    if (c == -5) {\n"
        "        if (!(a == 6)) {\n"
        "            return 1;\n"
        "        }\n"
        "    }\n"
        "    return 0;\n"
        "}";
    assert_native("Unary operators (-, +, !)", src, NULL, 1, NULL);
}

static void test_08_relational_comparisons(void) {
    const char *src =
        "int main() {\n"
        "    int score = 0;\n"
        "    if (5 < 10) score = score + 1;\n"
        "    if (10 <= 10) score = score + 2;\n"
        "    if (15 > 20) score = score + 4;\n"
        "    if (20 >= 20) score = score + 8;\n"
        "    if (42 == 42) score = score + 16;\n"
        "    if (42 != 43) score = score + 32;\n"
        "    return score;\n"
        "}";
    assert_native("Relational comparisons (<, <=, >, >=, ==, !=)", src, NULL, 59, NULL);
}

static void test_09_logical_and_short_circuit(void) {
    const char *src =
        "int g = 0;\n"
        "int side_effect() {\n"
        "    g = g + 1;\n"
        "    return 1;\n"
        "}\n"
        "int main() {\n"
        "    if (0 == 1 && side_effect() == 1) {\n"
        "        g = 100;\n"
        "    }\n"
        "    return g;\n"
        "}";
    assert_native("Logical AND short-circuiting", src, NULL, 0, NULL);
}

static void test_10_logical_or_short_circuit(void) {
    const char *src =
        "int g = 0;\n"
        "int side_effect() {\n"
        "    g = g + 1;\n"
        "    return 1;\n"
        "}\n"
        "int main() {\n"
        "    if (1 == 1 || side_effect() == 1) {\n"
        "        /* taken */\n"
        "    }\n"
        "    return g;\n"
        "}";
    assert_native("Logical OR short-circuiting", src, NULL, 0, NULL);
}

static void test_11_if_else_branches(void) {
    const char *src = "int main() { int x = 15; int res = 0; if (x < 10) { res = 1; } else if (x < 20) { res = 2; } else { res = 3; } return res; }";
    assert_native("If-else branches", src, NULL, 2, NULL);
}

static void test_12_while_loop(void) {
    const char *src = "int main() { int s = 0; int i = 1; while (i <= 5) { s += i; i++; } return s; }";
    assert_native("While loop sum (1..5 = 15)", src, NULL, 15, NULL);
}

static void test_13_for_loop_break_continue(void) {
    const char *src = "int main() { int s = 0; int i; for (i = 0; i < 10; i++) { if (i == 2) continue; if (i == 6) break; s += i; } return s; }";
    assert_native("For loop with break and continue", src, NULL, 13, NULL);
}

static void test_14_do_while_loop(void) {
    const char *src = "int main() { int i = 0; int s = 0; do { s += 10; i++; } while (i < 3); return s; }";
    assert_native("Do-while loop execution", src, NULL, 30, NULL);
}

static void test_15_arrays_local(void) {
    const char *src = "int main() { int arr[4]; arr[0] = 5; arr[1] = 10; arr[2] = 15; arr[3] = 20; return arr[1] + arr[3]; }";
    assert_native("Local array indexing (10 + 20 = 30)", src, NULL, 30, NULL);
}

static void test_16_functions_call_and_return(void) {
    const char *src = "int add(int x, int y) { return x + y; } int main() { return add(17, 25); }";
    assert_native("Function call and return (17 + 25 = 42)", src, NULL, 42, NULL);
}

static void test_17_functions_multi_params(void) {
    /* Tests 6 parameters to verify stack parameter passing on Windows x64 */
    const char *src = "int sum6(int a, int b, int c, int d, int e, int f) { return a + b + c + d + e + f; } int main() { return sum6(1, 2, 3, 4, 5, 6); }";
    assert_native("Function with 6 parameters (stack pass)", src, NULL, 21, NULL);
}

static void test_18_recursion_factorial(void) {
    const char *src = "int fact(int n) { if (n <= 1) return 1; return n * fact(n - 1); } int main() { return fact(5); }";
    assert_native("Recursive factorial of 5 (120)", src, NULL, 120, NULL);
}

static void test_19_recursion_fibonacci(void) {
    const char *src = "int fib(int n) { if (n <= 1) return n; return fib(n - 1) + fib(n - 2); } int main() { return fib(8); }";
    assert_native("Recursive Fibonacci of 8 (21)", src, NULL, 21, NULL);
}

static void test_20_global_variables_and_init(void) {
    const char *src = "int g = 100; int main() { g += 25; return g; }";
    assert_native("Global variable with initializer (125)", src, NULL, 125, NULL);
}

static void test_21_global_array(void) {
    const char *src = "int g_arr[3]; int main() { g_arr[0] = 10; g_arr[1] = 20; g_arr[2] = g_arr[0] + g_arr[1]; return g_arr[2]; }";
    assert_native("Global array indexing (30)", src, NULL, 30, NULL);
}

static void test_22_variable_shadowing(void) {
    const char *src = "int x = 50; int main() { int x = 10; { int x = 20; if (x != 20) return 1; } return x; }";
    assert_native("Variable shadowing in nested blocks (10)", src, NULL, 10, NULL);
}

static void test_23_floating_point_arithmetic(void) {
    const char *src = "int main() { float a = 1.5; float b = 2.5; float c = a + b; if (c == 4.0) return 1; return 0; }";
    assert_native("Floating-point addition (1.5 + 2.5 == 4.0)", src, NULL, 1, NULL);
}

static void test_24_type_casts(void) {
    const char *src = "int main() { int a = 7; float f = (float)a; int b = (int)(f + 0.5); return b; }";
    assert_native("Type casting between int and float", src, NULL, 7, NULL);
}

static void test_25_printf_simple(void) {
    const char *src = "int main() { printf(\"Hello %d %s\\n\", 42, \"world\"); return 0; }";
    assert_native("printf simple integer and string", src, NULL, 0, "Hello 42 world\n");
}

static void test_26_printf_float(void) {
    const char *src = "int main() { float f = 3.14; printf(\"pi = %f\\n\", f); return 0; }";
    assert_native("printf float value", src, NULL, 0, "pi = 3.140000\n");
}

static void test_27_scanf_int(void) {
    const char *src = "int main() { int x; scanf(\"%d\", &x); return x; }";
    assert_native("scanf integer input (42)", src, "42\n", 42, NULL);
}

static void test_28_scanf_multiple(void) {
    const char *src = "int main() { int a; int b; scanf(\"%d %d\", &a, &b); return a + b; }";
    assert_native("scanf multiple integers (15 + 27 = 42)", src, "15 27\n", 42, NULL);
}

static void test_29_examples_test_c(void) {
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
    assert_native("examples/test.c conformance run", src, NULL, 0, "total = 100\n");
}

static void test_30_interpreter_equivalence_matrix(void) {
    const char *src =
        "int g = 10;\n"
        "int calc(int x, int y) {\n"
        "    return (x * 2) + (y * 3) + g;\n"
        "}\n"
        "int main() {\n"
        "    int arr[3];\n"
        "    arr[0] = calc(2, 3);\n"
        "    arr[1] = calc(4, 5);\n"
        "    arr[2] = arr[0] + arr[1];\n"
        "    printf(\"r0=%d, r1=%d, r2=%d\\n\", arr[0], arr[1], arr[2]);\n"
        "    return arr[2];\n"
        "}\n";
    assert_equiv("Interpreter vs Native Equivalence Matrix", src, NULL);
}

static void test_31_nested_loops(void) {
    const char *src =
        "int main() {\n"
        "    int total = 0;\n"
        "    int i;\n"
        "    int j;\n"
        "    for (i = 1; i <= 3; i++) {\n"
        "        for (j = 1; j <= 4; j++) {\n"
        "            total = total + i * j;\n"
        "        }\n"
        "    }\n"
        "    return total;\n"
        "}";
    assert_native("Nested for loops execution (60)", src, NULL, 60, NULL);
}

static void test_32_postfix_inc_dec(void) {
    const char *src =
        "int main() {\n"
        "    int a = 5;\n"
        "    int b = a++;\n"
        "    int c = a--;\n"
        "    return b * 100 + c * 10 + a;\n"
        "}";
    assert_native("Postfix ++ and -- operators (565)", src, NULL, 565, NULL);
}

static void test_33_prefix_inc_dec(void) {
    const char *src =
        "int main() {\n"
        "    int a = 5;\n"
        "    int b = ++a;\n"
        "    int c = --a;\n"
        "    return b * 100 + c * 10 + a;\n"
        "}";
    assert_native("Prefix ++ and -- operators (655)", src, NULL, 655, NULL);
}

static void test_34_compound_assignments(void) {
    const char *src =
        "int main() {\n"
        "    int a = 10;\n"
        "    a += 5;\n"
        "    a -= 3;\n"
        "    a *= 2;\n"
        "    a /= 4;\n"
        "    a %= 4;\n"
        "    return a;\n"
        "}";
    assert_native("Compound assignments (+=, -=, *=, /=, %=)", src, NULL, 2, NULL);
}

static void test_35_array_in_loop(void) {
    const char *src =
        "int main() {\n"
        "    int squares[5];\n"
        "    int i;\n"
        "    for (i = 0; i < 5; i++) {\n"
        "        squares[i] = i * i;\n"
        "    }\n"
        "    int sum = 0;\n"
        "    for (i = 0; i < 5; i++) {\n"
        "        sum = sum + squares[i];\n"
        "    }\n"
        "    return sum;\n"
        "}";
    assert_native("Array in loop accumulation (30)", src, NULL, 30, NULL);
}

static void test_36_float_comparisons(void) {
    const char *src =
        "int main() {\n"
        "    float x = 2.5;\n"
        "    float y = 3.5;\n"
        "    if (x < y) {\n"
        "        if (y > x) {\n"
        "            if (x <= 2.5) {\n"
        "                if (y >= 3.5) {\n"
        "                    if (x != y) {\n"
        "                        return 1;\n"
        "                    }\n"
        "                }\n"
        "            }\n"
        "        }\n"
        "    }\n"
        "    return 0;\n"
        "}";
    assert_native("Float comparison operations", src, NULL, 1, NULL);
}

static void test_37_multiple_functions(void) {
    const char *src =
        "int square(int x) {\n"
        "    return x * x;\n"
        "}\n"
        "int sum_of_squares(int a, int b) {\n"
        "    return square(a) + square(b);\n"
        "}\n"
        "int main() {\n"
        "    return sum_of_squares(3, 4);\n"
        "}";
    assert_native("Multiple functions calling each other (25)", src, NULL, 25, NULL);
}

static void test_38_break_in_while(void) {
    const char *src =
        "int main() {\n"
        "    int sum = 0;\n"
        "    int i = 1;\n"
        "    while (i <= 100) {\n"
        "        if (i > 10) break;\n"
        "        sum = sum + i;\n"
        "        i = i + 1;\n"
        "    }\n"
        "    return sum;\n"
        "}";
    assert_native("Break in while loop (55)", src, NULL, 55, NULL);
}

static void test_39_continue_in_while(void) {
    const char *src =
        "int main() {\n"
        "    int sum = 0;\n"
        "    int i = 0;\n"
        "    while (i < 10) {\n"
        "        i = i + 1;\n"
        "        if (i % 2 == 0) continue;\n"
        "        sum = sum + i;\n"
        "    }\n"
        "    return sum;\n"
        "}";
    assert_native("Continue in while loop (25)", src, NULL, 25, NULL);
}

static void test_40_comprehensive_matrix(void) {
    const char *src =
        "int g_val = 5;\n"
        "int multiply_and_add(int a, int b) {\n"
        "    return a * b + g_val;\n"
        "}\n"
        "int main() {\n"
        "    int arr[4];\n"
        "    int i;\n"
        "    int acc = 0;\n"
        "    for (i = 0; i < 4; i++) {\n"
        "        arr[i] = multiply_and_add(i, 10);\n"
        "        acc = acc + arr[i];\n"
        "    }\n"
        "    printf(\"total_acc=%d\\n\", acc);\n"
        "    return acc;\n"
        "}\n";
    assert_equiv("Comprehensive Interpreter vs Native Equivalence Matrix", src, NULL);
}

int main(void) {
    printf("====================================================\n");
    printf("Phase 3.3 Backend Test Suite: Native Code Generation\n");
    printf("====================================================\n\n");

    test_01_minimal_main();
    test_02_return_positive_int();
    test_03_return_negative_int();
    test_04_char_literal_return();
    test_05_simple_arithmetic();
    test_06_arithmetic_all_ops();
    test_07_unary_neg_pos_not();
    test_08_relational_comparisons();
    test_09_logical_and_short_circuit();
    test_10_logical_or_short_circuit();
    test_11_if_else_branches();
    test_12_while_loop();
    test_13_for_loop_break_continue();
    test_14_do_while_loop();
    test_15_arrays_local();
    test_16_functions_call_and_return();
    test_17_functions_multi_params();
    test_18_recursion_factorial();
    test_19_recursion_fibonacci();
    test_20_global_variables_and_init();
    test_21_global_array();
    test_22_variable_shadowing();
    test_23_floating_point_arithmetic();
    test_24_type_casts();
    test_25_printf_simple();
    test_26_printf_float();
    test_27_scanf_int();
    test_28_scanf_multiple();
    test_29_examples_test_c();
    test_30_interpreter_equivalence_matrix();
    test_31_nested_loops();
    test_32_postfix_inc_dec();
    test_33_prefix_inc_dec();
    test_34_compound_assignments();
    test_35_array_in_loop();
    test_36_float_comparisons();
    test_37_multiple_functions();
    test_38_break_in_while();
    test_39_continue_in_while();
    test_40_comprehensive_matrix();

    printf("\n====================================================\n");
    printf("Summary: %d / %d tests passed (%.1f%%)\n",
           passed_tests, total_tests,
           total_tests > 0 ? (100.0 * passed_tests / total_tests) : 0.0);
    printf("====================================================\n");

    return (passed_tests == total_tests) ? 0 : 1;
}
