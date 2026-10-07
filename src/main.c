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

typedef enum {
    MODE_DEFAULT,
    MODE_TOKENS,
    MODE_AST,
    MODE_SYMBOLS,
    MODE_SEMANTIC,
    MODE_IR,
    MODE_ASM,
    MODE_BUILD,
    MODE_INTERP
} CompilerMode;

static void print_usage(const char *prog_name) {
    fprintf(stderr, "Usage: %s [options] <source_file.c>\n\n", prog_name);
    fprintf(stderr, "Options:\n");
    fprintf(stderr, "  --tokens    Display the lexer token stream\n");
    fprintf(stderr, "  --ast       Display the constructed Abstract Syntax Tree\n");
    fprintf(stderr, "  --symbols   Display symbol tables and scope hierarchy\n");
    fprintf(stderr, "  --semantic  Run semantic analysis and report diagnostics\n");
    fprintf(stderr, "  --ir        Display generated Three-Address Code (TAC) IR\n");
    fprintf(stderr, "  --asm       Generate and display native x86-64 assembly\n");
    fprintf(stderr, "  --build     Compile to native executable without running\n");
    fprintf(stderr, "  --interp    Execute program using Phase 3.2 IR interpreter\n");
    fprintf(stderr, "  (default)   Compile to native executable and execute\n");
}

