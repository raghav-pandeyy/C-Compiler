#define TokenType WindowsTokenType
#include <windows.h>
#undef TokenType

#include "backend.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdint.h>

#define MAX_PENDING_ARGS 64
#define MAX_FRAME_ENTRIES 256
#define MAX_FLOAT_CONSTANTS 256

/*
 * Float constant pool record for deduplicating float constants in .rdata
 */
typedef struct {
    uint32_t bits;
    float val;
    int id;
} FloatConstEntry;

/*
 * Variable or Temporary stack slot mapping
 */
typedef struct {
    int id;            /* var_id for variables, temp_id for temporaries */
    int is_temp;       /* 1 if temporary, 0 if variable */
    int offset;        /* positive offset from rbp: [rbp - offset], or negative for parameters [rbp + (-offset)] */
    SemType type;
    int is_array;
    int array_size;
} StackSlot;

/*
 * Function stack frame layout metadata
 */
typedef struct {
    const IRFunction *func;
    StackSlot slots[MAX_FRAME_ENTRIES];
    int slot_count;
    int local_space;       /* Total bytes for locals and temporaries */
    int outgoing_space;    /* Shadow space + outgoing stack args (at least 32) */
    int total_frame_size;  /* 16-byte aligned total frame size */
} FunctionFrame;

/*
 * Global backend state during code generation
 */
typedef struct {
    const IRProgram *program;
    FILE *out;
    FloatConstEntry float_pool[MAX_FLOAT_CONSTANTS];
    int float_count;

    IROperand pending_args[MAX_PENDING_ARGS];
    int pending_arg_count;
} CodeGenContext;

/*
 * Toolchain Auto-Discovery
 */
static char cached_gcc_path[512] = {0};

const char *backend_get_toolchain_path(void) {
    if (cached_gcc_path[0] != '\0') {
        return cached_gcc_path;
    }

    const char *env_gcc = getenv("C_COMPILER_GCC");
    if (env_gcc && env_gcc[0] != '\0') {
        strncpy(cached_gcc_path, env_gcc, sizeof(cached_gcc_path) - 1);
        return cached_gcc_path;
    }

    const char *codeblocks_gcc = "C:\\Program Files\\CodeBlocks\\MinGW\\bin\\gcc.exe";
    FILE *f = fopen(codeblocks_gcc, "rb");
    if (f) {
        fclose(f);
        strncpy(cached_gcc_path, codeblocks_gcc, sizeof(cached_gcc_path) - 1);
        return cached_gcc_path;
    }

    strncpy(cached_gcc_path, "gcc", sizeof(cached_gcc_path) - 1);
    return cached_gcc_path;
}

BackendConfig backend_default_config(void) {
    BackendConfig cfg;
    cfg.output_asm_path = NULL;
    cfg.output_exe_path = NULL;
    cfg.gcc_path = backend_get_toolchain_path();
    cfg.keep_asm = 0;
    cfg.verbose = 0;
    return cfg;
}

/*
 * Float constant registration
 */
static int register_float_constant(CodeGenContext *ctx, double dval) {
    float fval = (float)dval;
    union { float f; uint32_t u; } u;
    u.f = fval;

    for (int i = 0; i < ctx->float_count; i++) {
        if (ctx->float_pool[i].bits == u.u) {
            return ctx->float_pool[i].id;
        }
    }

    if (ctx->float_count < MAX_FLOAT_CONSTANTS) {
        int id = ctx->float_count;
        ctx->float_pool[id].bits = u.u;
        ctx->float_pool[id].val = fval;
        ctx->float_pool[id].id = id;
        ctx->float_count++;
        return id;
    }
    return 0;
}

static void collect_float_constants(CodeGenContext *ctx) {
    ctx->float_count = 0;
    for (int f = 0; f < ctx->program->function_count; f++) {
        const IRFunction *func = ctx->program->functions[f];
        for (int i = 0; i < func->instruction_count; i++) {
            const IRInstruction *instr = func->instructions[i];
            if (instr->src1.kind == IR_OPERAND_CONST_FLOAT) {
                register_float_constant(ctx, instr->src1.float_val);
            }
            if (instr->src2.kind == IR_OPERAND_CONST_FLOAT) {
                register_float_constant(ctx, instr->src2.float_val);
            }
            if (instr->dst.kind == IR_OPERAND_CONST_FLOAT) {
                register_float_constant(ctx, instr->dst.float_val);
            }
            if (instr->opcode == IR_PRINTF || instr->opcode == IR_SCANF) {
                for (int a = 0; a < instr->aux.io_arg_count; a++) {
                    if (instr->aux.io_args[a].kind == IR_OPERAND_CONST_FLOAT) {
                        register_float_constant(ctx, instr->aux.io_args[a].float_val);
                    }
                }
            }
        }
    }
}

/*
 * String ID lookup helper
 */
static int get_string_id(const IRProgram *prog, const char *str) {
    if (!prog || !str) return 0;
    for (int i = 0; i < prog->string_count; i++) {
        if (strcmp(prog->strings[i]->value, str) == 0) {
            return i;
        }
    }
    return 0;
}

/*
 * Frame Layout Construction
 */
static StackSlot *frame_find_var(FunctionFrame *frame, int var_id) {
    for (int i = 0; i < frame->slot_count; i++) {
        if (!frame->slots[i].is_temp && frame->slots[i].id == var_id) {
            return &frame->slots[i];
        }
    }
    return NULL;
}

static StackSlot *frame_find_temp(FunctionFrame *frame, int temp_id) {
    for (int i = 0; i < frame->slot_count; i++) {
        if (frame->slots[i].is_temp && frame->slots[i].id == temp_id) {
            return &frame->slots[i];
        }
    }
    return NULL;
}

