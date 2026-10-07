#ifndef BACKEND_H
#define BACKEND_H

#include <stdio.h>
#include "ir.h"

/*
 * Backend Configuration Options
 */
typedef struct {
    const char *output_asm_path;   /* Path to write .s assembly file (NULL for auto/temp) */
    const char *output_exe_path;   /* Path to write .exe executable file (NULL for auto/temp) */
    const char *gcc_path;          /* Path to gcc toolchain (NULL for auto-detection) */
    int keep_asm;                  /* Whether to preserve .s assembly file after compilation */
    int verbose;                   /* Verbose backend diagnostic logging */
} BackendConfig;

/*
 * Returns a default configuration.
 */
BackendConfig backend_default_config(void);

/*
 * Core Code Generation:
 * Translates an IRProgram into x86-64 assembly in Intel syntax, writing to the given stream or file.
 * Returns 0 on success, non-zero on failure.
 */
int backend_emit_assembly(const IRProgram *program, FILE *out);
int backend_emit_assembly_file(const IRProgram *program, const char *asm_filepath);

/*
 * End-to-End Native Compilation:
 * Emits assembly, invokes GCC/MinGW toolchain to assemble and link into a native executable.
 * Returns 0 on success, non-zero on failure.
 */
int backend_compile_to_executable(const IRProgram *program,
                                 const char *exe_filepath,
                                 const BackendConfig *config);

/*
 * Native Execution:
 * Runs the generated native executable, capturing its exit code.
 * Returns 0 on success, non-zero on execution launch failure.
 */
int backend_run_executable(const char *exe_filepath, int *exit_code);

/*
 * Extended Native Execution:
 * Runs the generated native executable, capturing its exit code,
 * optionally supplying stdin_input, and capturing stdout into stdout_buf.
 * Returns 0 on success, non-zero on execution launch failure.
 */
int backend_run_executable_extended(const char *exe_filepath,
                                    const char *stdin_input,
                                    char *stdout_buf,
                                    size_t buf_size,
                                    int *exit_code);

/*
 * Convenience End-to-End Pipeline:
 * Generates assembly, compiles native executable, executes it, and returns the exit code.
 * Returns 0 on successful compilation and execution, non-zero on error.
 */
int backend_compile_and_run(const IRProgram *program, int *exit_code, const BackendConfig *config);

int backend_compile_and_run_extended(const IRProgram *program,
                                     const char *stdin_input,
                                     char *stdout_buf,
                                     size_t buf_size,
                                     int *exit_code,
                                     const BackendConfig *config);

/*
 * Discovers available 64-bit GCC/MinGW executable path.
 */
const char *backend_get_toolchain_path(void);

#endif /* BACKEND_H */
