#include "ir.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static char *ir_copy_string(const char *str) {
    if (!str) return NULL;
    size_t len = strlen(str);
    char *copy = (char *)malloc(len + 1);
    if (!copy) {
        fprintf(stderr, "Fatal error: Out of memory copying string in IR\n");
        exit(1);
    }
    strcpy(copy, str);
    return copy;
}

/*
 * Operand Constructors
 */
IROperand ir_operand_none(void) {
    IROperand op;
    memset(&op, 0, sizeof(IROperand));
    op.kind = IR_OPERAND_NONE;
    op.type = SEM_TYPE_VOID;
    return op;
}

IROperand ir_operand_temp(int temp_id, SemType type) {
    IROperand op;
    memset(&op, 0, sizeof(IROperand));
    op.kind = IR_OPERAND_TEMP;
    op.type = type;
    op.temp_id = temp_id;
    return op;
}

IROperand ir_operand_local(const char *name, int var_id, SemType type) {
    IROperand op;
    memset(&op, 0, sizeof(IROperand));
    op.kind = IR_OPERAND_LOCAL;
    op.type = type;
    op.var.name = ir_copy_string(name);
    op.var.var_id = var_id;
    op.var.is_array = 0;
    op.var.array_size = 0;
    return op;
}

IROperand ir_operand_global(const char *name, int var_id, SemType type) {
    IROperand op;
    memset(&op, 0, sizeof(IROperand));
    op.kind = IR_OPERAND_GLOBAL;
    op.type = type;
    op.var.name = ir_copy_string(name);
    op.var.var_id = var_id;
    op.var.is_array = 0;
    op.var.array_size = 0;
    return op;
}

IROperand ir_operand_param(const char *name, int var_id, SemType type) {
    IROperand op;
    memset(&op, 0, sizeof(IROperand));
    op.kind = IR_OPERAND_PARAM;
    op.type = type;
    op.var.name = ir_copy_string(name);
    op.var.var_id = var_id;
    op.var.is_array = 0;
    op.var.array_size = 0;
    return op;
}

IROperand ir_operand_const_int(int val) {
    IROperand op;
    memset(&op, 0, sizeof(IROperand));
    op.kind = IR_OPERAND_CONST_INT;
    op.type = SEM_TYPE_INT;
    op.int_val = val;
    return op;
}

IROperand ir_operand_const_float(double val) {
    IROperand op;
    memset(&op, 0, sizeof(IROperand));
    op.kind = IR_OPERAND_CONST_FLOAT;
    op.type = SEM_TYPE_FLOAT;
    op.float_val = val;
    return op;
}

IROperand ir_operand_const_char(char val) {
    IROperand op;
    memset(&op, 0, sizeof(IROperand));
    op.kind = IR_OPERAND_CONST_CHAR;
    op.type = SEM_TYPE_CHAR;
    op.char_val = val;
    return op;
}

IROperand ir_operand_string(int str_id) {
    IROperand op;
    memset(&op, 0, sizeof(IROperand));
    op.kind = IR_OPERAND_STRING;
    op.type = SEM_TYPE_STRING;
    op.str_id = str_id;
    return op;
}

IROperand ir_operand_label(int label_id) {
    IROperand op;
    memset(&op, 0, sizeof(IROperand));
    op.kind = IR_OPERAND_LABEL;
    op.type = SEM_TYPE_VOID;
    op.label_id = label_id;
    return op;
}

IROperand ir_operand_function(const char *name, SemType return_type) {
    IROperand op;
    memset(&op, 0, sizeof(IROperand));
    op.kind = IR_OPERAND_FUNCTION;
    op.type = return_type;
    op.func.name = ir_copy_string(name);
    return op;
}

