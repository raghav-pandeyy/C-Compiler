#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "token.h"
#include "lexer.h"
#include "parser.h"
#include "ast.h"
#include "symbol_table.h"
#include "semantic.h"
#include "ir.h"
#include "ir_generator.h"
#include "interpreter.h"
#include "backend.h"

int main(int argc, char *argv[]) {
    /* 1 & 2: Compiler banner */
    printf("========================================\n");
    printf("        C Compiler Front-End\n");
    printf("  Frozen Specification Version 1.0\n");
    printf("========================================\n\n");

    /* Argument parsing */
    int dump_tokens = 0;
    int dump_ir = 0;
    int dump_asm = 0;
    int build_only = 0;
    int run_interp = 0;
    const char *filepath = NULL;

    for (int i = 1; i < argc; i++) {
        if (strcmp(argv[i], "--tokens") == 0 || strcmp(argv[i], "-v") == 0) {
            dump_tokens = 1;
        } else if (strcmp(argv[i], "--ir") == 0) {
            dump_ir = 1;
        } else if (strcmp(argv[i], "--asm") == 0) {
            dump_asm = 1;
        } else if (strcmp(argv[i], "--build") == 0) {
            build_only = 1;
        } else if (strcmp(argv[i], "--interp") == 0) {
            run_interp = 1;
        } else if (argv[i][0] != '-' && filepath == NULL) {
            filepath = argv[i];
        } else {
            fprintf(stderr, "Error: Unknown or unexpected argument '%s'\n", argv[i]);
            fprintf(stderr, "Usage: %s [--tokens] [--ir] [--asm] [--build] [--interp] <source_file.c>\n", argv[0]);
            return 1;
        }
    }

    if (!filepath) {
        fprintf(stderr, "Error: No input source file provided.\n");
        fprintf(stderr, "Usage: %s [--tokens] [--ir] [--asm] [--build] [--interp] <source_file.c>\n", argv[0]);
        fprintf(stderr, "Example: %s examples/test.c\n", argv[0]);
        return 1;
    }

    printf("Source file: %s\n", filepath);

    /* ----------------------------------------------------
     * STAGE 1: Lexical Analysis
     * ---------------------------------------------------- */
    printf("--- Beginning Lexical Analysis ---\n");

    Lexer *lexer = lexer_create_from_file(filepath);
    if (!lexer) {
        fprintf(stderr, "Error: Could not open or read source file '%s'.\n", filepath);
        return 1;
    }

    int token_count = 0;
    int error_count = 0;
    Token token;

    do {
        token = lexer_next_token(lexer);
        if (dump_tokens) {
            token_print(&token);
        }
        token_count++;
        if (token.type == TOKEN_LEXICAL_ERROR) {
            error_count++;
        }
        token_free(&token);
    } while (token.type != TOKEN_EOF);

    printf("--- Lexical Analysis Complete ---\n");
    printf("Total tokens: %d, Lexical errors: %d\n", token_count, error_count);

    lexer_destroy(lexer);

    if (error_count > 0) {
        fprintf(stderr, "\nLexical Analysis Failed: %d error(s) found. Halting.\n", error_count);
        return 1;
    }

    /* ----------------------------------------------------
     * STAGE 2: Syntax Analysis (Parser)
     * ---------------------------------------------------- */
    printf("\n--- Beginning Syntax Analysis ---\n");
    Lexer *parse_lexer = lexer_create_from_file(filepath);
    if (!parse_lexer) {
        fprintf(stderr, "Error: Could not re-open source file for parsing.\n");
        return 1;
    }

    Parser *parser = parser_create(parse_lexer);
    ASTNode *ast = parser_parse_program(parser);

    if (!ast || parser->error_count > 0) {
        fprintf(stderr, "\nSyntax Analysis Failed: %d error(s) found. Halting.\n", parser->error_count);
        if (ast) ast_free(ast);
        parser_destroy(parser);
        lexer_destroy(parse_lexer);
        return 1;
    }
    printf("--- Syntax Analysis Complete: Valid AST Constructed ---\n");

    /* ----------------------------------------------------
     * STAGE 3: Semantic Analysis
     * ---------------------------------------------------- */
    printf("\n--- Beginning Semantic Analysis ---\n");
    SemanticContext *sem_ctx = semantic_context_create();
    int sem_errors = semantic_analyze(sem_ctx, ast);

    int exit_code = 0;
    if (sem_errors == 0) {
        printf("--- Semantic Analysis Complete: 0 Errors Found ---\n");

        IRProgram *ir_prog = ir_generate(ast, sem_ctx);
        if (!ir_prog) {
            fprintf(stderr, "\nIR Generation Failed.\n");
            exit_code = 1;
        } else if (dump_ir) {
            printf("\n--- Intermediate Representation (TAC) ---\n\n");
            ir_print(ir_prog);
            ir_free(ir_prog);
            printf("\n========================================\n");
            printf("IR Generation Complete: %s\n", filepath);
            printf("========================================\n");
        } else if (dump_asm) {
            printf("\n--- Generated x86-64 Assembly ---\n\n");
            backend_emit_assembly(ir_prog, stdout);
            ir_free(ir_prog);
            printf("\n========================================\n");
            printf("Assembly Generation Complete: %s\n", filepath);
            printf("========================================\n");
        } else if (build_only) {
            printf("\n--- Compiling to Native Executable ---\n\n");
            char out_exe[512];
            snprintf(out_exe, sizeof(out_exe), "%s.exe", filepath);
            BackendConfig cfg = backend_default_config();
            int b_res = backend_compile_to_executable(ir_prog, out_exe, &cfg);
            if (b_res != 0) {
                fprintf(stderr, "Error: Native compilation failed with exit code %d\n", b_res);
                exit_code = 1;
            } else {
                printf("Native binary produced: %s\n", out_exe);
                printf("\n========================================\n");
                printf("Build Complete: %s\n", out_exe);
                printf("========================================\n");
            }
            ir_free(ir_prog);
        } else if (run_interp) {
            printf("\n--- Beginning Program Execution (Interpreter) ---\n\n");
            Interpreter *interp = interpreter_create(ir_prog);
            if (!interp) {
                fprintf(stderr, "Error: Failed to initialize interpreter.\n");
                exit_code = 1;
            } else {
                int prog_exit_code = 0;
                int run_status = interpreter_run(interp, &prog_exit_code);
                if (run_status != 0) {
                    const RuntimeError *err = interpreter_get_error(interp);
                    if (err) {
                        fprintf(stderr, "\nRuntime Error at line %d, col %d: %s\n",
                                err->line, err->column, err->message);
                    } else {
                        fprintf(stderr, "\nRuntime Error during execution.\n");
                    }
                    exit_code = 1;
                } else {
                    printf("\n--- Program Execution Complete (exit code %d) ---\n", prog_exit_code);
                    exit_code = prog_exit_code;
                }
                interpreter_destroy(interp);
            }
            ir_free(ir_prog);
        } else {
            /* Default primary mode: Compile and execute natively */
            printf("\n--- Beginning Native Program Execution ---\n\n");
            fflush(stdout);
            int prog_exit_code = 0;
            BackendConfig cfg = backend_default_config();
            int run_status = backend_compile_and_run(ir_prog, &prog_exit_code, &cfg);
            if (run_status != 0) {
                fprintf(stderr, "\nNative compilation or execution failed (status: %d).\n", run_status);
                exit_code = 1;
            } else {
                printf("\n--- Native Execution Complete (exit code %d) ---\n", prog_exit_code);
                exit_code = prog_exit_code;
            }
            ir_free(ir_prog);
        }
    } else {
        fprintf(stderr, "\nSemantic Analysis Failed: %d error(s) found.\n", sem_errors);
        exit_code = 1;
    }

    /* Clean up all allocated compiler resources */
    semantic_context_destroy(sem_ctx);
    ast_free(ast);
    parser_destroy(parser);
    lexer_destroy(parse_lexer);

    return exit_code;
}
