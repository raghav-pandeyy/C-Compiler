#include "interpreter.h"
#include "ir.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <math.h>

#define MAX_CALL_DEPTH 1024

/*
 * Runtime Array Storage.
 */
typedef struct {
    SemType element_type;
    int size;
    RuntimeValue *elements;
} RuntimeArray;

/*
 * Variable Slot Storage.
 * Identified by unique var_id to eliminate any variable shadowing ambiguity.
 */
typedef struct {
    int var_id;
    char *name;
    SemType type;
    int is_array;
    RuntimeValue val;
    RuntimeArray *arr;
} VariableSlot;

/*
 * Label Map Entry for O(1) jump and branch target resolution.
 */
typedef struct {
    int label_id;
    int instruction_index;
} LabelMapEntry;

typedef struct {
    LabelMapEntry *entries;
    int count;
    int capacity;
} LabelMap;

/*
 * Function metadata cache in the interpreter.
 */
typedef struct {
    const IRFunction *func;
    LabelMap label_map;
} FunctionEntry;

/*
 * Runtime Call Frame.
 */
typedef struct CallFrame {
    const IRFunction *func;
    const LabelMap *label_map;
    int pc;
    int has_returned;
    RuntimeValue return_value;

    VariableSlot *vars;
    int var_count;
    int var_capacity;

    RuntimeValue *temps;
    int temp_count;
    int temp_capacity;

    RuntimeValue *pending_args;
    int pending_arg_count;
    int pending_arg_capacity;

    struct CallFrame *caller_frame;
} CallFrame;

/*
 * Interpreter Engine State.
 */
struct Interpreter {
    const IRProgram *program;

    /* Global variables */
    VariableSlot *globals;
    int global_count;
    int global_capacity;

    /* Function cache with precomputed label maps */
    FunctionEntry *function_table;
    int function_count;
    int function_capacity;

    /* Call stack */
    CallFrame *current_frame;
    int call_depth;

    /* Streams */
    FILE *in_stream;
    FILE *out_stream;
    FILE *err_stream;

    /* Runtime diagnostic */
    RuntimeError error;
};

/* ----------------------------------------------------
 * Runtime Value Implementation
 * ---------------------------------------------------- */

RuntimeValue rt_val_void(void) {
    RuntimeValue v;
    memset(&v, 0, sizeof(RuntimeValue));
    v.kind = VAL_VOID;
    return v;
}

RuntimeValue rt_val_int(int val) {
    RuntimeValue v;
    memset(&v, 0, sizeof(RuntimeValue));
    v.kind = VAL_INT;
    v.int_val = val;
    return v;
}

RuntimeValue rt_val_float(double val) {
    RuntimeValue v;
    memset(&v, 0, sizeof(RuntimeValue));
    v.kind = VAL_FLOAT;
    v.float_val = val;
    return v;
}

RuntimeValue rt_val_char(char val) {
    RuntimeValue v;
    memset(&v, 0, sizeof(RuntimeValue));
    v.kind = VAL_CHAR;
    v.char_val = val;
    return v;
}

RuntimeValue rt_val_bool(int val) {
    RuntimeValue v;
    memset(&v, 0, sizeof(RuntimeValue));
    v.kind = VAL_BOOL;
    v.bool_val = (val != 0) ? 1 : 0;
    return v;
}

RuntimeValue rt_val_string(const char *s) {
    RuntimeValue v;
    memset(&v, 0, sizeof(RuntimeValue));
    v.kind = VAL_STRING;
    v.str_val = s;
    return v;
}

RuntimeValue rt_val_error(void) {
    RuntimeValue v;
    memset(&v, 0, sizeof(RuntimeValue));
    v.kind = VAL_ERROR;
    return v;
}

int rt_val_to_int(RuntimeValue v) {
    switch (v.kind) {
        case VAL_INT:   return v.int_val;
        case VAL_FLOAT: return (int)v.float_val;
        case VAL_CHAR:  return (int)v.char_val;
        case VAL_BOOL:  return v.bool_val;
        default:        return 0;
    }
}

double rt_val_to_float(RuntimeValue v) {
    switch (v.kind) {
        case VAL_FLOAT: return v.float_val;
        case VAL_INT:   return (double)v.int_val;
        case VAL_CHAR:  return (double)v.char_val;
        case VAL_BOOL:  return (double)v.bool_val;
        default:        return 0.0;
    }
}

char rt_val_to_char(RuntimeValue v) {
    switch (v.kind) {
        case VAL_CHAR:  return v.char_val;
        case VAL_INT:   return (char)v.int_val;
        case VAL_FLOAT: return (char)v.float_val;
        case VAL_BOOL:  return (char)v.bool_val;
        default:        return '\0';
    }
}

int rt_val_to_bool(RuntimeValue v) {
    return rt_val_is_truthy(v);
}

int rt_val_is_truthy(RuntimeValue v) {
    switch (v.kind) {
        case VAL_BOOL:  return v.bool_val != 0;
        case VAL_INT:   return v.int_val != 0;
        case VAL_FLOAT: return v.float_val != 0.0;
        case VAL_CHAR:  return v.char_val != '\0';
        default:        return 0;
    }
}

int rt_val_equal(RuntimeValue a, RuntimeValue b) {
    if (a.kind == VAL_FLOAT || b.kind == VAL_FLOAT) {
        return rt_val_to_float(a) == rt_val_to_float(b);
    }
    return rt_val_to_int(a) == rt_val_to_int(b);
}