IROperand ir_operand_copy(const IROperand *op) {
    if (!op) return ir_operand_none();
    IROperand copy = *op;
    if (op->kind == IR_OPERAND_LOCAL || op->kind == IR_OPERAND_GLOBAL || op->kind == IR_OPERAND_PARAM) {
        copy.var.name = ir_copy_string(op->var.name);
    } else if (op->kind == IR_OPERAND_FUNCTION) {
        copy.func.name = ir_copy_string(op->func.name);
    }
    return copy;
}

void ir_operand_free(IROperand *op) {
    if (!op) return;
    if (op->kind == IR_OPERAND_LOCAL || op->kind == IR_OPERAND_GLOBAL || op->kind == IR_OPERAND_PARAM) {
        if (op->var.name) {
            free(op->var.name);
            op->var.name = NULL;
        }
    } else if (op->kind == IR_OPERAND_FUNCTION) {
        if (op->func.name) {
            free(op->func.name);
            op->func.name = NULL;
        }
    }
}

/*
 * Instruction Lifecycle
 */
IRInstruction *ir_instruction_create(IROpcode opcode, IROperand dst, IROperand src1, IROperand src2, int line, int col) {
    IRInstruction *instr = (IRInstruction *)malloc(sizeof(IRInstruction));
    if (!instr) {
        fprintf(stderr, "Fatal error: Out of memory allocating IRInstruction\n");
        exit(1);
    }
    instr->opcode = opcode;
    instr->dst = dst;
    instr->src1 = src1;
    instr->src2 = src2;
    instr->aux.format_str = NULL;
    instr->aux.io_args = NULL;
    instr->aux.io_arg_count = 0;
    instr->aux.call_arg_count = 0;
    instr->line = line;
    instr->column = col;
    return instr;
}

IRInstruction *ir_instruction_create_call(IROperand dst, const char *func_name, int arg_count, SemType ret_type, int line, int col) {
    IROperand src1 = ir_operand_function(func_name, ret_type);
    IROperand src2 = ir_operand_const_int(arg_count);
    IRInstruction *instr = ir_instruction_create(IR_CALL, dst, src1, src2, line, col);
    instr->aux.call_arg_count = arg_count;
    return instr;
}

IRInstruction *ir_instruction_create_io(IROpcode opcode, const char *format_str, IROperand *args, int arg_count, int line, int col) {
    IRInstruction *instr = ir_instruction_create(opcode, ir_operand_none(), ir_operand_none(), ir_operand_none(), line, col);
    instr->aux.format_str = ir_copy_string(format_str);
    instr->aux.io_arg_count = arg_count;
    if (arg_count > 0 && args) {
        instr->aux.io_args = (IROperand *)malloc(sizeof(IROperand) * arg_count);
        if (!instr->aux.io_args) {
            fprintf(stderr, "Fatal error: Out of memory allocating IR I/O args\n");
            exit(1);
        }
        for (int i = 0; i < arg_count; i++) {
            instr->aux.io_args[i] = ir_operand_copy(&args[i]);
        }
    } else {
        instr->aux.io_args = NULL;
    }
    return instr;
}

void ir_instruction_free(IRInstruction *instr) {
    if (!instr) return;
    ir_operand_free(&instr->dst);
    ir_operand_free(&instr->src1);
    ir_operand_free(&instr->src2);

    if (instr->aux.format_str) {
        free(instr->aux.format_str);
        instr->aux.format_str = NULL;
    }
    if (instr->aux.io_args) {
        for (int i = 0; i < instr->aux.io_arg_count; i++) {
            ir_operand_free(&instr->aux.io_args[i]);
        }
        free(instr->aux.io_args);
        instr->aux.io_args = NULL;
    }
    free(instr);
}

/*
 * Variable Record Lifecycle
 */
