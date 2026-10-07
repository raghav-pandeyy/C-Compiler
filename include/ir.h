#ifndef IR_H
#define IR_H

#include <stdio.h>
#include "ast.h"
#include "type_system.h"
#include "symbol_table.h"

/*
 * IR Operand Kinds.
 * Explicitly distinguishes virtual temporaries, storage variables, constants,
 * labels, and function references.
 */
typedef enum {
    IR_OPERAND_NONE,
    IR_OPERAND_TEMP,
    IR_OPERAND_LOCAL,
    IR_OPERAND_GLOBAL,
    IR_OPERAND_PARAM,
    IR_OPERAND_CONST_INT,
    IR_OPERAND_CONST_FLOAT,
    IR_OPERAND_CONST_CHAR,
    IR_OPERAND_STRING,
    IR_OPERAND_LABEL,
    IR_OPERAND_FUNCTION
} IROperandKind;

/*
 * Tagged IR Operand Structure.
 * Holds storage kind, semantic type, and kind-specific payload.
 */
typedef struct {
    IROperandKind kind;
    SemType type;            /* Semantic type: INT, FLOAT, CHAR, BOOL, VOID */
    union {
        int temp_id;         /* IR_OPERAND_TEMP: t0, t1, ... */
        int label_id;        /* IR_OPERAND_LABEL: L0, L1, ... */
        int int_val;         /* IR_OPERAND_CONST_INT */
        double float_val;    /* IR_OPERAND_CONST_FLOAT */
        char char_val;       /* IR_OPERAND_CONST_CHAR */
        int str_id;          /* IR_OPERAND_STRING: string pool index */
        struct {
            char *name;      /* Variable / parameter identifier */
            int var_id;      /* Stable unique storage ID (handles shadowing) */
            int is_array;    /* 1 if array */
            int array_size;  /* Array dimension */
        } var;
        struct {
            char *name;      /* Function identifier */
        } func;
    };
} IROperand;

/*
 * Three-Address Code Opcodes.
 * Minimal, complete instruction set for the frozen C language subset.
 */
typedef enum {
    IR_NOP,
    IR_LABEL,
    IR_MOVE,
    IR_ADD,
    IR_SUB,
    IR_MUL,
    IR_DIV,
    IR_MOD,
    IR_NEG,
    IR_POS,
    IR_NOT,
    IR_LT,
    IR_LE,
    IR_GT,
    IR_GE,
    IR_EQ,
    IR_NE,
    IR_JUMP,
    IR_BRANCH_TRUE,
    IR_BRANCH_FALSE,
    IR_ARRAY_LOAD,
    IR_ARRAY_STORE,
    IR_CAST,
    IR_PARAM,
    IR_CALL,
    IR_RETURN,
    IR_PRINTF,
    IR_SCANF,
    IR_DECL,
    IR_DECL_ARRAY
} IROpcode;

/*
 * Three-Address Code Instruction.
 * Supports destination and up to two source operands, plus extra payload for
 * formatted I/O and function calls.
 */
typedef struct IRInstruction {
    IROpcode opcode;
    IROperand dst;
    IROperand src1;
    IROperand src2;

    /* Extra payload for formatted I/O and function calls */
    struct {
        char *format_str;    /* Original format string for PRINTF / SCANF */
        IROperand *io_args;  /* Ordered arguments / destinations */
        int io_arg_count;
        int call_arg_count;  /* Argument count for CALL */
    } aux;

    int line;
    int column;
} IRInstruction;

/*
 * Variable metadata record.
 * Tracks storage location, unique ID, type, scope, and array bounds.
 */
typedef struct {
    char *name;
    int var_id;
    SemType type;
    int is_global;
    int is_param;
    int is_array;
    int array_size;
    int scope_level;
} IRVar;

/*
 * String constant in the module string literal table.
 */
typedef struct {
    int id;
    char *value;
} IRStringConstant;

/*
 * IR Function.
 * Holds function name, signature, local variable descriptors, and instruction sequence.
 */
typedef struct {
    char *name;
    SemType return_type;

    IRVar **params;
    int param_count;
    int param_capacity;

    IRVar **locals;
    int local_count;
    int local_capacity;

    IRInstruction **instructions;
    int instruction_count;
    int instruction_capacity;

    int temp_count;
} IRFunction;

/*
 * IR Program (Module).
 * Top-level container holding global declarations, function definitions,
 * and string literal table.
 */
typedef struct {
    IRVar **globals;
    int global_count;
    int global_capacity;

    IRFunction **functions;
    int function_count;
    int function_capacity;

    IRStringConstant **strings;
    int string_count;
    int string_capacity;
} IRProgram;

/*
 * Operand Constructors
 */
IROperand ir_operand_none(void);
IROperand ir_operand_temp(int temp_id, SemType type);
IROperand ir_operand_local(const char *name, int var_id, SemType type);
IROperand ir_operand_global(const char *name, int var_id, SemType type);
IROperand ir_operand_param(const char *name, int var_id, SemType type);
IROperand ir_operand_const_int(int val);
IROperand ir_operand_const_float(double val);
IROperand ir_operand_const_char(char val);
IROperand ir_operand_string(int str_id);
IROperand ir_operand_label(int label_id);
IROperand ir_operand_function(const char *name, SemType return_type);

/* Copy and Free for Operands */
IROperand ir_operand_copy(const IROperand *op);
void ir_operand_free(IROperand *op);

/*
 * Instruction Lifecycle
 */
IRInstruction *ir_instruction_create(IROpcode opcode, IROperand dst, IROperand src1, IROperand src2, int line, int col);
IRInstruction *ir_instruction_create_call(IROperand dst, const char *func_name, int arg_count, SemType ret_type, int line, int col);
IRInstruction *ir_instruction_create_io(IROpcode opcode, const char *format_str, IROperand *args, int arg_count, int line, int col);
void ir_instruction_free(IRInstruction *instr);

/*
 * Variable Record Lifecycle
 */
IRVar *ir_var_create(const char *name, int var_id, SemType type, int is_global, int is_param, int is_array, int array_size, int scope_level);
void ir_var_free(IRVar *var);

/*
 * Function Lifecycle
 */
IRFunction *ir_function_create(const char *name, SemType return_type);
void ir_function_add_param(IRFunction *func, IRVar *param);
void ir_function_add_local(IRFunction *func, IRVar *local);
void ir_function_emit(IRFunction *func, IRInstruction *instr);
void ir_function_free(IRFunction *func);

/*
 * Program Lifecycle
 */
IRProgram *ir_program_create(void);
void ir_program_add_global(IRProgram *prog, IRVar *global_var);
void ir_program_add_function(IRProgram *prog, IRFunction *func);
int ir_program_add_string(IRProgram *prog, const char *str);
const char *ir_program_get_string(const IRProgram *prog, int str_id);
void ir_program_free(IRProgram *prog);
void ir_free(IRProgram *program);

/*
 * Opcode inspection and printing
 */
const char *ir_opcode_name(IROpcode opcode);
void ir_operand_print(const IROperand *op, const IRFunction *enclosing_func, char *buf, size_t buf_size);
void ir_instruction_print(const IRInstruction *instr, const IRFunction *enclosing_func, FILE *out);
void ir_function_print(const IRFunction *func, FILE *out);
void ir_program_print(const IRProgram *prog, FILE *out);
void ir_print(const IRProgram *program);

#endif /* IR_H */