void rt_val_print(RuntimeValue v, FILE *out) {
    if (!out) return;
    switch (v.kind) {
        case VAL_VOID:   fprintf(out, "void"); break;
        case VAL_INT:    fprintf(out, "%d", v.int_val); break;
        case VAL_FLOAT:  fprintf(out, "%g", v.float_val); break;
        case VAL_CHAR:   fprintf(out, "%c", v.char_val); break;
        case VAL_BOOL:   fprintf(out, "%s", v.bool_val ? "true" : "false"); break;
        case VAL_STRING: fprintf(out, "%s", v.str_val ? v.str_val : ""); break;
        case VAL_ERROR:  fprintf(out, "<error>"); break;
    }
}

/* ----------------------------------------------------
 * Runtime Array Management
 * ---------------------------------------------------- */

static RuntimeArray *runtime_array_create(SemType elem_type, int size) {
    if (size <= 0) size = 1;
    RuntimeArray *arr = (RuntimeArray *)malloc(sizeof(RuntimeArray));
    if (!arr) return NULL;
    arr->element_type = elem_type;
    arr->size = size;
    arr->elements = (RuntimeValue *)malloc(sizeof(RuntimeValue) * size);
    if (!arr->elements) {
        free(arr);
        return NULL;
    }
    for (int i = 0; i < size; i++) {
        switch (elem_type) {
            case SEM_TYPE_FLOAT: arr->elements[i] = rt_val_float(0.0); break;
            case SEM_TYPE_CHAR:  arr->elements[i] = rt_val_char('\0'); break;
            default:             arr->elements[i] = rt_val_int(0); break;
        }
    }
    return arr;
}

static void runtime_array_free(RuntimeArray *arr) {
    if (!arr) return;
    if (arr->elements) free(arr->elements);
    free(arr);
}

/* ----------------------------------------------------
 * Label Map Management
 * ---------------------------------------------------- */

static void label_map_init(LabelMap *lm) {
    lm->capacity = 8;
    lm->count = 0;
    lm->entries = (LabelMapEntry *)malloc(sizeof(LabelMapEntry) * lm->capacity);
}

static void label_map_add(LabelMap *lm, int label_id, int instr_idx) {
    if (lm->count >= lm->capacity) {
        lm->capacity *= 2;
        lm->entries = (LabelMapEntry *)realloc(lm->entries, sizeof(LabelMapEntry) * lm->capacity);
    }
    lm->entries[lm->count].label_id = label_id;
    lm->entries[lm->count].instruction_index = instr_idx;
    lm->count++;
}

static int label_map_find(const LabelMap *lm, int label_id) {
    if (!lm) return -1;
    for (int i = 0; i < lm->count; i++) {
        if (lm->entries[i].label_id == label_id) {
            return lm->entries[i].instruction_index;
        }
    }
    return -1;
}

static void label_map_free(LabelMap *lm) {
    if (!lm) return;
    if (lm->entries) free(lm->entries);
    lm->entries = NULL;
    lm->count = 0;
    lm->capacity = 0;
}

/* ----------------------------------------------------
 * Runtime Error Reporter
 * ---------------------------------------------------- */

static void set_runtime_error(Interpreter *interp, RuntimeErrorType type, int line, int col, const char *msg) {
    if (!interp || interp->error.type != RUNTIME_OK) return;
    interp->error.type = type;
    interp->error.line = line;
    interp->error.column = col;
    strncpy(interp->error.message, msg, sizeof(interp->error.message) - 1);
    interp->error.message[sizeof(interp->error.message) - 1] = '\0';

    if (interp->err_stream) {
        fprintf(interp->err_stream, "Runtime Error [%d:%d]: %s\n", line, col, msg);
    }
}

/* ----------------------------------------------------
 * Variable Slot Storage Helpers
 * ---------------------------------------------------- */

static VariableSlot *find_variable_slot(VariableSlot *slots, int count, int var_id, const char *name) {
    for (int i = 0; i < count; i++) {
        if (var_id > 0 && slots[i].var_id == var_id) {
            return &slots[i];
        }
    }
    /* Fallback to name only if var_id <= 0 */
    if (var_id <= 0 && name) {
        for (int i = 0; i < count; i++) {
            if (slots[i].name && strcmp(slots[i].name, name) == 0) {
                return &slots[i];
            }
        }
    }
    return NULL;
}

static char *rt_copy_string(const char *str) {
    if (!str) return NULL;
    size_t len = strlen(str);
    char *copy = (char *)malloc(len + 1);
    if (!copy) {
        fprintf(stderr, "Fatal error: Out of memory copying string in interpreter\n");
        exit(1);
    }
    strcpy(copy, str);
    return copy;
}

static VariableSlot *add_variable_slot(VariableSlot **slots_ptr, int *count_ptr, int *cap_ptr,
                                       int var_id, const char *name, SemType type,
                                       int is_array, int array_size) {
    VariableSlot *existing = find_variable_slot(*slots_ptr, *count_ptr, var_id, name);
    if (existing) return existing;

    if (*count_ptr >= *cap_ptr) {
        *cap_ptr = (*cap_ptr == 0) ? 8 : (*cap_ptr * 2);
        *slots_ptr = (VariableSlot *)realloc(*slots_ptr, sizeof(VariableSlot) * (*cap_ptr));
    }
    VariableSlot *slot = &(*slots_ptr)[(*count_ptr)++];
    slot->var_id = var_id;
    slot->name = rt_copy_string(name);
    slot->type = type;
    slot->is_array = is_array;
    if (is_array) {
        slot->arr = runtime_array_create(type, array_size);
        slot->val = rt_val_void();
    } else {
        slot->arr = NULL;
        switch (type) {
            case SEM_TYPE_FLOAT: slot->val = rt_val_float(0.0); break;
            case SEM_TYPE_CHAR:  slot->val = rt_val_char('\0'); break;
            default:             slot->val = rt_val_int(0); break;
        }
    }
    return slot;
}

