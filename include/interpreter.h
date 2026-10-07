#ifndef INTERPRETER_H
#define INTERPRETER_H

#include <stdio.h>
#include "ir.h"
#include "type_system.h"

/*
 * Runtime Value Kinds.
 * Fully aligned with the semantic type system and IR operand types.
 */
typedef enum {
    VAL_VOID,
    VAL_INT,
    VAL_FLOAT,
    VAL_CHAR,
    VAL_BOOL,
    VAL_STRING,
    VAL_ERROR
} ValueKind;

/*
 * Tagged Runtime Value.
 */
typedef struct {
    ValueKind kind;
    union {
        int int_val;
        double float_val;
        char char_val;
        int bool_val;         /* 0 or 1 */
        const char *str_val;  /* Reference to string in string pool */
    };
} RuntimeValue;

/*
 * Runtime Value Constructors and Accessors
 */
RuntimeValue rt_val_void(void);
RuntimeValue rt_val_int(int v);
RuntimeValue rt_val_float(double v);
RuntimeValue rt_val_char(char v);
RuntimeValue rt_val_bool(int v);
RuntimeValue rt_val_string(const char *s);
RuntimeValue rt_val_error(void);

int rt_val_to_int(RuntimeValue v);
double rt_val_to_float(RuntimeValue v);
char rt_val_to_char(RuntimeValue v);
int rt_val_to_bool(RuntimeValue v);
int rt_val_is_truthy(RuntimeValue v);
int rt_val_equal(RuntimeValue a, RuntimeValue b);
void rt_val_print(RuntimeValue v, FILE *out);

/*
 * Runtime Error Types
 */
typedef enum {
    RUNTIME_OK = 0,
    RUNTIME_ERR_DIVISION_BY_ZERO,
    RUNTIME_ERR_MODULUS_BY_ZERO,
    RUNTIME_ERR_ARRAY_OUT_OF_BOUNDS,
    RUNTIME_ERR_INVALID_INPUT,
    RUNTIME_ERR_UNDEFINED_FUNCTION,
    RUNTIME_ERR_STACK_OVERFLOW,
    RUNTIME_ERR_NO_MAIN,
    RUNTIME_ERR_UNKNOWN_OPCODE,
    RUNTIME_ERR_INTERNAL
} RuntimeErrorType;

/*
 * Runtime Error Diagnostic
 */
typedef struct {
    RuntimeErrorType type;
    int line;
    int column;
    char message[256];
} RuntimeError;

/*
 * Forward declaration of interpreter state.
 */
typedef struct Interpreter Interpreter;

/*
 * Interpreter Lifecycle & Execution API
 */
Interpreter *interpreter_create(const IRProgram *program);
void interpreter_set_streams(Interpreter *interp, FILE *in, FILE *out, FILE *err);
int interpreter_run(Interpreter *interp, int *exit_code);
const RuntimeError *interpreter_get_error(const Interpreter *interp);
void interpreter_destroy(Interpreter *interp);

/* Convenience wrapper for end-to-end execution */
int interpreter_execute_program(const IRProgram *program, int *exit_code);

#endif /* INTERPRETER_H */