int main(int argc, char *argv[]) {
    /* 1. Compiler banner */
    printf("========================\n");
    printf("        C-Compiler\n");
    printf("========================\n\n");

    /* 2. Argument parsing */
    CompilerMode mode = MODE_DEFAULT;
    const char *filepath = NULL;

    for (int i = 1; i < argc; i++) {
        if (strcmp(argv[i], "--tokens") == 0 || strcmp(argv[i], "-v") == 0) {
            mode = MODE_TOKENS;
        } else if (strcmp(argv[i], "--ast") == 0) {
            mode = MODE_AST;
        } else if (strcmp(argv[i], "--symbols") == 0) {
            mode = MODE_SYMBOLS;
        } else if (strcmp(argv[i], "--semantic") == 0) {
            mode = MODE_SEMANTIC;
        } else if (strcmp(argv[i], "--ir") == 0) {
            mode = MODE_IR;
        } else if (strcmp(argv[i], "--asm") == 0) {
            mode = MODE_ASM;
        } else if (strcmp(argv[i], "--build") == 0) {
            mode = MODE_BUILD;
        } else if (strcmp(argv[i], "--interp") == 0) {
            mode = MODE_INTERP;
        } else if (argv[i][0] != '-' && filepath == NULL) {
            filepath = argv[i];
        } else {
            fprintf(stderr, "Error: Unknown or unexpected argument '%s'\n\n", argv[i]);
            print_usage(argv[0]);
            return 1;
        }
    }

    if (!filepath) {
        fprintf(stderr, "Error: No input source file provided.\n\n");
        print_usage(argv[0]);
        return 1;
    }

    printf("Source file: %s\n", filepath);

    /* ----------------------------------------------------
     * STAGE 1: Lexical Analysis
     * ---------------------------------------------------- */
    if (mode == MODE_TOKENS) {
        printf("\n--- Lexical Analysis ---\n\n");
    }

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
        if (mode == MODE_TOKENS) {
            token_print(&token);
        }
        token_count++;
        if (token.type == TOKEN_LEXICAL_ERROR) {
            error_count++;
        }
        token_free(&token);
    } while (token.type != TOKEN_EOF);

    lexer_destroy(lexer);

    if (error_count > 0) {
        fprintf(stderr, "\nLexical Analysis Failed: %d error(s) found. Halting.\n", error_count);
        return 1;
    }

    if (mode == MODE_TOKENS) {
        printf("\n--- Lexical Analysis Complete: %d tokens, %d errors ---\n", token_count, error_count);
        return 0;
    }

    printf("--- Lexical Analysis Complete: %d tokens, 0 errors ---\n", token_count);

    /* ----------------------------------------------------
     * STAGE 2: Syntax Analysis (Parser & AST)
     * ---------------------------------------------------- */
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

    if (mode == MODE_AST) {
        printf("\n--- Abstract Syntax Tree ---\n\n");
        ast_print(ast, 0);
        printf("\n--- Abstract Syntax Tree Complete ---\n");
        ast_free(ast);
        parser_destroy(parser);
        lexer_destroy(parse_lexer);
        return 0;
    }

    /* ----------------------------------------------------
     * STAGE 3: Semantic Analysis & Symbol Table
     * ---------------------------------------------------- */
    SemanticContext *sem_ctx = semantic_context_create();
    int sem_errors = semantic_analyze(sem_ctx, ast);

    if (mode == MODE_SYMBOLS) {
        if (sem_errors > 0) {
            fprintf(stderr, "\nSemantic Analysis Failed: %d error(s) found. Cannot display symbol table.\n", sem_errors);
            semantic_context_destroy(sem_ctx);
            ast_free(ast);
            parser_destroy(parser);
            lexer_destroy(parse_lexer);
            return 1;
        }
        printf("\n--- Symbol Table / Scope Information ---\n\n");
        scope_print(sem_ctx->global_scope, 0);
        printf("\n--- Symbol Table Construction Complete ---\n");
        semantic_context_destroy(sem_ctx);
        ast_free(ast);
        parser_destroy(parser);
        lexer_destroy(parse_lexer);
        return 0;
    }

    if (mode == MODE_SEMANTIC) {
        printf("\n--- Semantic Analysis ---\n");
        if (sem_errors == 0) {
            printf("--- Semantic Analysis Complete: 0 Errors Found ---\n");
        } else {
            fprintf(stderr, "\nSemantic Analysis Failed: %d error(s) found.\n", sem_errors);
        }
        int code = (sem_errors == 0) ? 0 : 1;
        semantic_context_destroy(sem_ctx);
        ast_free(ast);
        parser_destroy(parser);
        lexer_destroy(parse_lexer);
        return code;
    }

    if (sem_errors > 0) {
        fprintf(stderr, "\nSemantic Analysis Failed: %d error(s) found. Halting.\n", sem_errors);
        semantic_context_destroy(sem_ctx);
        ast_free(ast);
        parser_destroy(parser);
        lexer_destroy(parse_lexer);
        return 1;
    }

    printf("--- Semantic Analysis Complete: 0 Errors Found ---\n");

    /* ----------------------------------------------------
     * STAGE 4: Intermediate Representation (TAC / IR)
     * ---------------------------------------------------- */
    IRProgram *ir_prog = ir_generate(ast, sem_ctx);
    if (!ir_prog) {
        fprintf(stderr, "\nIR Generation Failed.\n");
        semantic_context_destroy(sem_ctx);
        ast_free(ast);
        parser_destroy(parser);
        lexer_destroy(parse_lexer);
        return 1;
    }

    if (mode == MODE_IR) {
        printf("\n--- Three-Address Code (TAC) ---\n\n");
        ir_print(ir_prog);
        printf("\n--- IR Generation Complete ---\n");
        ir_free(ir_prog);
        semantic_context_destroy(sem_ctx);
        ast_free(ast);
        parser_destroy(parser);
        lexer_destroy(parse_lexer);
        return 0;
    }

    /* ----------------------------------------------------
     * STAGE 5: Backend Execution / Code Generation
     * ---------------------------------------------------- */
    int exit_code = 0;

    if (mode == MODE_ASM) {
        printf("\n--- Native x86-64 Assembly ---\n\n");
        backend_emit_assembly(ir_prog, stdout);
        printf("\n--- Assembly Generation Complete ---\n");
    } else if (mode == MODE_BUILD) {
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
            printf("\n--- Build Complete: %s ---\n", out_exe);
        }
    } else if (mode == MODE_INTERP) {
        printf("\n--- Interpreter Execution ---\n\n");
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
    } else {
        /* MODE_DEFAULT: Compile and execute natively */
        printf("\n--- Native Program Execution ---\n\n");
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
    }

    /* Clean up resources */
    ir_free(ir_prog);
    semantic_context_destroy(sem_ctx);
    ast_free(ast);
    parser_destroy(parser);
    lexer_destroy(parse_lexer);

    return exit_code;
}