static void free_variable_slots(VariableSlot *slots, int count) {
    if (!slots) return;
    for (int i = 0; i < count; i++) {
        if (slots[i].name) free(slots[i].name);
        if (slots[i].arr) runtime_array_free(slots[i].arr);
    }
    free(slots);
}

/* ----------------------------------------------------
 * CallFrame Lifecycle
 * ---------------------------------------------------- */

static CallFrame *call_frame_create(const IRFunction *func, const LabelMap *lm, CallFrame *caller) {
    CallFrame *frame = (CallFrame *)malloc(sizeof(CallFrame));
    if (!frame) return NULL;
    frame->func = func;
    frame->label_map = lm;
    frame->pc = 0;
    frame->has_returned = 0;
    frame->return_value = rt_val_void();
    frame->caller_frame = caller;

    frame->var_capacity = (func->param_count + func->local_count > 0) ?
                          (func->param_count + func->local_count + 4) : 8;
    frame->var_count = 0;
    frame->vars = (VariableSlot *)malloc(sizeof(VariableSlot) * frame->var_capacity);

    /* Pre-register parameters */
    for (int p = 0; p < func->param_count; p++) {
        IRVar *param = func->params[p];
        add_variable_slot(&frame->vars, &frame->var_count, &frame->var_capacity,
                          param->var_id, param->name, param->type,
                          param->is_array, param->array_size);
    }

    /* Pre-register locals */
    for (int l = 0; l < func->local_count; l++) {
        IRVar *local = func->locals[l];
        add_variable_slot(&frame->vars, &frame->var_count, &frame->var_capacity,
                          local->var_id, local->name, local->type,
                          local->is_array, local->array_size);
    }

    frame->temp_capacity = (func->temp_count > 0) ? (func->temp_count + 8) : 16;
    frame->temp_count = frame->temp_capacity;
    frame->temps = (RuntimeValue *)malloc(sizeof(RuntimeValue) * frame->temp_capacity);
    for (int t = 0; t < frame->temp_capacity; t++) {
        frame->temps[t] = rt_val_void();
    }

    frame->pending_arg_capacity = 4;
    frame->pending_arg_count = 0;
    frame->pending_args = (RuntimeValue *)malloc(sizeof(RuntimeValue) * frame->pending_arg_capacity);

    return frame;
}

static void call_frame_free(CallFrame *frame) {
    if (!frame) return;
    free_variable_slots(frame->vars, frame->var_count);
    if (frame->temps) free(frame->temps);
    if (frame->pending_args) free(frame->pending_args);
    free(frame);
}

/* ----------------------------------------------------
 * Operand Evaluation & Destination Storage
 * ---------------------------------------------------- */

static RuntimeValue eval_operand(Interpreter *interp, CallFrame *frame, const IROperand *op, int line, int col) {
    if (!op) return rt_val_void();

    switch (op->kind) {
        case IR_OPERAND_NONE:
            return rt_val_void();

        case IR_OPERAND_CONST_INT:
            return rt_val_int(op->int_val);

        case IR_OPERAND_CONST_FLOAT:
            return rt_val_float(op->float_val);

        case IR_OPERAND_CONST_CHAR:
            return rt_val_char(op->char_val);

        case IR_OPERAND_STRING:
            return rt_val_string(ir_program_get_string(interp->program, op->str_id));

        case IR_OPERAND_TEMP: {
            if (!frame) return rt_val_void();
            int tid = op->temp_id;
            if (tid >= 0 && tid < frame->temp_capacity) {
                return frame->temps[tid];
            }
            return rt_val_void();
        }

        case IR_OPERAND_LOCAL:
        case IR_OPERAND_PARAM: {
            if (!frame) return rt_val_void();
            VariableSlot *slot = find_variable_slot(frame->vars, frame->var_count,
                                                    op->var.var_id, op->var.name);
            if (slot) return slot->val;
            /* Variable might be uninitialized */
            return (op->type == SEM_TYPE_FLOAT) ? rt_val_float(0.0) :
                   (op->type == SEM_TYPE_CHAR)  ? rt_val_char('\0') : rt_val_int(0);
        }

        case IR_OPERAND_GLOBAL: {
            VariableSlot *slot = find_variable_slot(interp->globals, interp->global_count,
                                                    op->var.var_id, op->var.name);
            if (slot) return slot->val;
            return (op->type == SEM_TYPE_FLOAT) ? rt_val_float(0.0) :
                   (op->type == SEM_TYPE_CHAR)  ? rt_val_char('\0') : rt_val_int(0);
        }

        case IR_OPERAND_FUNCTION:
            return rt_val_string(op->func.name);

        case IR_OPERAND_LABEL:
            return rt_val_int(op->label_id);
    }

    (void)line;
    (void)col;
    return rt_val_void();
}