IRVar *ir_var_create(const char *name, int var_id, SemType type, int is_global, int is_param, int is_array, int array_size, int scope_level) {
    IRVar *var = (IRVar *)malloc(sizeof(IRVar));
    if (!var) {
        fprintf(stderr, "Fatal error: Out of memory allocating IRVar\n");
        exit(1);
    }
    var->name = ir_copy_string(name);
    var->var_id = var_id;
    var->type = type;
    var->is_global = is_global;
    var->is_param = is_param;
    var->is_array = is_array;
    var->array_size = array_size;
    var->scope_level = scope_level;
    return var;
}

void ir_var_free(IRVar *var) {
    if (!var) return;
    if (var->name) {
        free(var->name);
        var->name = NULL;
    }
    free(var);
}

/*
 * Function Lifecycle
 */
IRFunction *ir_function_create(const char *name, SemType return_type) {
    IRFunction *func = (IRFunction *)malloc(sizeof(IRFunction));
    if (!func) {
        fprintf(stderr, "Fatal error: Out of memory allocating IRFunction\n");
        exit(1);
    }
    func->name = ir_copy_string(name);
    func->return_type = return_type;

    func->param_capacity = 4;
    func->param_count = 0;
    func->params = (IRVar **)malloc(sizeof(IRVar *) * func->param_capacity);

    func->local_capacity = 8;
    func->local_count = 0;
    func->locals = (IRVar **)malloc(sizeof(IRVar *) * func->local_capacity);

    func->instruction_capacity = 16;
    func->instruction_count = 0;
    func->instructions = (IRInstruction **)malloc(sizeof(IRInstruction *) * func->instruction_capacity);

    func->temp_count = 0;
    return func;
}

void ir_function_add_param(IRFunction *func, IRVar *param) {
    if (!func || !param) return;
    if (func->param_count >= func->param_capacity) {
        func->param_capacity *= 2;
        func->params = (IRVar **)realloc(func->params, sizeof(IRVar *) * func->param_capacity);
        if (!func->params) {
            fprintf(stderr, "Fatal error: Out of memory reallocating function params\n");
            exit(1);
        }
    }
    func->params[func->param_count++] = param;
}

void ir_function_add_local(IRFunction *func, IRVar *local) {
    if (!func || !local) return;
    if (func->local_count >= func->local_capacity) {
        func->local_capacity *= 2;
        func->locals = (IRVar **)realloc(func->locals, sizeof(IRVar *) * func->local_capacity);
        if (!func->locals) {
            fprintf(stderr, "Fatal error: Out of memory reallocating function locals\n");
            exit(1);
        }
    }
    func->locals[func->local_count++] = local;
}

void ir_function_emit(IRFunction *func, IRInstruction *instr) {
    if (!func || !instr) return;
    if (func->instruction_count >= func->instruction_capacity) {
        func->instruction_capacity *= 2;
        func->instructions = (IRInstruction **)realloc(func->instructions,
            sizeof(IRInstruction *) * func->instruction_capacity);
        if (!func->instructions) {
            fprintf(stderr, "Fatal error: Out of memory reallocating function instructions\n");
            exit(1);
        }
    }
    func->instructions[func->instruction_count++] = instr;
}

void ir_function_free(IRFunction *func) {
    if (!func) return;
    if (func->name) {
        free(func->name);
        func->name = NULL;
    }
    for (int i = 0; i < func->param_count; i++) {
        ir_var_free(func->params[i]);
    }
    free(func->params);

    for (int i = 0; i < func->local_count; i++) {
        ir_var_free(func->locals[i]);
    }
    free(func->locals);

    for (int i = 0; i < func->instruction_count; i++) {
        ir_instruction_free(func->instructions[i]);
    }
    free(func->instructions);

    free(func);
}

/*
 * Program Lifecycle
 */
