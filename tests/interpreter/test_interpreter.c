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
 * Execute source code string, capturing exit code, runtime error, and stdout output.
 */
static int run_source_extended(const char *source,
                               const char *stdin_input,
                               int *out_exit_code,
                               RuntimeErrorType *out_error_type,
                               char *out_stdout_buf,
                               size_t buf_size) {
    IRProgram *prog = compile_to_ir(source);
    if (!prog) return -1;

    Interpreter *interp = interpreter_create(prog);
    if (!interp) {
        ir_free(prog);
        return -2;
    }

    FILE *fin = NULL;
    FILE *fout = NULL;
    const char *stdin_path = "build/interp_test_in.tmp";
    const char *stdout_path = "build/interp_test_out.tmp";

    if (stdin_input) {
        fin = fopen(stdin_path, "w+");
        if (fin) {
            fputs(stdin_input, fin);
            rewind(fin);
        }
    }

    if (out_stdout_buf && buf_size > 0) {
        fout = fopen(stdout_path, "w+");
    }

    interpreter_set_streams(interp, fin ? fin : stdin, fout ? fout : stdout, NULL);

    int exit_code = 0;
    int status = interpreter_run(interp, &exit_code);

    if (out_exit_code) {
        *out_exit_code = exit_code;
    }

    if (out_error_type) {
        const RuntimeError *err = interpreter_get_error(interp);
        *out_error_type = err ? err->type : RUNTIME_OK;
    }

    if (fout && out_stdout_buf && buf_size > 0) {
        fflush(fout);
        rewind(fout);
        size_t n = fread(out_stdout_buf, 1, buf_size - 1, fout);
        out_stdout_buf[n] = '\0';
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

static int run_source(const char *source, int *out_exit_code) {
    RuntimeErrorType err_type = RUNTIME_OK;
    return run_source_extended(source, NULL, out_exit_code, &err_type, NULL, 0);
}

/* ========================================================================= */
/* Test Cases                                                                */
/* ========================================================================= */

static void test_01_minimal_main(void) {
    const char *src = "int main() { return 0; }";
    int code = -1;
    int status = run_source(src, &code);
    assert_test(status == 0 && code == 0, "Minimal main returning 0");
}

static void test_02_return_scalar_int(void) {
    const char *src = "int main() { return 42; }";
    int code = -1;
    int status = run_source(src, &code);
    assert_test(status == 0 && code == 42, "Return scalar integer literal 42");
}

static void test_03_negative_int_return(void) {
    const char *src = "int main() { return -7; }";
    int code = 0;
    int status = run_source(src, &code);
    assert_test(status == 0 && code == -7, "Return negative integer literal -7");
}

static void test_04_char_return(void) {
    const char *src = "int main() { char c = 'Z'; return (int)c; }";
    int code = 0;
    int status = run_source(src, &code);
    assert_test(status == 0 && code == 90, "Return char literal 'Z' cast to int (ASCII 90)");
}

static void test_05_arithmetic_basic(void) {
    const char *src =
        "int main() {\n"
        "    int a = 15;\n"
        "    int b = 4;\n"
        "    int c = a + b * 2 - 3;\n"
        "    return c;\n"
        "}";
    int code = 0;
    int status = run_source(src, &code);
    /* 15 + 4*2 - 3 = 15 + 8 - 3 = 20 */
    assert_test(status == 0 && code == 20, "Arithmetic +, -, * precedence");
}

static void test_06_div_and_mod(void) {
    const char *src =
        "int main() {\n"
        "    int d = 100 / 7;\n"
        "    int m = 100 % 7;\n"
        "    return d * 10 + m;\n"
        "}";
    int code = 0;
    int status = run_source(src, &code);
    /* 100 / 7 = 14, 100 % 7 = 2, 14 * 10 + 2 = 142 */
    assert_test(status == 0 && code == 142, "Integer division / and modulus %");
}

static void test_07_unary_operators(void) {
    const char *src =
        "int main() {\n"
        "    int x = 25;\n"
        "    int y = -x;\n"
        "    int z = +y;\n"
        "    return -z;\n"
        "}";
    int code = 0;
    int status = run_source(src, &code);
    assert_test(status == 0 && code == 25, "Unary minus and plus operators");
}

static void test_08_relational_operators(void) {
    const char *src =
        "int main() {\n"
        "    int score = 0;\n"
        "    if (5 < 10) score = score + 1;\n"
        "    if (10 <= 10) score = score + 2;\n"
        "    if (15 > 20) score = score + 4;\n"
        "    if (20 >= 20) score = score + 8;\n"
        "    return score;\n"
        "}";
    int code = 0;
    int status = run_source(src, &code);
    /* 1 + 2 + 8 = 11 */
    assert_test(status == 0 && code == 11, "Relational operators (<, <=, >, >=)");
}

static void test_09_equality_operators(void) {
    const char *src =
        "int main() {\n"
        "    int r = 0;\n"
        "    if (42 == 42) r = r + 10;\n"
        "    if (42 != 43) r = r + 20;\n"
        "    if (42 == 43) r = r + 100;\n"
        "    return r;\n"
        "}";
    int code = 0;
    int status = run_source(src, &code);
    assert_test(status == 0 && code == 30, "Equality operators (==, !=)");
}

static void test_10_logical_not(void) {
    const char *src =
        "int main() {\n"
        "    int r = 0;\n"
        "    if (!(5 > 10)) r = r + 5;\n"
        "    if (!(r == 5)) r = 99;\n"
        "    return r;\n"
        "}";
    int code = 0;
    int status = run_source(src, &code);
    assert_test(status == 0 && code == 5, "Logical NOT (!) operator");
}

static void test_11_logical_and_short_circuit(void) {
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
    int code = -1;
    int status = run_source(src, &code);
    /* g should remain 0 because side_effect() must not be called when left side is false */
    assert_test(status == 0 && code == 0, "Logical AND (&&) short-circuiting");
}

static void test_12_logical_or_short_circuit(void) {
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
    int code = -1;
    int status = run_source(src, &code);
    /* g should remain 0 because side_effect() must not be called when left side is true */
    assert_test(status == 0 && code == 0, "Logical OR (||) short-circuiting");
}

static void test_13_if_without_else(void) {
    const char *src =
        "int main() {\n"
        "    int x = 10;\n"
        "    if (x == 10) x = 50;\n"
        "    if (x == 10) x = 99;\n"
        "    return x;\n"
        "}";
    int code = 0;
    int status = run_source(src, &code);
    assert_test(status == 0 && code == 50, "If statement without else");
}

static void test_14_if_else(void) {
    const char *src =
        "int check(int v) {\n"
        "    if (v > 0) return 1;\n"
        "    else return -1;\n"
        "}\n"
        "int main() {\n"
        "    return check(10) * 100 + check(-5);\n"
        "}";
    int code = 0;
    int status = run_source(src, &code);
    /* 1 * 100 + (-1) = 99 */
    assert_test(status == 0 && code == 99, "If-else statement branching");
}

static void test_15_chained_if_else_if(void) {
    const char *src =
        "int eval(int v) {\n"
        "    if (v == 1) return 10;\n"
        "    else if (v == 2) return 20;\n"
        "    else if (v == 3) return 30;\n"
        "    else return 40;\n"
        "}\n"
        "int main() {\n"
        "    return eval(1) + eval(2) + eval(3) + eval(99);\n"
        "}";
    int code = 0;
    int status = run_source(src, &code);
    /* 10 + 20 + 30 + 40 = 100 */
    assert_test(status == 0 && code == 100, "Chained if-else if-else structure");
}

static void test_16_while_loop(void) {
    const char *src =
        "int main() {\n"
        "    int sum = 0;\n"
        "    int i = 1;\n"
        "    while (i <= 10) {\n"
        "        sum = sum + i;\n"
        "        i = i + 1;\n"
        "    }\n"
        "    return sum;\n"
        "}";
    int code = 0;
    int status = run_source(src, &code);
    /* 1 + ... + 10 = 55 */
    assert_test(status == 0 && code == 55, "While loop (sum 1 to 10)");
}

static void test_17_do_while_loop(void) {
    const char *src =
        "int main() {\n"
        "    int sum = 0;\n"
        "    int i = 1;\n"
        "    do {\n"
        "        sum = sum + i;\n"
        "        i = i + 1;\n"
        "    }\n"
        "    while (i <= 5);\n"
        "    return sum;\n"
        "}";
    int code = 0;
    int status = run_source(src, &code);
    /* 1 + 2 + 3 + 4 + 5 = 15 */
    assert_test(status == 0 && code == 15, "Do-while loop (sum 1 to 5)");
}

static void test_18_for_loop(void) {
    const char *src =
        "int main() {\n"
        "    int sum = 0;\n"
        "    int i;\n"
        "    for (i = 0; i < 10; i++) {\n"
        "        sum = sum + i;\n"
        "    }\n"
        "    return sum;\n"
        "}";
    int code = 0;
    int status = run_source(src, &code);
    /* 0 + ... + 9 = 45 */
    assert_test(status == 0 && code == 45, "For loop with update expression");
}

static void test_19_break_in_loop(void) {
    const char *src =
        "int main() {\n"
        "    int sum = 0;\n"
        "    int i;\n"
        "    for (i = 1; i <= 100; i++) {\n"
        "        if (i > 10) break;\n"
        "        sum = sum + i;\n"
        "    }\n"
        "    return sum;\n"
        "}";
    int code = 0;
    int status = run_source(src, &code);
    /* 1 + ... + 10 = 55 */
    assert_test(status == 0 && code == 55, "Break statement terminating loop early");
}

static void test_20_continue_in_loop(void) {
    const char *src =
        "int main() {\n"
        "    int sum = 0;\n"
        "    int i;\n"
        "    for (i = 1; i <= 10; i++) {\n"
        "        if (i % 2 == 0) continue;\n"
        "        sum = sum + i;\n"
        "    }\n"
        "    return sum;\n"
        "}";
    int code = 0;
    int status = run_source(src, &code);
    /* 1 + 3 + 5 + 7 + 9 = 25 */
    assert_test(status == 0 && code == 25, "Continue statement skipping even numbers");
}

static void test_21_nested_loops(void) {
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
    int code = 0;
    int status = run_source(src, &code);
    /* (1+2+3) * (1+2+3+4) = 6 * 10 = 60 */
    assert_test(status == 0 && code == 60, "Nested for loops execution");
}

static void test_22_postfix_inc_dec(void) {
    const char *src =
        "int main() {\n"
        "    int a = 5;\n"
        "    int b = a++;\n"
        "    int c = a--;\n"
        "    return b * 100 + c * 10 + a;\n"
        "}";
    int code = 0;
    int status = run_source(src, &code);
    /* a starts 5; b = 5, a becomes 6; c = 6, a becomes 5; 500 + 60 + 5 = 565 */
    assert_test(status == 0 && code == 565, "Postfix ++ and -- operators");
}

static void test_23_prefix_inc_dec(void) {
    const char *src =
        "int main() {\n"
        "    int a = 5;\n"
        "    int b = ++a;\n"
        "    int c = --a;\n"
        "    return b * 100 + c * 10 + a;\n"
        "}";
    int code = 0;
    int status = run_source(src, &code);
    /* a starts 5; b = 6, a becomes 6; c = 5, a becomes 5; 600 + 50 + 5 = 655 */
    assert_test(status == 0 && code == 655, "Prefix ++ and -- operators");
}

static void test_24_array_operations(void) {
    const char *src =
        "int main() {\n"
        "    int arr[3];\n"
        "    arr[0] = 11;\n"
        "    arr[1] = 22;\n"
        "    arr[2] = 33;\n"
        "    return arr[0] + arr[1] + arr[2];\n"
        "}";
    int code = 0;
    int status = run_source(src, &code);
    /* 11 + 22 + 33 = 66 */
    assert_test(status == 0 && code == 66, "1D array declaration and access");
}

static void test_25_array_in_loop(void) {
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
    int code = 0;
    int status = run_source(src, &code);
    /* 0 + 1 + 4 + 9 + 16 = 30 */
    assert_test(status == 0 && code == 30, "Array population and accumulation in loop");
}

static void test_26_error_div_by_zero(void) {
    const char *src =
        "int main() {\n"
        "    int a = 10;\n"
        "    int b = 0;\n"
        "    int c = a / b;\n"
        "    return c;\n"
        "}";
    int code = 0;
    RuntimeErrorType err_type = RUNTIME_OK;
    int status = run_source_extended(src, NULL, &code, &err_type, NULL, 0);
    assert_test(status != 0 && err_type == RUNTIME_ERR_DIVISION_BY_ZERO,
                "Runtime error: Division by zero");
}

static void test_27_error_mod_by_zero(void) {
    const char *src =
        "int main() {\n"
        "    int a = 10;\n"
        "    int b = 0;\n"
        "    int c = a % b;\n"
        "    return c;\n"
        "}";
    int code = 0;
    RuntimeErrorType err_type = RUNTIME_OK;
    int status = run_source_extended(src, NULL, &code, &err_type, NULL, 0);
    assert_test(status != 0 && err_type == RUNTIME_ERR_MODULUS_BY_ZERO,
                "Runtime error: Modulus by zero");
}

static void test_28_error_array_negative_index(void) {
    const char *src =
        "int main() {\n"
        "    int arr[5];\n"
        "    int idx = -1;\n"
        "    arr[idx] = 10;\n"
        "    return 0;\n"
        "}";
    int code = 0;
    RuntimeErrorType err_type = RUNTIME_OK;
    int status = run_source_extended(src, NULL, &code, &err_type, NULL, 0);
    assert_test(status != 0 && err_type == RUNTIME_ERR_ARRAY_OUT_OF_BOUNDS,
                "Runtime error: Array negative index bounds check");
}

static void test_29_error_array_upper_bound(void) {
    const char *src =
        "int main() {\n"
        "    int arr[5];\n"
        "    int val = arr[5];\n"
        "    return val;\n"
        "}";
    int code = 0;
    RuntimeErrorType err_type = RUNTIME_OK;
    int status = run_source_extended(src, NULL, &code, &err_type, NULL, 0);
    assert_test(status != 0 && err_type == RUNTIME_ERR_ARRAY_OUT_OF_BOUNDS,
                "Runtime error: Array index equal to size bounds check");
}

static void test_30_function_parameters(void) {
    const char *src =
        "int multiply(int x, int y) {\n"
        "    return x * y;\n"
        "}\n"
        "int main() {\n"
        "    return multiply(6, 7);\n"
        "}";
    int code = 0;
    int status = run_source(src, &code);
    assert_test(status == 0 && code == 42, "Function definition with parameters and call");
}

static void test_31_multiple_functions(void) {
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
    int code = 0;
    int status = run_source(src, &code);
    /* 9 + 16 = 25 */
    assert_test(status == 0 && code == 25, "Multiple functions calling each other");
}

static void test_32_nested_function_calls(void) {
    const char *src =
        "int add(int a, int b) {\n"
        "    return a + b;\n"
        "}\n"
        "int main() {\n"
        "    return add(add(10, 20), add(30, 40));\n"
        "}";
    int code = 0;
    int status = run_source(src, &code);
    /* 30 + 70 = 100 */
    assert_test(status == 0 && code == 100, "Nested function calls as arguments");
}

static void test_33_recursion_factorial(void) {
    const char *src =
        "int factorial(int n) {\n"
        "    if (n <= 1) return 1;\n"
        "    return n * factorial(n - 1);\n"
        "}\n"
        "int main() {\n"
        "    return factorial(5);\n"
        "}";
    int code = 0;
    int status = run_source(src, &code);
    /* 5! = 120 */
    assert_test(status == 0 && code == 120, "Recursive factorial function (5! = 120)");
}

static void test_34_recursion_fibonacci(void) {
    const char *src =
        "int fib(int n) {\n"
        "    if (n <= 0) return 0;\n"
        "    if (n == 1) return 1;\n"
        "    return fib(n - 1) + fib(n - 2);\n"
        "}\n"
        "int main() {\n"
        "    return fib(7);\n"
        "}";
    int code = 0;
    int status = run_source(src, &code);
    /* fib(7) = 13 */
    assert_test(status == 0 && code == 13, "Recursive Fibonacci function (fib(7) = 13)");
}

static void test_35_global_variables(void) {
    const char *src =
        "int g_counter = 100;\n"
        "void increment() {\n"
        "    g_counter = g_counter + 25;\n"
        "}\n"
        "int main() {\n"
        "    increment();\n"
        "    increment();\n"
        "    return g_counter;\n"
        "}";
    int code = 0;
    int status = run_source(src, &code);
    /* 100 + 25 + 25 = 150 */
    assert_test(status == 0 && code == 150, "Global variables across multiple function frames");
}

static void test_36_variable_shadowing(void) {
    const char *src =
        "int main() {\n"
        "    int x = 10;\n"
        "    int inner = 0;\n"
        "    if (x == 10) {\n"
        "        int x = 99;\n"
        "        inner = x;\n"
        "    }\n"
        "    return x * 100 + inner;\n"
        "}";
    int code = 0;
    int status = run_source(src, &code);
    /* x is 10, inner is 99 -> 1000 + 99 = 1099 */
    assert_test(status == 0 && code == 1099, "Block scope variable shadowing isolation");
}

static void test_37_explicit_type_casts(void) {
    const char *src =
        "int main() {\n"
        "    float f = 7.75;\n"
        "    int i = (int)f;\n"
        "    float f2 = (float)i + 0.5;\n"
        "    return (int)(f2 * 2.0);\n"
        "}";
    int code = 0;
    int status = run_source(src, &code);
    /* i = 7, f2 = 7.5, f2 * 2.0 = 15.0 -> (int)15 = 15 */
    assert_test(status == 0 && code == 15, "Explicit type casting and float operations");
}

static void test_38_printf_formatting(void) {
    const char *src =
        "int main() {\n"
        "    int x = 42;\n"
        "    char c = 'A';\n"
        "    printf(\"val=%d, char=%c, msg=%s\\n\", x, c, \"hello\");\n"
        "    return 0;\n"
        "}";
    char out_buf[256];
    int code = -1;
    RuntimeErrorType err = RUNTIME_OK;
    int status = run_source_extended(src, NULL, &code, &err, out_buf, sizeof(out_buf));
    assert_test(status == 0 && code == 0 &&
                strcmp(out_buf, "val=42, char=A, msg=hello\n") == 0,
                "printf with %d, %c, and %s formatting output");
}

static void test_39_scanf_input(void) {
    const char *src =
        "int main() {\n"
        "    int a = 0;\n"
        "    scanf(\"%d\", &a);\n"
        "    return a * 2;\n"
        "}";
    int code = 0;
    RuntimeErrorType err = RUNTIME_OK;
    int status = run_source_extended(src, "35", &code, &err, NULL, 0);
    assert_test(status == 0 && code == 70, "scanf reading integer into variable");
}

static void test_40_examples_test_e2e(void) {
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
        "}";
    char out_buf[256];
    int code = -1;
    RuntimeErrorType err = RUNTIME_OK;
    int status = run_source_extended(src, NULL, &code, &err, out_buf, sizeof(out_buf));
    assert_test(status == 0 && code == 0 && strcmp(out_buf, "total = 100\n") == 0,
                "End-to-end execution of examples/test.c (total = 100)");
}

int main(void) {
    printf("========================================\n");
    printf("       Interpreter Test Suite           \n");
    printf("========================================\n\n");

    test_01_minimal_main();
    test_02_return_scalar_int();
    test_03_negative_int_return();
    test_04_char_return();
    test_05_arithmetic_basic();
    test_06_div_and_mod();
    test_07_unary_operators();
    test_08_relational_operators();
    test_09_equality_operators();
    test_10_logical_not();
    test_11_logical_and_short_circuit();
    test_12_logical_or_short_circuit();
    test_13_if_without_else();
    test_14_if_else();
    test_15_chained_if_else_if();
    test_16_while_loop();
    test_17_do_while_loop();
    test_18_for_loop();
    test_19_break_in_loop();
    test_20_continue_in_loop();
    test_21_nested_loops();
    test_22_postfix_inc_dec();
    test_23_prefix_inc_dec();
    test_24_array_operations();
    test_25_array_in_loop();
    test_26_error_div_by_zero();
    test_27_error_mod_by_zero();
    test_28_error_array_negative_index();
    test_29_error_array_upper_bound();
    test_30_function_parameters();
    test_31_multiple_functions();
    test_32_nested_function_calls();
    test_33_recursion_factorial();
    test_34_recursion_fibonacci();
    test_35_global_variables();
    test_36_variable_shadowing();
    test_37_explicit_type_casts();
    test_38_printf_formatting();
    test_39_scanf_input();
    test_40_examples_test_e2e();

    printf("\n========================================\n");
    printf("Summary: %d / %d tests passed (%d%%)\n",
           passed_tests, total_tests, (total_tests > 0 ? (passed_tests * 100) / total_tests : 0));
    printf("========================================\n");

    return (passed_tests == total_tests) ? 0 : 1;
}