static void set_destination(Interpreter *interp, CallFrame *frame, const IROperand *dst,
                            RuntimeValue val, int line, int col) {
    if (!dst || dst->kind == IR_OPERAND_NONE) return;

    switch (dst->kind) {
        case IR_OPERAND_TEMP: {
            if (!frame) return;
            int tid = dst->temp_id;
            if (tid >= frame->temp_capacity) {
                int new_cap = (tid + 1) * 2;
                frame->temps = (RuntimeValue *)realloc(frame->temps, sizeof(RuntimeValue) * new_cap);
                for (int t = frame->temp_capacity; t < new_cap; t++) {
                    frame->temps[t] = rt_val_void();
                }
                frame->temp_capacity = new_cap;
            }
            frame->temps[tid] = val;
            break;
        }

        case IR_OPERAND_LOCAL:
        case IR_OPERAND_PARAM: {
            if (!frame) return;
            VariableSlot *slot = find_variable_slot(frame->vars, frame->var_count,
                                                    dst->var.var_id, dst->var.name);
            if (!slot) {
                slot = add_variable_slot(&frame->vars, &frame->var_count, &frame->var_capacity,
                                         dst->var.var_id, dst->var.name, dst->type, 0, 0);
            }
            if (slot) slot->val = val;
            break;
        }

        case IR_OPERAND_GLOBAL: {
            VariableSlot *slot = find_variable_slot(interp->globals, interp->global_count,
                                                    dst->var.var_id, dst->var.name);
            if (!slot) {
                slot = add_variable_slot(&interp->globals, &interp->global_count, &interp->global_capacity,
                                         dst->var.var_id, dst->var.name, dst->type, 0, 0);
            }
            if (slot) slot->val = val;
            break;
        }

        default:
            break;
    }

    (void)line;
    (void)col;
}

/* ----------------------------------------------------
 * Array Resolution Helper
 * ---------------------------------------------------- */

static VariableSlot *resolve_array_slot(Interpreter *interp, CallFrame *frame, const IROperand *arr_op) {
    if (!arr_op) return NULL;
    if (arr_op->kind == IR_OPERAND_GLOBAL) {
        return find_variable_slot(interp->globals, interp->global_count,
                                  arr_op->var.var_id, arr_op->var.name);
    }
    if (frame) {
        return find_variable_slot(frame->vars, frame->var_count,
                                  arr_op->var.var_id, arr_op->var.name);
    }
    return NULL;
}

/* ----------------------------------------------------
 * Function Table Lookup
 * ---------------------------------------------------- */

static const FunctionEntry *find_function_entry(const Interpreter *interp, const char *name) {
    if (!interp || !name) return NULL;
    for (int i = 0; i < interp->function_count; i++) {
        if (strcmp(interp->function_table[i].func->name, name) == 0) {
            return &interp->function_table[i];
        }
    }
    return NULL;
}

/* ----------------------------------------------------
 * Formatted I/O Implementation (printf / scanf)
 * ---------------------------------------------------- */

static void execute_printf(Interpreter *interp, CallFrame *frame, const IRInstruction *instr) {
    const char *fmt = instr->aux.format_str;
    if (!fmt) return;

    int arg_idx = 0;
    for (int i = 0; fmt[i] != '\0'; i++) {
        if (fmt[i] == '%' && fmt[i + 1] != '\0') {
            char spec = fmt[i + 1];
            if (spec == '%') {
                fputc('%', interp->out_stream);
                i++;
            } else if (spec == 'd') {
                if (arg_idx < instr->aux.io_arg_count) {
                    RuntimeValue val = eval_operand(interp, frame, &instr->aux.io_args[arg_idx++], instr->line, instr->column);
                    fprintf(interp->out_stream, "%d", rt_val_to_int(val));
                }
                i++;
            } else if (spec == 'f') {
                if (arg_idx < instr->aux.io_arg_count) {
                    RuntimeValue val = eval_operand(interp, frame, &instr->aux.io_args[arg_idx++], instr->line, instr->column);
                    fprintf(interp->out_stream, "%f", rt_val_to_float(val));
                }
                i++;
            } else if (spec == 'c') {
                if (arg_idx < instr->aux.io_arg_count) {
                    RuntimeValue val = eval_operand(interp, frame, &instr->aux.io_args[arg_idx++], instr->line, instr->column);
                    fprintf(interp->out_stream, "%c", rt_val_to_char(val));
                }
                i++;
            } else if (spec == 's') {
                if (arg_idx < instr->aux.io_arg_count) {
                    RuntimeValue val = eval_operand(interp, frame, &instr->aux.io_args[arg_idx++], instr->line, instr->column);
                    fprintf(interp->out_stream, "%s", val.str_val ? val.str_val : "");
                }
                i++;
            } else {
                fputc(fmt[i], interp->out_stream);
            }
        } else {
            fputc(fmt[i], interp->out_stream);
        }
    }
    fflush(interp->out_stream);
}

static void execute_scanf(Interpreter *interp, CallFrame *frame, const IRInstruction *instr) {
    const char *fmt = instr->aux.format_str;
    if (!fmt) return;

    int arg_idx = 0;
    for (int i = 0; fmt[i] != '\0'; i++) {
        if (fmt[i] == '%' && fmt[i + 1] != '\0') {
            char spec = fmt[i + 1];
            if (spec == 'd') {
                int read_val = 0;
                if (fscanf(interp->in_stream, "%d", &read_val) != 1) {
                    set_runtime_error(interp, RUNTIME_ERR_INVALID_INPUT, instr->line, instr->column,
                                      "scanf failed to read integer value");
                    return;
                }
                if (arg_idx < instr->aux.io_arg_count) {
                    set_destination(interp, frame, &instr->aux.io_args[arg_idx++],
                                    rt_val_int(read_val), instr->line, instr->column);
                }
                i++;
            } else if (spec == 'f') {
                float read_val = 0.0f;
                if (fscanf(interp->in_stream, "%f", &read_val) != 1) {
                    set_runtime_error(interp, RUNTIME_ERR_INVALID_INPUT, instr->line, instr->column,
                                      "scanf failed to read float value");
                    return;
                }
                if (arg_idx < instr->aux.io_arg_count) {
                    set_destination(interp, frame, &instr->aux.io_args[arg_idx++],
                                    rt_val_float((double)read_val), instr->line, instr->column);
                }
                i++;
            } else if (spec == 'c') {
                char read_val = '\0';
                /* Skip preceding whitespace if format specifies whitespace */
                if (fscanf(interp->in_stream, " %c", &read_val) != 1) {
                    set_runtime_error(interp, RUNTIME_ERR_INVALID_INPUT, instr->line, instr->column,
                                      "scanf failed to read character value");
                    return;
                }
                if (arg_idx < instr->aux.io_arg_count) {
                    set_destination(interp, frame, &instr->aux.io_args[arg_idx++],
                                    rt_val_char(read_val), instr->line, instr->column);
                }
                i++;
            } else {
                /* Whitespace or literal in format string */
            }
        }
    }
}