static void frame_add_slot(FunctionFrame *frame, int id, int is_temp, int offset,
                           SemType type, int is_array, int array_size) {
    if (frame->slot_count < MAX_FRAME_ENTRIES) {
        StackSlot *s = &frame->slots[frame->slot_count++];
        s->id = id;
        s->is_temp = is_temp;
        s->offset = offset;
        s->type = type;
        s->is_array = is_array;
        s->array_size = array_size;
    }
}

static void build_function_frame(FunctionFrame *frame, const IRFunction *func) {
    memset(frame, 0, sizeof(FunctionFrame));
    frame->func = func;

    int current_offset = 0;

    /* 1. Map parameters: [rbp + 16 + p * 8] */
    for (int p = 0; p < func->param_count; p++) {
        IRVar *param = func->params[p];
        int pos_offset = 16 + p * 8;
        frame_add_slot(frame, param->var_id, 0, -pos_offset, param->type,
                       param->is_array, param->array_size);
    }

    /* 2. Map declared local variables */
    for (int l = 0; l < func->local_count; l++) {
        IRVar *local = func->locals[l];
        if (local->is_array) {
            int elem_size = (local->type == SEM_TYPE_CHAR) ? 1 : 4;
            int total_bytes = local->array_size * elem_size;
            total_bytes = (total_bytes + 7) & ~7; /* Align to 8 bytes */
            current_offset += total_bytes;
            frame_add_slot(frame, local->var_id, 0, current_offset, local->type, 1, local->array_size);
        } else {
            current_offset += 8;
            frame_add_slot(frame, local->var_id, 0, current_offset, local->type, 0, 0);
        }
    }

    /* 3. Scan instructions for any undeclared local variables (shadowing / nested blocks / io) */
    for (int i = 0; i < func->instruction_count; i++) {
        const IRInstruction *instr = func->instructions[i];
        const IROperand *ops[3] = { &instr->dst, &instr->src1, &instr->src2 };
        for (int o = 0; o < 3; o++) {
            if ((ops[o]->kind == IR_OPERAND_LOCAL || ops[o]->kind == IR_OPERAND_PARAM) && ops[o]->var.var_id > 0) {
                if (!frame_find_var(frame, ops[o]->var.var_id)) {
                    current_offset += 8;
                    frame_add_slot(frame, ops[o]->var.var_id, 0, current_offset, ops[o]->type, 0, 0);
                }
            }
        }
        if (instr->opcode == IR_PRINTF || instr->opcode == IR_SCANF) {
            for (int a = 0; a < instr->aux.io_arg_count; a++) {
                const IROperand *io_op = &instr->aux.io_args[a];
                if ((io_op->kind == IR_OPERAND_LOCAL || io_op->kind == IR_OPERAND_PARAM) && io_op->var.var_id > 0) {
                    if (!frame_find_var(frame, io_op->var.var_id)) {
                        current_offset += 8;
                        frame_add_slot(frame, io_op->var.var_id, 0, current_offset, io_op->type, 0, 0);
                    }
                }
            }
        }
    }

    /* 4. Scan instructions for all virtual temporaries */
    for (int i = 0; i < func->instruction_count; i++) {
        const IRInstruction *instr = func->instructions[i];
        const IROperand *ops[3] = { &instr->dst, &instr->src1, &instr->src2 };
        for (int o = 0; o < 3; o++) {
            if (ops[o]->kind == IR_OPERAND_TEMP) {
                if (!frame_find_temp(frame, ops[o]->temp_id)) {
                    current_offset += 8;
                    frame_add_slot(frame, ops[o]->temp_id, 1, current_offset, ops[o]->type, 0, 0);
                }
            }
        }
        if (instr->opcode == IR_PRINTF || instr->opcode == IR_SCANF) {
            for (int a = 0; a < instr->aux.io_arg_count; a++) {
                const IROperand *io_op = &instr->aux.io_args[a];
                if (io_op->kind == IR_OPERAND_TEMP) {
                    if (!frame_find_temp(frame, io_op->temp_id)) {
                        current_offset += 8;
                        frame_add_slot(frame, io_op->temp_id, 1, current_offset, io_op->type, 0, 0);
                    }
                }
            }
        }
    }

    frame->local_space = current_offset;

    /* 5. Calculate outgoing call area */
    int max_call_args = 0;
    int cur_param_count = 0;
    for (int i = 0; i < func->instruction_count; i++) {
        const IRInstruction *instr = func->instructions[i];
        if (instr->opcode == IR_PARAM) {
            cur_param_count++;
        } else if (instr->opcode == IR_CALL) {
            if (cur_param_count > max_call_args) max_call_args = cur_param_count;
            cur_param_count = 0;
        } else if (instr->opcode == IR_PRINTF || instr->opcode == IR_SCANF) {
            int io_total = instr->aux.io_arg_count + 1; /* format string + arguments */
            if (io_total > max_call_args) max_call_args = io_total;
            cur_param_count = 0;
        }
    }

    frame->outgoing_space = (max_call_args > 4) ? (max_call_args * 8) : 32;
    frame->outgoing_space = (frame->outgoing_space + 15) & ~15;

    int total_raw = frame->local_space + frame->outgoing_space;
    frame->total_frame_size = (total_raw + 15) & ~15;
}

/*
 * Operand Memory Reference Formatter
 */