IRProgram *ir_program_create(void) {
    IRProgram *prog = (IRProgram *)malloc(sizeof(IRProgram));
    if (!prog) {
        fprintf(stderr, "Fatal error: Out of memory allocating IRProgram\n");
        exit(1);
    }
    prog->global_capacity = 8;
    prog->global_count = 0;
    prog->globals = (IRVar **)malloc(sizeof(IRVar *) * prog->global_capacity);

    prog->function_capacity = 8;
    prog->function_count = 0;
    prog->functions = (IRFunction **)malloc(sizeof(IRFunction *) * prog->function_capacity);

    prog->string_capacity = 8;
    prog->string_count = 0;
    prog->strings = (IRStringConstant **)malloc(sizeof(IRStringConstant *) * prog->string_capacity);

    return prog;
}

void ir_program_add_global(IRProgram *prog, IRVar *global_var) {
    if (!prog || !global_var) return;
    if (prog->global_count >= prog->global_capacity) {
        prog->global_capacity *= 2;
        prog->globals = (IRVar **)realloc(prog->globals, sizeof(IRVar *) * prog->global_capacity);
        if (!prog->globals) {
            fprintf(stderr, "Fatal error: Out of memory reallocating program globals\n");
            exit(1);
        }
    }
    prog->globals[prog->global_count++] = global_var;
}

void ir_program_add_function(IRProgram *prog, IRFunction *func) {
    if (!prog || !func) return;
    if (prog->function_count >= prog->function_capacity) {
        prog->function_capacity *= 2;
        prog->functions = (IRFunction **)realloc(prog->functions, sizeof(IRFunction *) * prog->function_capacity);
        if (!prog->functions) {
            fprintf(stderr, "Fatal error: Out of memory reallocating program functions\n");
            exit(1);
        }
    }
    prog->functions[prog->function_count++] = func;
}

int ir_program_add_string(IRProgram *prog, const char *str) {
    if (!prog || !str) return -1;
    /* Check if already present */
    for (int i = 0; i < prog->string_count; i++) {
        if (strcmp(prog->strings[i]->value, str) == 0) {
            return prog->strings[i]->id;
        }
    }
    if (prog->string_count >= prog->string_capacity) {
        prog->string_capacity *= 2;
        prog->strings = (IRStringConstant **)realloc(prog->strings,
            sizeof(IRStringConstant *) * prog->string_capacity);
        if (!prog->strings) {
            fprintf(stderr, "Fatal error: Out of memory reallocating string pool\n");
            exit(1);
        }
    }
    IRStringConstant *sc = (IRStringConstant *)malloc(sizeof(IRStringConstant));
    if (!sc) {
        fprintf(stderr, "Fatal error: Out of memory allocating IRStringConstant\n");
        exit(1);
    }
    sc->id = prog->string_count;
    sc->value = ir_copy_string(str);
    prog->strings[prog->string_count++] = sc;
    return sc->id;
}

const char *ir_program_get_string(const IRProgram *prog, int str_id) {
    if (!prog || str_id < 0 || str_id >= prog->string_count) return "";
    return prog->strings[str_id]->value;
}

void ir_program_free(IRProgram *prog) {
    if (!prog) return;
    for (int i = 0; i < prog->global_count; i++) {
        ir_var_free(prog->globals[i]);
    }
    free(prog->globals);

    for (int i = 0; i < prog->function_count; i++) {
        ir_function_free(prog->functions[i]);
    }
    free(prog->functions);

    for (int i = 0; i < prog->string_count; i++) {
        if (prog->strings[i]->value) {
            free(prog->strings[i]->value);
        }
        free(prog->strings[i]);
    }
    free(prog->strings);

    free(prog);
}

/*
 * Opcode Names
 */