/* ----------------------------------------------------
 * Core Frame Execution Function
 * ---------------------------------------------------- */

static RuntimeValue execute_frame(Interpreter *interp, CallFrame *frame);

static void execute_call(Interpreter *interp, CallFrame *frame, const IRInstruction *instr) {
    const char *callee_name = instr->src1.func.name;
    const FunctionEntry *entry = find_function_entry(interp, callee_name);
    if (!entry) {
        char msg[128];
        snprintf(msg, sizeof(msg), "call to undefined function '%s'", callee_name ? callee_name : "<unknown>");
        set_runtime_error(interp, RUNTIME_ERR_UNDEFINED_FUNCTION, instr->line, instr->column, msg);
        return;
    }

    if (interp->call_depth >= MAX_CALL_DEPTH) {
        set_runtime_error(interp, RUNTIME_ERR_STACK_OVERFLOW, instr->line, instr->column,
                          "call stack overflow (maximum recursion depth exceeded)");
        return;
    }

    CallFrame *callee_frame = call_frame_create(entry->func, &entry->label_map, frame);
    if (!callee_frame) {
        set_runtime_error(interp, RUNTIME_ERR_INTERNAL, instr->line, instr->column,
                          "out of memory creating call frame");
        return;
    }

    /* Bind parameters from caller's pending args */
    int expected_params = entry->func->param_count;
    int actual_args = frame->pending_arg_count;
    int bind_count = (actual_args < expected_params) ? actual_args : expected_params;

    for (int p = 0; p < bind_count; p++) {
        IRVar *param = entry->func->params[p];
        VariableSlot *slot = find_variable_slot(callee_frame->vars, callee_frame->var_count,
                                                param->var_id, param->name);
        if (slot) {
            slot->val = frame->pending_args[p];
        }
    }
    frame->pending_arg_count = 0; /* Arguments consumed */

    /* Execute callee frame */
    RuntimeValue ret_val = execute_frame(interp, callee_frame);

    if (interp->error.type == RUNTIME_OK && instr->dst.kind != IR_OPERAND_NONE) {
        set_destination(interp, frame, &instr->dst, ret_val, instr->line, instr->column);
    }

    call_frame_free(callee_frame);
}