static void get_operand_mem(const IROperand *op, FunctionFrame *frame, char *buf, size_t size) {
    if (op->kind == IR_OPERAND_LOCAL || op->kind == IR_OPERAND_PARAM) {
        StackSlot *slot = frame_find_var(frame, op->var.var_id);
        if (slot) {
            if (slot->offset < 0) {
                snprintf(buf, size, "[rbp + %d]", -slot->offset);
            } else {
                snprintf(buf, size, "[rbp - %d]", slot->offset);
            }
            return;
        }
        snprintf(buf, size, "[rbp - 8]");
        return;
    }

    if (op->kind == IR_OPERAND_TEMP) {
        StackSlot *slot = frame_find_temp(frame, op->temp_id);
        if (slot) {
            snprintf(buf, size, "[rbp - %d]", slot->offset);
            return;
        }
        snprintf(buf, size, "[rbp - 8]");
        return;
    }

    if (op->kind == IR_OPERAND_GLOBAL) {
        snprintf(buf, size, "[rip + %s]", op->var.name);
        return;
    }

    snprintf(buf, size, "[rbp - 8]");
}

/*
 * Code Emission Helpers
 */
static void emit_load_int(FILE *out, const IROperand *op, const char *reg, FunctionFrame *frame) {
    if (op->kind == IR_OPERAND_CONST_INT) {
        fprintf(out, "    mov %s, %d\n", reg, op->int_val);
    } else if (op->kind == IR_OPERAND_CONST_CHAR) {
        fprintf(out, "    mov %s, %d\n", reg, (int)op->char_val);
    } else {
        char mem[64];
        get_operand_mem(op, frame, mem, sizeof(mem));
        if (op->type == SEM_TYPE_CHAR) {
            fprintf(out, "    movsx %s, BYTE PTR %s\n", reg, mem);
        } else {
            fprintf(out, "    mov %s, DWORD PTR %s\n", reg, mem);
        }
    }
}

static void emit_load_float(CodeGenContext *ctx, const IROperand *op, const char *xmm_reg, FunctionFrame *frame) {
    FILE *out = ctx->out;
    if (op->kind == IR_OPERAND_CONST_FLOAT) {
        int flt_id = register_float_constant(ctx, op->float_val);
        fprintf(out, "    movss %s, DWORD PTR [rip + .LC_flt_%d]\n", xmm_reg, flt_id);
    } else {
        char mem[64];
        get_operand_mem(op, frame, mem, sizeof(mem));
        fprintf(out, "    movss %s, DWORD PTR %s\n", xmm_reg, mem);
    }
}

static void emit_store_int(FILE *out, const IROperand *dst, const char *reg, FunctionFrame *frame) {
    char mem[64];
    get_operand_mem(dst, frame, mem, sizeof(mem));
    if (dst->type == SEM_TYPE_CHAR) {
        char byte_reg[4] = "al";
        if (strcmp(reg, "ecx") == 0) strcpy(byte_reg, "cl");
        else if (strcmp(reg, "edx") == 0) strcpy(byte_reg, "dl");
        fprintf(out, "    mov BYTE PTR %s, %s\n", mem, byte_reg);
    } else {
        fprintf(out, "    mov DWORD PTR %s, %s\n", mem, reg);
    }
}

static void emit_store_float(FILE *out, const IROperand *dst, const char *xmm_reg, FunctionFrame *frame) {
    char mem[64];
    get_operand_mem(dst, frame, mem, sizeof(mem));
    fprintf(out, "    movss DWORD PTR %s, %s\n", mem, xmm_reg);
}

/*
 * Emit Function Body
 */