const char *ir_opcode_name(IROpcode opcode) {
    switch (opcode) {
        case IR_NOP:          return "NOP";
        case IR_LABEL:        return "LABEL";
        case IR_MOVE:         return "MOVE";
        case IR_ADD:          return "ADD";
        case IR_SUB:          return "SUB";
        case IR_MUL:          return "MUL";
        case IR_DIV:          return "DIV";
        case IR_MOD:          return "MOD";
        case IR_NEG:          return "NEG";
        case IR_POS:          return "POS";
        case IR_NOT:          return "NOT";
        case IR_LT:           return "LT";
        case IR_LE:           return "LE";
        case IR_GT:           return "GT";
        case IR_GE:           return "GE";
        case IR_EQ:           return "EQ";
        case IR_NE:           return "NE";
        case IR_JUMP:         return "JUMP";
        case IR_BRANCH_TRUE:  return "BRANCH_TRUE";
        case IR_BRANCH_FALSE: return "BRANCH_FALSE";
        case IR_ARRAY_LOAD:   return "ARRAY_LOAD";
        case IR_ARRAY_STORE:  return "ARRAY_STORE";
        case IR_CAST:         return "CAST";
        case IR_PARAM:        return "PARAM";
        case IR_CALL:         return "CALL";
        case IR_RETURN:       return "RETURN";
        case IR_PRINTF:       return "PRINTF";
        case IR_SCANF:        return "SCANF";
        case IR_DECL:         return "DECL";
        case IR_DECL_ARRAY:   return "DECL_ARRAY";
        default:              return "UNKNOWN";
    }
}

/*
 * Checks if a variable name is shadowed in the given function.
 */
static int is_var_shadowed(const IRFunction *func, const char *name, int var_id) {
    if (!func || !name) return 0;
    int count = 0;
    for (int i = 0; i < func->local_count; i++) {
        if (strcmp(func->locals[i]->name, name) == 0) {
            count++;
        }
    }
    for (int i = 0; i < func->param_count; i++) {
        if (strcmp(func->params[i]->name, name) == 0) {
            count++;
        }
    }
    (void)var_id;
    return count > 1;
}

void ir_operand_print(const IROperand *op, const IRFunction *enclosing_func, char *buf, size_t buf_size) {
    if (!op || buf_size == 0) return;
    buf[0] = '\0';

    switch (op->kind) {
        case IR_OPERAND_NONE:
            break;
        case IR_OPERAND_TEMP:
            snprintf(buf, buf_size, "t%d", op->temp_id);
            break;
        case IR_OPERAND_LABEL:
            snprintf(buf, buf_size, "L%d", op->label_id);
            break;
        case IR_OPERAND_CONST_INT:
            snprintf(buf, buf_size, "%d", op->int_val);
            break;
        case IR_OPERAND_CONST_FLOAT: {
            char temp[64];
            snprintf(temp, sizeof(temp), "%g", op->float_val);
            /* Ensure decimal point for floats */
            if (!strchr(temp, '.') && !strchr(temp, 'e') && !strchr(temp, 'E')) {
                snprintf(buf, buf_size, "%s.0", temp);
            } else {
                snprintf(buf, buf_size, "%s", temp);
            }
            break;
        }
        case IR_OPERAND_CONST_CHAR:
            if (op->char_val == '\n') snprintf(buf, buf_size, "'\\n'");
            else if (op->char_val == '\t') snprintf(buf, buf_size, "'\\t'");
            else if (op->char_val == '\0') snprintf(buf, buf_size, "'\\0'");
            else if (op->char_val == '\'') snprintf(buf, buf_size, "'\\''");
            else if (op->char_val == '\\') snprintf(buf, buf_size, "'\\\\'");
            else snprintf(buf, buf_size, "'%c'", op->char_val);
            break;
        case IR_OPERAND_STRING:
            snprintf(buf, buf_size, "str_%d", op->str_id);
            break;
        case IR_OPERAND_FUNCTION:
            snprintf(buf, buf_size, "%s", op->func.name ? op->func.name : "");
            break;
        case IR_OPERAND_GLOBAL:
            snprintf(buf, buf_size, "%s", op->var.name ? op->var.name : "");
            break;
        case IR_OPERAND_PARAM:
            if (is_var_shadowed(enclosing_func, op->var.name, op->var.var_id)) {
                snprintf(buf, buf_size, "%s_%d", op->var.name, op->var.var_id);
            } else {
                snprintf(buf, buf_size, "%s", op->var.name ? op->var.name : "");
            }
            break;
        case IR_OPERAND_LOCAL:
            if (is_var_shadowed(enclosing_func, op->var.name, op->var.var_id)) {
                snprintf(buf, buf_size, "%s_%d", op->var.name, op->var.var_id);
            } else {
                snprintf(buf, buf_size, "%s", op->var.name ? op->var.name : "");
            }
            break;
    }
}