static RuntimeValue execute_frame(Interpreter *interp, CallFrame *frame) {
    interp->call_depth++;
    CallFrame *prev_frame = interp->current_frame;
    interp->current_frame = frame;

    const IRFunction *func = frame->func;

    while (frame->pc < func->instruction_count && !frame->has_returned && interp->error.type == RUNTIME_OK) {
        const IRInstruction *instr = func->instructions[frame->pc];
        int next_pc = frame->pc + 1;

        switch (instr->opcode) {
            case IR_NOP:
            case IR_LABEL:
                break;

            case IR_MOVE: {
                RuntimeValue src_val = eval_operand(interp, frame, &instr->src1, instr->line, instr->column);
                set_destination(interp, frame, &instr->dst, src_val, instr->line, instr->column);
                break;
            }

            case IR_DECL: {
                /* Local variable already pre-allocated in frame; initialize to default if uninitialized */
                break;
            }

            case IR_DECL_ARRAY: {
                /* Array local already created in frame */
                break;
            }

            case IR_ADD: {
                RuntimeValue v1 = eval_operand(interp, frame, &instr->src1, instr->line, instr->column);
                RuntimeValue v2 = eval_operand(interp, frame, &instr->src2, instr->line, instr->column);
                if (v1.kind == VAL_FLOAT || v2.kind == VAL_FLOAT) {
                    set_destination(interp, frame, &instr->dst, rt_val_float(rt_val_to_float(v1) + rt_val_to_float(v2)), instr->line, instr->column);
                } else {
                    set_destination(interp, frame, &instr->dst, rt_val_int(rt_val_to_int(v1) + rt_val_to_int(v2)), instr->line, instr->column);
                }
                break;
            }

            case IR_SUB: {
                RuntimeValue v1 = eval_operand(interp, frame, &instr->src1, instr->line, instr->column);
                RuntimeValue v2 = eval_operand(interp, frame, &instr->src2, instr->line, instr->column);
                if (v1.kind == VAL_FLOAT || v2.kind == VAL_FLOAT) {
                    set_destination(interp, frame, &instr->dst, rt_val_float(rt_val_to_float(v1) - rt_val_to_float(v2)), instr->line, instr->column);
                } else {
                    set_destination(interp, frame, &instr->dst, rt_val_int(rt_val_to_int(v1) - rt_val_to_int(v2)), instr->line, instr->column);
                }
                break;
            }

            case IR_MUL: {
                RuntimeValue v1 = eval_operand(interp, frame, &instr->src1, instr->line, instr->column);
                RuntimeValue v2 = eval_operand(interp, frame, &instr->src2, instr->line, instr->column);
                if (v1.kind == VAL_FLOAT || v2.kind == VAL_FLOAT) {
                    set_destination(interp, frame, &instr->dst, rt_val_float(rt_val_to_float(v1) * rt_val_to_float(v2)), instr->line, instr->column);
                } else {
                    set_destination(interp, frame, &instr->dst, rt_val_int(rt_val_to_int(v1) * rt_val_to_int(v2)), instr->line, instr->column);
                }
                break;
            }

            case IR_DIV: {
                RuntimeValue v1 = eval_operand(interp, frame, &instr->src1, instr->line, instr->column);
                RuntimeValue v2 = eval_operand(interp, frame, &instr->src2, instr->line, instr->column);
                if (v1.kind == VAL_FLOAT || v2.kind == VAL_FLOAT) {
                    double d2 = rt_val_to_float(v2);
                    if (d2 == 0.0) {
                        set_runtime_error(interp, RUNTIME_ERR_DIVISION_BY_ZERO, instr->line, instr->column, "division by zero");
                        break;
                    }
                    set_destination(interp, frame, &instr->dst, rt_val_float(rt_val_to_float(v1) / d2), instr->line, instr->column);
                } else {
                    int i2 = rt_val_to_int(v2);
                    if (i2 == 0) {
                        set_runtime_error(interp, RUNTIME_ERR_DIVISION_BY_ZERO, instr->line, instr->column, "division by zero");
                        break;
                    }
                    set_destination(interp, frame, &instr->dst, rt_val_int(rt_val_to_int(v1) / i2), instr->line, instr->column);
                }
                break;
            }

            case IR_MOD: {
                RuntimeValue v1 = eval_operand(interp, frame, &instr->src1, instr->line, instr->column);
                RuntimeValue v2 = eval_operand(interp, frame, &instr->src2, instr->line, instr->column);
                int i2 = rt_val_to_int(v2);
                if (i2 == 0) {
                    set_runtime_error(interp, RUNTIME_ERR_MODULUS_BY_ZERO, instr->line, instr->column, "modulus by zero");
                    break;
                }
                set_destination(interp, frame, &instr->dst, rt_val_int(rt_val_to_int(v1) % i2), instr->line, instr->column);
                break;
            }

            case IR_NEG: {
                RuntimeValue v1 = eval_operand(interp, frame, &instr->src1, instr->line, instr->column);
                if (v1.kind == VAL_FLOAT) {
                    set_destination(interp, frame, &instr->dst, rt_val_float(-v1.float_val), instr->line, instr->column);
                } else {
                    set_destination(interp, frame, &instr->dst, rt_val_int(-rt_val_to_int(v1)), instr->line, instr->column);
                }
                break;
            }

            case IR_POS: {
                RuntimeValue v1 = eval_operand(interp, frame, &instr->src1, instr->line, instr->column);
                set_destination(interp, frame, &instr->dst, v1, instr->line, instr->column);
                break;
            }

            case IR_NOT: {
                RuntimeValue v1 = eval_operand(interp, frame, &instr->src1, instr->line, instr->column);
                set_destination(interp, frame, &instr->dst, rt_val_bool(!rt_val_is_truthy(v1)), instr->line, instr->column);
                break;
            }

            case IR_LT: {
                RuntimeValue v1 = eval_operand(interp, frame, &instr->src1, instr->line, instr->column);
                RuntimeValue v2 = eval_operand(interp, frame, &instr->src2, instr->line, instr->column);
                int res = (v1.kind == VAL_FLOAT || v2.kind == VAL_FLOAT) ?
                          (rt_val_to_float(v1) < rt_val_to_float(v2)) :
                          (rt_val_to_int(v1) < rt_val_to_int(v2));
                set_destination(interp, frame, &instr->dst, rt_val_bool(res), instr->line, instr->column);
                break;
            }

            case IR_LE: {
                RuntimeValue v1 = eval_operand(interp, frame, &instr->src1, instr->line, instr->column);
                RuntimeValue v2 = eval_operand(interp, frame, &instr->src2, instr->line, instr->column);
                int res = (v1.kind == VAL_FLOAT || v2.kind == VAL_FLOAT) ?
                          (rt_val_to_float(v1) <= rt_val_to_float(v2)) :
                          (rt_val_to_int(v1) <= rt_val_to_int(v2));
                set_destination(interp, frame, &instr->dst, rt_val_bool(res), instr->line, instr->column);
                break;
            }

            case IR_GT: {
                RuntimeValue v1 = eval_operand(interp, frame, &instr->src1, instr->line, instr->column);
                RuntimeValue v2 = eval_operand(interp, frame, &instr->src2, instr->line, instr->column);
                int res = (v1.kind == VAL_FLOAT || v2.kind == VAL_FLOAT) ?
                          (rt_val_to_float(v1) > rt_val_to_float(v2)) :
                          (rt_val_to_int(v1) > rt_val_to_int(v2));
                set_destination(interp, frame, &instr->dst, rt_val_bool(res), instr->line, instr->column);
                break;
            }

            case IR_GE: {
                RuntimeValue v1 = eval_operand(interp, frame, &instr->src1, instr->line, instr->column);
                RuntimeValue v2 = eval_operand(interp, frame, &instr->src2, instr->line, instr->column);
                int res = (v1.kind == VAL_FLOAT || v2.kind == VAL_FLOAT) ?
                          (rt_val_to_float(v1) >= rt_val_to_float(v2)) :
                          (rt_val_to_int(v1) >= rt_val_to_int(v2));
                set_destination(interp, frame, &instr->dst, rt_val_bool(res), instr->line, instr->column);
                break;
            }

            case IR_EQ: {
                RuntimeValue v1 = eval_operand(interp, frame, &instr->src1, instr->line, instr->column);
                RuntimeValue v2 = eval_operand(interp, frame, &instr->src2, instr->line, instr->column);
                int res = rt_val_equal(v1, v2);
                set_destination(interp, frame, &instr->dst, rt_val_bool(res), instr->line, instr->column);
                break;
            }

            case IR_NE: {
                RuntimeValue v1 = eval_operand(interp, frame, &instr->src1, instr->line, instr->column);
                RuntimeValue v2 = eval_operand(interp, frame, &instr->src2, instr->line, instr->column);
                int res = !rt_val_equal(v1, v2);
                set_destination(interp, frame, &instr->dst, rt_val_bool(res), instr->line, instr->column);
                break;
            }

            case IR_JUMP: {
                int target_label = instr->src1.label_id;
                int target_idx = label_map_find(frame->label_map, target_label);
                if (target_idx >= 0) {
                    next_pc = target_idx;
                }
                break;
            }

            case IR_BRANCH_TRUE: {
                RuntimeValue cond = eval_operand(interp, frame, &instr->src1, instr->line, instr->column);
                if (rt_val_is_truthy(cond)) {
                    int target_label = instr->src2.label_id;
                    int target_idx = label_map_find(frame->label_map, target_label);
                    if (target_idx >= 0) {
                        next_pc = target_idx;
                    }
                }
                break;
            }

            case IR_BRANCH_FALSE: {
                RuntimeValue cond = eval_operand(interp, frame, &instr->src1, instr->line, instr->column);
                if (!rt_val_is_truthy(cond)) {
                    int target_label = instr->src2.label_id;
                    int target_idx = label_map_find(frame->label_map, target_label);
                    if (target_idx >= 0) {
                        next_pc = target_idx;
                    }
                }
                break;
            }

            case IR_ARRAY_LOAD: {
                VariableSlot *slot = resolve_array_slot(interp, frame, &instr->src1);
                if (!slot || !slot->arr) {
                    set_runtime_error(interp, RUNTIME_ERR_INTERNAL, instr->line, instr->column, "array storage missing");
                    break;
                }
                RuntimeValue idx_val = eval_operand(interp, frame, &instr->src2, instr->line, instr->column);
                int idx = rt_val_to_int(idx_val);
                if (idx < 0 || idx >= slot->arr->size) {
                    char msg[128];
                    snprintf(msg, sizeof(msg), "array index %d out of bounds for array '%s' of size %d",
                             idx, slot->name ? slot->name : "arr", slot->arr->size);
                    set_runtime_error(interp, RUNTIME_ERR_ARRAY_OUT_OF_BOUNDS, instr->line, instr->column, msg);
                    break;
                }
                RuntimeValue elem = slot->arr->elements[idx];
                set_destination(interp, frame, &instr->dst, elem, instr->line, instr->column);
                break;
            }

            case IR_ARRAY_STORE: {
                VariableSlot *slot = resolve_array_slot(interp, frame, &instr->dst);
                if (!slot || !slot->arr) {
                    set_runtime_error(interp, RUNTIME_ERR_INTERNAL, instr->line, instr->column, "array storage missing");
                    break;
                }
                RuntimeValue idx_val = eval_operand(interp, frame, &instr->src1, instr->line, instr->column);
                int idx = rt_val_to_int(idx_val);
                if (idx < 0 || idx >= slot->arr->size) {
                    char msg[128];
                    snprintf(msg, sizeof(msg), "array index %d out of bounds for array '%s' of size %d",
                             idx, slot->name ? slot->name : "arr", slot->arr->size);
                    set_runtime_error(interp, RUNTIME_ERR_ARRAY_OUT_OF_BOUNDS, instr->line, instr->column, msg);
                    break;
                }
                RuntimeValue store_val = eval_operand(interp, frame, &instr->src2, instr->line, instr->column);
                slot->arr->elements[idx] = store_val;
                break;
            }

            case IR_CAST: {
                RuntimeValue src_val = eval_operand(interp, frame, &instr->src1, instr->line, instr->column);
                SemType target_type = instr->dst.type;
                RuntimeValue casted = rt_val_void();
                switch (target_type) {
                    case SEM_TYPE_INT:   casted = rt_val_int(rt_val_to_int(src_val)); break;
                    case SEM_TYPE_FLOAT: casted = rt_val_float(rt_val_to_float(src_val)); break;
                    case SEM_TYPE_CHAR:  casted = rt_val_char(rt_val_to_char(src_val)); break;
                    case SEM_TYPE_BOOL:  casted = rt_val_bool(rt_val_to_bool(src_val)); break;
                    default:             casted = src_val; break;
                }
                set_destination(interp, frame, &instr->dst, casted, instr->line, instr->column);
                break;
            }

            case IR_PARAM: {
                RuntimeValue param_val = eval_operand(interp, frame, &instr->src1, instr->line, instr->column);
                if (frame->pending_arg_count >= frame->pending_arg_capacity) {
                    frame->pending_arg_capacity *= 2;
                    frame->pending_args = (RuntimeValue *)realloc(frame->pending_args, sizeof(RuntimeValue) * frame->pending_arg_capacity);
                }
                frame->pending_args[frame->pending_arg_count++] = param_val;
                break;
            }

            case IR_CALL: {
                execute_call(interp, frame, instr);
                break;
            }

            case IR_RETURN: {
                if (instr->src1.kind != IR_OPERAND_NONE) {
                    frame->return_value = eval_operand(interp, frame, &instr->src1, instr->line, instr->column);
                } else {
                    frame->return_value = rt_val_void();
                }
                frame->has_returned = 1;
                break;
            }

            case IR_PRINTF: {
                execute_printf(interp, frame, instr);
                break;
            }

            case IR_SCANF: {
                execute_scanf(interp, frame, instr);
                break;
            }

            default: {
                char msg[128];
                snprintf(msg, sizeof(msg), "unsupported or unknown IR opcode %d", instr->opcode);
                set_runtime_error(interp, RUNTIME_ERR_UNKNOWN_OPCODE, instr->line, instr->column, msg);
                break;
            }
        }

        frame->pc = next_pc;
    }

    interp->current_frame = prev_frame;
    interp->call_depth--;
    return frame->return_value;
}