static void emit_function(CodeGenContext *ctx, const IRFunction *func) {
    FILE *out = ctx->out;
    FunctionFrame frame;
    build_function_frame(&frame, func);

    fprintf(out, "\n    .globl %s\n", func->name);
    fprintf(out, "    .def %s; .scl 2; .type 32; .endef\n", func->name);
    fprintf(out, "%s:\n", func->name);

    /* Prologue */
    fprintf(out, "    push rbp\n");
    fprintf(out, "    mov rbp, rsp\n");
    fprintf(out, "    sub rsp, %d\n", frame.total_frame_size);

    /* Spill incoming register parameters to shadow space [rbp + 16..40] */
    if (func->param_count > 0) {
        if (func->params[0]->type == SEM_TYPE_FLOAT) {
            fprintf(out, "    movss DWORD PTR [rbp + 16], xmm0\n");
        } else {
            fprintf(out, "    mov DWORD PTR [rbp + 16], ecx\n");
        }
    }
    if (func->param_count > 1) {
        if (func->params[1]->type == SEM_TYPE_FLOAT) {
            fprintf(out, "    movss DWORD PTR [rbp + 24], xmm1\n");
        } else {
            fprintf(out, "    mov DWORD PTR [rbp + 24], edx\n");
        }
    }
    if (func->param_count > 2) {
        if (func->params[2]->type == SEM_TYPE_FLOAT) {
            fprintf(out, "    movss DWORD PTR [rbp + 32], xmm2\n");
        } else {
            fprintf(out, "    mov DWORD PTR [rbp + 32], r8d\n");
        }
    }
    if (func->param_count > 3) {
        if (func->params[3]->type == SEM_TYPE_FLOAT) {
            fprintf(out, "    movss DWORD PTR [rbp + 40], xmm3\n");
        } else {
            fprintf(out, "    mov DWORD PTR [rbp + 40], r9d\n");
        }
    }

    /* In main, invoke __global_init immediately */
    if (strcmp(func->name, "main") == 0) {
        fprintf(out, "    call __global_init\n");
    }

    ctx->pending_arg_count = 0;

    /* Emit Instructions */
    for (int i = 0; i < func->instruction_count; i++) {
        const IRInstruction *instr = func->instructions[i];

        switch (instr->opcode) {
            case IR_NOP:
            case IR_DECL:
            case IR_DECL_ARRAY:
                break;

            case IR_LABEL:
                fprintf(out, ".%s_L%d:\n", func->name, instr->dst.label_id);
                break;

            case IR_JUMP:
                fprintf(out, "    jmp .%s_L%d\n", func->name, instr->src1.label_id);
                break;

            case IR_BRANCH_TRUE:
                emit_load_int(out, &instr->src1, "eax", &frame);
                fprintf(out, "    cmp eax, 0\n");
                fprintf(out, "    jne .%s_L%d\n", func->name, instr->src2.label_id);
                break;

            case IR_BRANCH_FALSE:
                emit_load_int(out, &instr->src1, "eax", &frame);
                fprintf(out, "    cmp eax, 0\n");
                fprintf(out, "    je .%s_L%d\n", func->name, instr->src2.label_id);
                break;

            case IR_MOVE:
                if (instr->dst.type == SEM_TYPE_FLOAT) {
                    emit_load_float(ctx, &instr->src1, "xmm0", &frame);
                    emit_store_float(out, &instr->dst, "xmm0", &frame);
                } else {
                    emit_load_int(out, &instr->src1, "eax", &frame);
                    emit_store_int(out, &instr->dst, "eax", &frame);
                }
                break;

            case IR_ADD:
                if (instr->dst.type == SEM_TYPE_FLOAT) {
                    emit_load_float(ctx, &instr->src1, "xmm0", &frame);
                    emit_load_float(ctx, &instr->src2, "xmm1", &frame);
                    fprintf(out, "    addss xmm0, xmm1\n");
                    emit_store_float(out, &instr->dst, "xmm0", &frame);
                } else {
                    emit_load_int(out, &instr->src1, "eax", &frame);
                    emit_load_int(out, &instr->src2, "edx", &frame);
                    fprintf(out, "    add eax, edx\n");
                    emit_store_int(out, &instr->dst, "eax", &frame);
                }
                break;

            case IR_SUB:
                if (instr->dst.type == SEM_TYPE_FLOAT) {
                    emit_load_float(ctx, &instr->src1, "xmm0", &frame);
                    emit_load_float(ctx, &instr->src2, "xmm1", &frame);
                    fprintf(out, "    subss xmm0, xmm1\n");
                    emit_store_float(out, &instr->dst, "xmm0", &frame);
                } else {
                    emit_load_int(out, &instr->src1, "eax", &frame);
                    emit_load_int(out, &instr->src2, "edx", &frame);
                    fprintf(out, "    sub eax, edx\n");
                    emit_store_int(out, &instr->dst, "eax", &frame);
                }
                break;

            case IR_MUL:
                if (instr->dst.type == SEM_TYPE_FLOAT) {
                    emit_load_float(ctx, &instr->src1, "xmm0", &frame);
                    emit_load_float(ctx, &instr->src2, "xmm1", &frame);
                    fprintf(out, "    mulss xmm0, xmm1\n");
                    emit_store_float(out, &instr->dst, "xmm0", &frame);
                } else {
                    emit_load_int(out, &instr->src1, "eax", &frame);
                    emit_load_int(out, &instr->src2, "edx", &frame);
                    fprintf(out, "    imul eax, edx\n");
                    emit_store_int(out, &instr->dst, "eax", &frame);
                }
                break;

            case IR_DIV:
                if (instr->dst.type == SEM_TYPE_FLOAT) {
                    emit_load_float(ctx, &instr->src1, "xmm0", &frame);
                    emit_load_float(ctx, &instr->src2, "xmm1", &frame);
                    fprintf(out, "    divss xmm0, xmm1\n");
                    emit_store_float(out, &instr->dst, "xmm0", &frame);
                } else {
                    emit_load_int(out, &instr->src1, "eax", &frame);
                    fprintf(out, "    cdq\n");
                    emit_load_int(out, &instr->src2, "ecx", &frame);
                    fprintf(out, "    idiv ecx\n");
                    emit_store_int(out, &instr->dst, "eax", &frame);
                }
                break;

            case IR_MOD:
                emit_load_int(out, &instr->src1, "eax", &frame);
                fprintf(out, "    cdq\n");
                emit_load_int(out, &instr->src2, "ecx", &frame);
                fprintf(out, "    idiv ecx\n");
                emit_store_int(out, &instr->dst, "edx", &frame);
                break;

            case IR_NEG:
                if (instr->dst.type == SEM_TYPE_FLOAT) {
                    emit_load_float(ctx, &instr->src1, "xmm0", &frame);
                    fprintf(out, "    xorps xmm1, xmm1\n");
                    fprintf(out, "    subss xmm1, xmm0\n");
                    emit_store_float(out, &instr->dst, "xmm1", &frame);
                } else {
                    emit_load_int(out, &instr->src1, "eax", &frame);
                    fprintf(out, "    neg eax\n");
                    emit_store_int(out, &instr->dst, "eax", &frame);
                }
                break;

            case IR_POS:
                if (instr->dst.type == SEM_TYPE_FLOAT) {
                    emit_load_float(ctx, &instr->src1, "xmm0", &frame);
                    emit_store_float(out, &instr->dst, "xmm0", &frame);
                } else {
                    emit_load_int(out, &instr->src1, "eax", &frame);
                    emit_store_int(out, &instr->dst, "eax", &frame);
                }
                break;

            case IR_NOT:
                emit_load_int(out, &instr->src1, "eax", &frame);
                fprintf(out, "    cmp eax, 0\n");
                fprintf(out, "    sete al\n");
                fprintf(out, "    movzx eax, al\n");
                emit_store_int(out, &instr->dst, "eax", &frame);
                break;

            case IR_LT:
            case IR_LE:
            case IR_GT:
            case IR_GE:
            case IR_EQ:
            case IR_NE: {
                int is_float_cmp = (instr->src1.type == SEM_TYPE_FLOAT || instr->src2.type == SEM_TYPE_FLOAT);
                if (is_float_cmp) {
                    emit_load_float(ctx, &instr->src1, "xmm0", &frame);
                    emit_load_float(ctx, &instr->src2, "xmm1", &frame);
                    fprintf(out, "    ucomiss xmm0, xmm1\n");
                    const char *setcc = "sete";
                    switch (instr->opcode) {
                        case IR_LT: setcc = "setb"; break;
                        case IR_LE: setcc = "setbe"; break;
                        case IR_GT: setcc = "seta"; break;
                        case IR_GE: setcc = "setae"; break;
                        case IR_EQ: setcc = "sete"; break;
                        case IR_NE: setcc = "setne"; break;
                        default: break;
                    }
                    fprintf(out, "    %s al\n", setcc);
                } else {
                    emit_load_int(out, &instr->src1, "eax", &frame);
                    emit_load_int(out, &instr->src2, "edx", &frame);
                    fprintf(out, "    cmp eax, edx\n");
                    const char *setcc = "sete";
                    switch (instr->opcode) {
                        case IR_LT: setcc = "setl"; break;
                        case IR_LE: setcc = "setle"; break;
                        case IR_GT: setcc = "setg"; break;
                        case IR_GE: setcc = "setge"; break;
                        case IR_EQ: setcc = "sete"; break;
                        case IR_NE: setcc = "setne"; break;
                        default: break;
                    }
                    fprintf(out, "    %s al\n", setcc);
                }
                fprintf(out, "    movzx eax, al\n");
                emit_store_int(out, &instr->dst, "eax", &frame);
                break;
            }

            case IR_ARRAY_LOAD: {
                emit_load_int(out, &instr->src2, "eax", &frame);
                fprintf(out, "    movsxd rax, eax\n");
                if (instr->src1.kind == IR_OPERAND_GLOBAL) {
                    fprintf(out, "    lea rcx, [rip + %s]\n", instr->src1.var.name);
                } else {
                    StackSlot *arr_slot = frame_find_var(&frame, instr->src1.var.var_id);
                    int arr_offset = arr_slot ? arr_slot->offset : 0;
                    fprintf(out, "    lea rcx, [rbp - %d]\n", arr_offset);
                }
                if (instr->dst.type == SEM_TYPE_FLOAT) {
                    fprintf(out, "    movss xmm0, DWORD PTR [rcx + rax * 4]\n");
                    emit_store_float(out, &instr->dst, "xmm0", &frame);
                } else if (instr->dst.type == SEM_TYPE_CHAR) {
                    fprintf(out, "    movsx eax, BYTE PTR [rcx + rax * 1]\n");
                    emit_store_int(out, &instr->dst, "eax", &frame);
                } else {
                    fprintf(out, "    mov eax, DWORD PTR [rcx + rax * 4]\n");
                    emit_store_int(out, &instr->dst, "eax", &frame);
                }
                break;
            }

            case IR_ARRAY_STORE: {
                emit_load_int(out, &instr->src1, "eax", &frame);
                fprintf(out, "    movsxd rax, eax\n");
                if (instr->dst.kind == IR_OPERAND_GLOBAL) {
                    fprintf(out, "    lea rcx, [rip + %s]\n", instr->dst.var.name);
                } else {
                    StackSlot *arr_slot = frame_find_var(&frame, instr->dst.var.var_id);
                    int arr_offset = arr_slot ? arr_slot->offset : 0;
                    fprintf(out, "    lea rcx, [rbp - %d]\n", arr_offset);
                }
                if (instr->src2.type == SEM_TYPE_FLOAT) {
                    emit_load_float(ctx, &instr->src2, "xmm0", &frame);
                    fprintf(out, "    movss DWORD PTR [rcx + rax * 4], xmm0\n");
                } else if (instr->src2.type == SEM_TYPE_CHAR) {
                    emit_load_int(out, &instr->src2, "edx", &frame);
                    fprintf(out, "    mov BYTE PTR [rcx + rax * 1], dl\n");
                } else {
                    emit_load_int(out, &instr->src2, "edx", &frame);
                    fprintf(out, "    mov DWORD PTR [rcx + rax * 4], edx\n");
                }
                break;
            }

            case IR_CAST: {
                SemType target_t = instr->dst.type;
                SemType src_t = instr->src1.type;
                if (target_t == SEM_TYPE_FLOAT && src_t == SEM_TYPE_INT) {
                    emit_load_int(out, &instr->src1, "eax", &frame);
                    fprintf(out, "    cvtsi2ss xmm0, eax\n");
                    emit_store_float(out, &instr->dst, "xmm0", &frame);
                } else if (target_t == SEM_TYPE_FLOAT && src_t == SEM_TYPE_CHAR) {
                    emit_load_int(out, &instr->src1, "eax", &frame);
                    fprintf(out, "    cvtsi2ss xmm0, eax\n");
                    emit_store_float(out, &instr->dst, "xmm0", &frame);
                } else if (target_t == SEM_TYPE_INT && src_t == SEM_TYPE_FLOAT) {
                    emit_load_float(ctx, &instr->src1, "xmm0", &frame);
                    fprintf(out, "    cvttss2si eax, xmm0\n");
                    emit_store_int(out, &instr->dst, "eax", &frame);
                } else if (target_t == SEM_TYPE_CHAR && src_t == SEM_TYPE_FLOAT) {
                    emit_load_float(ctx, &instr->src1, "xmm0", &frame);
                    fprintf(out, "    cvttss2si eax, xmm0\n");
                    emit_store_int(out, &instr->dst, "eax", &frame);
                } else {
                    emit_load_int(out, &instr->src1, "eax", &frame);
                    emit_store_int(out, &instr->dst, "eax", &frame);
                }
                break;
            }

            case IR_PARAM:
                if (ctx->pending_arg_count < MAX_PENDING_ARGS) {
                    ctx->pending_args[ctx->pending_arg_count++] = instr->src1;
                }
                break;

            case IR_CALL: {
                const char *callee = instr->src1.func.name;
                int arg_count = ctx->pending_arg_count;

                for (int a = 0; a < arg_count; a++) {
                    const IROperand *arg = &ctx->pending_args[a];
                    if (a == 0) {
                        if (arg->type == SEM_TYPE_FLOAT) emit_load_float(ctx, arg, "xmm0", &frame);
                        else emit_load_int(out, arg, "ecx", &frame);
                    } else if (a == 1) {
                        if (arg->type == SEM_TYPE_FLOAT) emit_load_float(ctx, arg, "xmm1", &frame);
                        else emit_load_int(out, arg, "edx", &frame);
                    } else if (a == 2) {
                        if (arg->type == SEM_TYPE_FLOAT) emit_load_float(ctx, arg, "xmm2", &frame);
                        else emit_load_int(out, arg, "r8d", &frame);
                    } else if (a == 3) {
                        if (arg->type == SEM_TYPE_FLOAT) emit_load_float(ctx, arg, "xmm3", &frame);
                        else emit_load_int(out, arg, "r9d", &frame);
                    } else {
                        if (arg->type == SEM_TYPE_FLOAT) {
                            emit_load_float(ctx, arg, "xmm4", &frame);
                            fprintf(out, "    movss DWORD PTR [rsp + %d], xmm4\n", a * 8);
                        } else {
                            emit_load_int(out, arg, "eax", &frame);
                            fprintf(out, "    mov DWORD PTR [rsp + %d], eax\n", a * 8);
                        }
                    }
                }

                fprintf(out, "    call %s\n", callee);
                ctx->pending_arg_count = 0;

                if (instr->dst.kind != IR_OPERAND_NONE) {
                    if (instr->dst.type == SEM_TYPE_FLOAT) {
                        emit_store_float(out, &instr->dst, "xmm0", &frame);
                    } else {
                        emit_store_int(out, &instr->dst, "eax", &frame);
                    }
                }
                break;
            }

            case IR_RETURN:
                if (instr->src1.kind != IR_OPERAND_NONE) {
                    if (instr->src1.type == SEM_TYPE_FLOAT) {
                        emit_load_float(ctx, &instr->src1, "xmm0", &frame);
                    } else {
                        emit_load_int(out, &instr->src1, "eax", &frame);
                    }
                }
                fprintf(out, "    jmp .%s_epilogue\n", func->name);
                break;

            case IR_PRINTF: {
                int str_id = get_string_id(ctx->program, instr->aux.format_str);
                fprintf(out, "    lea rcx, [rip + .LC_str_%d]\n", str_id);

                for (int a = 0; a < instr->aux.io_arg_count; a++) {
                    const IROperand *arg = &instr->aux.io_args[a];
                    int pos = a + 1;
                    if (pos == 1) {
                        if (arg->kind == IR_OPERAND_STRING) {
                            int s_id = arg->str_id;
                            fprintf(out, "    lea rdx, [rip + .LC_str_%d]\n", s_id);
                        } else if (arg->type == SEM_TYPE_FLOAT) {
                            emit_load_float(ctx, arg, "xmm1", &frame);
                            fprintf(out, "    cvtss2sd xmm1, xmm1\n");
                            fprintf(out, "    movq rdx, xmm1\n");
                        } else {
                            emit_load_int(out, arg, "edx", &frame);
                        }
                    } else if (pos == 2) {
                        if (arg->kind == IR_OPERAND_STRING) {
                            int s_id = arg->str_id;
                            fprintf(out, "    lea r8, [rip + .LC_str_%d]\n", s_id);
                        } else if (arg->type == SEM_TYPE_FLOAT) {
                            emit_load_float(ctx, arg, "xmm2", &frame);
                            fprintf(out, "    cvtss2sd xmm2, xmm2\n");
                            fprintf(out, "    movq r8, xmm2\n");
                        } else {
                            emit_load_int(out, arg, "r8d", &frame);
                        }
                    } else if (pos == 3) {
                        if (arg->kind == IR_OPERAND_STRING) {
                            int s_id = arg->str_id;
                            fprintf(out, "    lea r9, [rip + .LC_str_%d]\n", s_id);
                        } else if (arg->type == SEM_TYPE_FLOAT) {
                            emit_load_float(ctx, arg, "xmm3", &frame);
                            fprintf(out, "    cvtss2sd xmm3, xmm3\n");
                            fprintf(out, "    movq r9, xmm3\n");
                        } else {
                            emit_load_int(out, arg, "r9d", &frame);
                        }
                    } else {
                        if (arg->kind == IR_OPERAND_STRING) {
                            int s_id = arg->str_id;
                            fprintf(out, "    lea rax, [rip + .LC_str_%d]\n", s_id);
                            fprintf(out, "    mov QWORD PTR [rsp + %d], rax\n", pos * 8);
                        } else if (arg->type == SEM_TYPE_FLOAT) {
                            emit_load_float(ctx, arg, "xmm4", &frame);
                            fprintf(out, "    cvtss2sd xmm4, xmm4\n");
                            fprintf(out, "    movsd QWORD PTR [rsp + %d], xmm4\n", pos * 8);
                        } else {
                            emit_load_int(out, arg, "eax", &frame);
                            fprintf(out, "    mov DWORD PTR [rsp + %d], eax\n", pos * 8);
                        }
                    }
                }
                fprintf(out, "    call printf\n");
                break;
            }

            case IR_SCANF: {
                int str_id = get_string_id(ctx->program, instr->aux.format_str);
                fprintf(out, "    lea rcx, [rip + .LC_str_%d]\n", str_id);

                for (int a = 0; a < instr->aux.io_arg_count; a++) {
                    const IROperand *arg = &instr->aux.io_args[a];
                    int pos = a + 1;
                    char mem[64];
                    get_operand_mem(arg, &frame, mem, sizeof(mem));

                    const char *target_reg = "rdx";
                    if (pos == 2) target_reg = "r8";
                    else if (pos == 3) target_reg = "r9";

                    if (pos <= 3) {
                        fprintf(out, "    lea %s, %s\n", target_reg, mem);
                    } else {
                        fprintf(out, "    lea rax, %s\n", mem);
                        fprintf(out, "    mov QWORD PTR [rsp + %d], rax\n", pos * 8);
                    }
                }
                fprintf(out, "    call scanf\n");
                break;
            }
        }
    }

    /* Epilogue */
    fprintf(out, ".%s_epilogue:\n", func->name);
    fprintf(out, "    mov rsp, rbp\n");
    fprintf(out, "    pop rbp\n");
    fprintf(out, "    ret\n");
}