/*
 * Prints a string literal escaping special characters.
 */
static void print_escaped_string(FILE *out, const char *str) {
    if (!str) {
        fprintf(out, "\"\"");
        return;
    }
    fputc('"', out);
    for (int i = 0; str[i] != '\0'; i++) {
        if (str[i] == '\n') fputs("\\n", out);
        else if (str[i] == '\t') fputs("\\t", out);
        else if (str[i] == '\"') fputs("\\\"", out);
        else if (str[i] == '\\') fputs("\\\\", out);
        else fputc(str[i], out);
    }
    fputc('"', out);
}

void ir_instruction_print(const IRInstruction *instr, const IRFunction *enclosing_func, FILE *out) {
    if (!instr || !out) return;

    char dst_buf[128], src1_buf[128], src2_buf[128];
    ir_operand_print(&instr->dst, enclosing_func, dst_buf, sizeof(dst_buf));
    ir_operand_print(&instr->src1, enclosing_func, src1_buf, sizeof(src1_buf));
    ir_operand_print(&instr->src2, enclosing_func, src2_buf, sizeof(src2_buf));

    switch (instr->opcode) {
        case IR_NOP:
            fprintf(out, "    NOP\n");
            break;
        case IR_LABEL:
            fprintf(out, "L%d:\n", instr->dst.label_id);
            break;
        case IR_MOVE:
            fprintf(out, "    %s = %s\n", dst_buf, src1_buf);
            break;
        case IR_ADD:
            fprintf(out, "    %s = %s + %s\n", dst_buf, src1_buf, src2_buf);
            break;
        case IR_SUB:
            fprintf(out, "    %s = %s - %s\n", dst_buf, src1_buf, src2_buf);
            break;
        case IR_MUL:
            fprintf(out, "    %s = %s * %s\n", dst_buf, src1_buf, src2_buf);
            break;
        case IR_DIV:
            fprintf(out, "    %s = %s / %s\n", dst_buf, src1_buf, src2_buf);
            break;
        case IR_MOD:
            fprintf(out, "    %s = %s %% %s\n", dst_buf, src1_buf, src2_buf);
            break;
        case IR_NEG:
            fprintf(out, "    %s = -%s\n", dst_buf, src1_buf);
            break;
        case IR_POS:
            fprintf(out, "    %s = +%s\n", dst_buf, src1_buf);
            break;
        case IR_NOT:
            fprintf(out, "    %s = !%s\n", dst_buf, src1_buf);
            break;
        case IR_LT:
            fprintf(out, "    %s = %s < %s\n", dst_buf, src1_buf, src2_buf);
            break;
        case IR_LE:
            fprintf(out, "    %s = %s <= %s\n", dst_buf, src1_buf, src2_buf);
            break;
        case IR_GT:
            fprintf(out, "    %s = %s > %s\n", dst_buf, src1_buf, src2_buf);
            break;
        case IR_GE:
            fprintf(out, "    %s = %s >= %s\n", dst_buf, src1_buf, src2_buf);
            break;
        case IR_EQ:
            fprintf(out, "    %s = %s == %s\n", dst_buf, src1_buf, src2_buf);
            break;
        case IR_NE:
            fprintf(out, "    %s = %s != %s\n", dst_buf, src1_buf, src2_buf);
            break;
        case IR_JUMP:
            fprintf(out, "    goto %s\n", src1_buf);
            break;
        case IR_BRANCH_TRUE:
            fprintf(out, "    if %s goto %s\n", src1_buf, src2_buf);
            break;
        case IR_BRANCH_FALSE:
            fprintf(out, "    if false %s goto %s\n", src1_buf, src2_buf);
            break;
        case IR_ARRAY_LOAD:
            fprintf(out, "    %s = %s[%s]\n", dst_buf, src1_buf, src2_buf);
            break;
        case IR_ARRAY_STORE:
            fprintf(out, "    %s[%s] = %s\n", dst_buf, src1_buf, src2_buf);
            break;
        case IR_CAST:
            fprintf(out, "    %s = (%s)%s\n", dst_buf, sem_type_name(instr->dst.type), src1_buf);
            break;
        case IR_PARAM:
            fprintf(out, "    PARAM %s\n", src1_buf);
            break;
        case IR_CALL:
            if (instr->dst.kind != IR_OPERAND_NONE) {
                fprintf(out, "    %s = CALL %s, %d\n", dst_buf, src1_buf, instr->aux.call_arg_count);
            } else {
                fprintf(out, "    CALL %s, %d\n", src1_buf, instr->aux.call_arg_count);
            }
            break;
        case IR_RETURN:
            if (instr->src1.kind != IR_OPERAND_NONE) {
                fprintf(out, "    RETURN %s\n", src1_buf);
            } else {
                fprintf(out, "    RETURN\n");
            }
            break;
        case IR_PRINTF:
            fprintf(out, "    PRINTF ");
            print_escaped_string(out, instr->aux.format_str);
            for (int i = 0; i < instr->aux.io_arg_count; i++) {
                char arg_buf[128];
                ir_operand_print(&instr->aux.io_args[i], enclosing_func, arg_buf, sizeof(arg_buf));
                fprintf(out, ", %s", arg_buf);
            }
            fprintf(out, "\n");
            break;
        case IR_SCANF:
            fprintf(out, "    SCANF ");
            print_escaped_string(out, instr->aux.format_str);
            for (int i = 0; i < instr->aux.io_arg_count; i++) {
                char arg_buf[128];
                ir_operand_print(&instr->aux.io_args[i], enclosing_func, arg_buf, sizeof(arg_buf));
                fprintf(out, ", %s", arg_buf);
            }
            fprintf(out, "\n");
            break;
        case IR_DECL:
            fprintf(out, "    DECL %s\n", dst_buf);
            break;
        case IR_DECL_ARRAY:
            fprintf(out, "    DECL_ARRAY %s, %d\n", dst_buf, instr->src1.int_val);
            break;
    }
}

void ir_function_print(const IRFunction *func, FILE *out) {
    if (!func || !out) return;
    fprintf(out, "FUNCTION %s:\n", func->name);
    for (int p = 0; p < func->param_count; p++) {
        fprintf(out, "    PARAM %s\n", func->params[p]->name);
    }
    for (int i = 0; i < func->instruction_count; i++) {
        ir_instruction_print(func->instructions[i], func, out);
    }
    fprintf(out, "\n");
}

void ir_program_print(const IRProgram *prog, FILE *out) {
    if (!prog || !out) return;

    if (prog->global_count > 0) {
        fprintf(out, "GLOBALS:\n");
        for (int i = 0; i < prog->global_count; i++) {
            IRVar *g = prog->globals[i];
            if (g->is_array) {
                fprintf(out, "    %s %s[%d]\n", sem_type_name(g->type), g->name, g->array_size);
            } else {
                fprintf(out, "    %s %s\n", sem_type_name(g->type), g->name);
            }
        }
        fprintf(out, "\n");
    }

    for (int i = 0; i < prog->function_count; i++) {
        ir_function_print(prog->functions[i], out);
    }
}

void ir_print(const IRProgram *program) {
    ir_program_print(program, stdout);
}