/* ----------------------------------------------------
 * Interpreter Public Lifecycle
 * ---------------------------------------------------- */

Interpreter *interpreter_create(const IRProgram *program) {
    if (!program) return NULL;

    Interpreter *interp = (Interpreter *)malloc(sizeof(Interpreter));
    if (!interp) return NULL;
    memset(interp, 0, sizeof(Interpreter));

    interp->program = program;
    interp->in_stream = stdin;
    interp->out_stream = stdout;
    interp->err_stream = stderr;
    interp->error.type = RUNTIME_OK;

    /* Initialize Globals */
    interp->global_capacity = (program->global_count > 0) ? (program->global_count + 4) : 8;
    interp->global_count = 0;
    interp->globals = (VariableSlot *)malloc(sizeof(VariableSlot) * interp->global_capacity);

    for (int g = 0; g < program->global_count; g++) {
        IRVar *gvar = program->globals[g];
        add_variable_slot(&interp->globals, &interp->global_count, &interp->global_capacity,
                          gvar->var_id, gvar->name, gvar->type,
                          gvar->is_array, gvar->array_size);
    }

    /* Pre-index function table with label maps */
    interp->function_capacity = (program->function_count > 0) ? program->function_count : 4;
    interp->function_count = 0;
    interp->function_table = (FunctionEntry *)malloc(sizeof(FunctionEntry) * interp->function_capacity);

    for (int f = 0; f < program->function_count; f++) {
        const IRFunction *func = program->functions[f];
        FunctionEntry *entry = &interp->function_table[interp->function_count++];
        entry->func = func;
        label_map_init(&entry->label_map);
        for (int i = 0; i < func->instruction_count; i++) {
            if (func->instructions[i]->opcode == IR_LABEL) {
                label_map_add(&entry->label_map, func->instructions[i]->dst.label_id, i);
            }
        }
    }

    return interp;
}