/*
 * Assembly Generation Entry Point
 */
int backend_emit_assembly(const IRProgram *program, FILE *out) {
    if (!program || !out) return 1;

    CodeGenContext ctx;
    memset(&ctx, 0, sizeof(CodeGenContext));
    ctx.program = program;
    ctx.out = out;

    collect_float_constants(&ctx);

    fprintf(out, "    .intel_syntax noprefix\n");

    /* 1. String Literals & Float Constants */
    fprintf(out, "    .section .rdata,\"dr\"\n");
    for (int i = 0; i < program->string_count; i++) {
        fprintf(out, ".LC_str_%d:\n", i);
        const char *s = program->strings[i]->value;
        fprintf(out, "    .byte ");
        size_t len = strlen(s);
        for (size_t b = 0; b < len; b++) {
            fprintf(out, "%u, ", (unsigned char)s[b]);
        }
        fprintf(out, "0\n");
    }

    for (int i = 0; i < ctx.float_count; i++) {
        fprintf(out, "    .align 4\n");
        fprintf(out, ".LC_flt_%d:\n", ctx.float_pool[i].id);
        fprintf(out, "    .long %u\n", ctx.float_pool[i].bits);
    }

    /* 2. Global Variables */
    if (program->global_count > 0) {
        fprintf(out, "    .data\n");
        for (int i = 0; i < program->global_count; i++) {
            IRVar *gvar = program->globals[i];
            int elem_size = (gvar->type == SEM_TYPE_CHAR) ? 1 : 4;
            int total_bytes = gvar->is_array ? (gvar->array_size * elem_size) : 8;
            fprintf(out, "    .globl %s\n", gvar->name);
            fprintf(out, "    .align 8\n");
            fprintf(out, "%s:\n", gvar->name);
            fprintf(out, "    .space %d\n", total_bytes);
        }
    }

    /* 3. Text Section & Functions */
    fprintf(out, "    .text\n");
    for (int f = 0; f < program->function_count; f++) {
        emit_function(&ctx, program->functions[f]);
    }

    /* External references for C runtime */
    fprintf(out, "    .def printf; .scl 2; .type 32; .endef\n");
    fprintf(out, "    .def scanf; .scl 2; .type 32; .endef\n");

    return 0;
}

int backend_emit_assembly_file(const IRProgram *program, const char *asm_filepath) {
    if (!program || !asm_filepath) return 1;
    FILE *f = fopen(asm_filepath, "w");
    if (!f) return 1;
    int status = backend_emit_assembly(program, f);
    fclose(f);
    return status;
}

/*
 * Compile Assembly to Native Executable via GCC
 */
int backend_compile_to_executable(const IRProgram *program,
                                 const char *exe_filepath,
                                 const BackendConfig *config) {
    if (!program || !exe_filepath) return 1;

    BackendConfig cfg = config ? *config : backend_default_config();
    const char *gcc_bin = cfg.gcc_path ? cfg.gcc_path : backend_get_toolchain_path();

    char temp_asm[512];
    if (cfg.output_asm_path) {
        strncpy(temp_asm, cfg.output_asm_path, sizeof(temp_asm) - 1);
        temp_asm[sizeof(temp_asm) - 1] = '\0';
    } else {
        snprintf(temp_asm, sizeof(temp_asm), "%s.s", exe_filepath);
    }

    if (backend_emit_assembly_file(program, temp_asm) != 0) {
        return 1;
    }

    /* Construct GCC command: "gcc_path" "asm_path" -o "exe_path" */
    char cmd[2048];
    snprintf(cmd, sizeof(cmd), "\"%s\" \"%s\" -o \"%s\"", gcc_bin, temp_asm, exe_filepath);

    STARTUPINFOA si;
    PROCESS_INFORMATION pi;
    ZeroMemory(&si, sizeof(si));
    si.cb = sizeof(si);
    ZeroMemory(&pi, sizeof(pi));

    if (!CreateProcessA(NULL, cmd, NULL, NULL, FALSE, 0, NULL, NULL, &si, &pi)) {
        if (!cfg.keep_asm) remove(temp_asm);
        return 1;
    }

    WaitForSingleObject(pi.hProcess, INFINITE);
    DWORD exit_code = 0;
    GetExitCodeProcess(pi.hProcess, &exit_code);
    CloseHandle(pi.hProcess);
    CloseHandle(pi.hThread);

    if (!cfg.keep_asm) {
        remove(temp_asm);
    }

    return (exit_code == 0) ? 0 : (int)exit_code;
}