void interpreter_set_streams(Interpreter *interp, FILE *in, FILE *out, FILE *err) {
    if (!interp) return;
    interp->in_stream = in ? in : stdin;
    interp->out_stream = out ? out : stdout;
    interp->err_stream = err;
}

const RuntimeError *interpreter_get_error(const Interpreter *interp) {
    if (!interp) return NULL;
    return &interp->error;
}

void interpreter_destroy(Interpreter *interp) {
    if (!interp) return;

    free_variable_slots(interp->globals, interp->global_count);

    if (interp->function_table) {
        for (int f = 0; f < interp->function_count; f++) {
            label_map_free(&interp->function_table[f].label_map);
        }
        free(interp->function_table);
    }

    free(interp);
}

int interpreter_run(Interpreter *interp, int *exit_code) {
    if (!interp) {
        if (exit_code) *exit_code = 1;
        return 1;
    }

    /* 1. Execute synthetic __global_init if present */
    const FunctionEntry *init_entry = find_function_entry(interp, "__global_init");
    if (init_entry) {
        CallFrame *init_frame = call_frame_create(init_entry->func, &init_entry->label_map, NULL);
        if (init_frame) {
            execute_frame(interp, init_frame);
            call_frame_free(init_frame);
        }
        if (interp->error.type != RUNTIME_OK) {
            if (exit_code) *exit_code = 1;
            return 1;
        }
    }

    /* 2. Execute main function */
    const FunctionEntry *main_entry = find_function_entry(interp, "main");
    if (!main_entry) {
        set_runtime_error(interp, RUNTIME_ERR_NO_MAIN, 1, 1, "entry point 'main' not found");
        if (exit_code) *exit_code = 1;
        return 1;
    }

    CallFrame *main_frame = call_frame_create(main_entry->func, &main_entry->label_map, NULL);
    if (!main_frame) {
        set_runtime_error(interp, RUNTIME_ERR_INTERNAL, 1, 1, "out of memory allocating main frame");
        if (exit_code) *exit_code = 1;
        return 1;
    }

    RuntimeValue main_ret = execute_frame(interp, main_frame);
    call_frame_free(main_frame);

    if (interp->error.type != RUNTIME_OK) {
        if (exit_code) *exit_code = 1;
        return 1;
    }

    if (exit_code) {
        *exit_code = rt_val_to_int(main_ret);
    }
    return 0;
}

int interpreter_execute_program(const IRProgram *program, int *exit_code) {
    if (!program) {
        if (exit_code) *exit_code = 1;
        return 1;
    }
    Interpreter *interp = interpreter_create(program);
    if (!interp) {
        if (exit_code) *exit_code = 1;
        return 1;
    }
    int status = interpreter_run(interp, exit_code);
    interpreter_destroy(interp);
    return status;
}