/*
 * Extended Native Execution
 */
int backend_run_executable_extended(const char *exe_filepath,
                                    const char *stdin_input,
                                    char *stdout_buf,
                                    size_t buf_size,
                                    int *exit_code) {
    if (!exe_filepath) return 1;

    char cmd[1024];
    snprintf(cmd, sizeof(cmd), "\"%s\"", exe_filepath);

    SECURITY_ATTRIBUTES sa;
    ZeroMemory(&sa, sizeof(sa));
    sa.nLength = sizeof(SECURITY_ATTRIBUTES);
    sa.bInheritHandle = TRUE;
    sa.lpSecurityDescriptor = NULL;

    HANDLE hIn = NULL;
    HANDLE hOut = NULL;
    char in_path[MAX_PATH] = "";
    char out_path[MAX_PATH] = "";

    if (stdin_input) {
        snprintf(in_path, sizeof(in_path), "%s.in.tmp", exe_filepath);
        FILE *fin = fopen(in_path, "wb");
        if (fin) {
            fputs(stdin_input, fin);
            fclose(fin);
        }
        hIn = CreateFileA(in_path, GENERIC_READ, FILE_SHARE_READ, &sa, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, NULL);
    }

    if (stdout_buf && buf_size > 0) {
        snprintf(out_path, sizeof(out_path), "%s.out.tmp", exe_filepath);
        hOut = CreateFileA(out_path, GENERIC_WRITE, FILE_SHARE_READ | FILE_SHARE_WRITE, &sa, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, NULL);
    }

    STARTUPINFOA si;
    PROCESS_INFORMATION pi;
    ZeroMemory(&si, sizeof(si));
    si.cb = sizeof(si);
    ZeroMemory(&pi, sizeof(pi));

    if (hIn != NULL || hOut != NULL) {
        si.dwFlags |= STARTF_USESTDHANDLES;
        si.hStdInput = hIn ? hIn : GetStdHandle(STD_INPUT_HANDLE);
        si.hStdOutput = hOut ? hOut : GetStdHandle(STD_OUTPUT_HANDLE);
        si.hStdError = hOut ? hOut : GetStdHandle(STD_ERROR_HANDLE);
    }

    if (!CreateProcessA(NULL, cmd, NULL, NULL, TRUE, 0, NULL, NULL, &si, &pi)) {
        if (hIn) { CloseHandle(hIn); if (in_path[0]) remove(in_path); }
        if (hOut) { CloseHandle(hOut); if (out_path[0]) remove(out_path); }
        return 1;
    }

    WaitForSingleObject(pi.hProcess, INFINITE);
    DWORD code = 0;
    GetExitCodeProcess(pi.hProcess, &code);
    CloseHandle(pi.hProcess);
    CloseHandle(pi.hThread);

    if (hIn) {
        CloseHandle(hIn);
        if (in_path[0]) remove(in_path);
    }

    if (hOut) {
        CloseHandle(hOut);
        if (out_path[0] && stdout_buf && buf_size > 0) {
            FILE *fout = fopen(out_path, "rb");
            if (fout) {
                size_t n = fread(stdout_buf, 1, buf_size - 1, fout);
                stdout_buf[n] = '\0';
                fclose(fout);
                /* Normalize CRLF to LF */
                char *dst = stdout_buf;
                for (char *src = stdout_buf; *src; src++) {
                    if (*src == '\r' && *(src + 1) == '\n') {
                        continue;
                    }
                    *dst++ = *src;
                }
                *dst = '\0';
            } else {
                stdout_buf[0] = '\0';
            }
            remove(out_path);
        }
    }

    if (exit_code) {
        *exit_code = (int)code;
    }
    return 0;
}

int backend_run_executable(const char *exe_filepath, int *exit_code) {
    return backend_run_executable_extended(exe_filepath, NULL, NULL, 0, exit_code);
}

int backend_compile_and_run_extended(const IRProgram *program,
                                     const char *stdin_input,
                                     char *stdout_buf,
                                     size_t buf_size,
                                     int *exit_code,
                                     const BackendConfig *config) {
    if (!program) return 1;

    char temp_exe[512] = "build/temp_native_exec.exe";
    if (config && config->output_exe_path) {
        strncpy(temp_exe, config->output_exe_path, sizeof(temp_exe) - 1);
        temp_exe[sizeof(temp_exe) - 1] = '\0';
    }

    int compile_status = backend_compile_to_executable(program, temp_exe, config);
    if (compile_status != 0) {
        return compile_status;
    }

    int run_status = backend_run_executable_extended(temp_exe, stdin_input, stdout_buf, buf_size, exit_code);
    if (!config || !config->output_exe_path) {
        remove(temp_exe);
    }
    return run_status;
}

int backend_compile_and_run(const IRProgram *program, int *exit_code, const BackendConfig *config) {
    return backend_compile_and_run_extended(program, NULL, NULL, 0, exit_code, config);
}

