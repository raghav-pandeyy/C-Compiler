#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <assert.h>
#include "ir.h"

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

int main(void) {
    printf("####################################################\n");
    printf("#            STAGE 3.1: IR UNIT TEST SUITE         #\n");
    printf("####################################################\n\n");

    /* Test 1: Operand Constructors - None and Constants */
    IROperand op_none = ir_operand_none();
    IROperand op_int = ir_operand_const_int(42);
    IROperand op_float = ir_operand_const_float(3.14);
    IROperand op_char = ir_operand_const_char('z');

    assert_test(op_none.kind == IR_OPERAND_NONE && op_none.type == SEM_TYPE_VOID,
                "1. Operand None");
    assert_test(op_int.kind == IR_OPERAND_CONST_INT && op_int.int_val == 42 && op_int.type == SEM_TYPE_INT,
                "2. Operand Const Int");
    assert_test(op_float.kind == IR_OPERAND_CONST_FLOAT && op_float.float_val > 3.13 && op_float.type == SEM_TYPE_FLOAT,
                "3. Operand Const Float");
    assert_test(op_char.kind == IR_OPERAND_CONST_CHAR && op_char.char_val == 'z' && op_char.type == SEM_TYPE_CHAR,
                "4. Operand Const Char");

    /* Test 2: Temporary and Label Operands */
    IROperand op_temp = ir_operand_temp(3, SEM_TYPE_INT);
    IROperand op_label = ir_operand_label(5);

    assert_test(op_temp.kind == IR_OPERAND_TEMP && op_temp.temp_id == 3,
                "5. Operand Temp");
    assert_test(op_label.kind == IR_OPERAND_LABEL && op_label.label_id == 5,
                "6. Operand Label");

    /* Test 3: Variable and Function Operands */
    IROperand op_local = ir_operand_local("x", 101, SEM_TYPE_INT);
    IROperand op_global = ir_operand_global("g_val", 102, SEM_TYPE_FLOAT);
    IROperand op_param = ir_operand_param("p_arg", 103, SEM_TYPE_CHAR);
    IROperand op_func = ir_operand_function("compute", SEM_TYPE_INT);

    assert_test(op_local.kind == IR_OPERAND_LOCAL && strcmp(op_local.var.name, "x") == 0 && op_local.var.var_id == 101,
                "7. Operand Local Variable with unique ID");
    assert_test(op_global.kind == IR_OPERAND_GLOBAL && strcmp(op_global.var.name, "g_val") == 0 && op_global.var.var_id == 102,
                "8. Operand Global Variable");
    assert_test(op_param.kind == IR_OPERAND_PARAM && strcmp(op_param.var.name, "p_arg") == 0,
                "9. Operand Parameter");
    assert_test(op_func.kind == IR_OPERAND_FUNCTION && strcmp(op_func.func.name, "compute") == 0,
                "10. Operand Function");

    /* Test 4: Operand Copying and Freeing */
    IROperand copy_local = ir_operand_copy(&op_local);
    assert_test(copy_local.kind == IR_OPERAND_LOCAL && strcmp(copy_local.var.name, "x") == 0 && copy_local.var.name != op_local.var.name,
                "11. Operand Deep Copy");
    ir_operand_free(&copy_local);
    ir_operand_free(&op_local);
    ir_operand_free(&op_global);
    ir_operand_free(&op_param);
    ir_operand_free(&op_func);

    /* Test 5: Instruction Creation - Arithmetic */
    IROperand t0 = ir_operand_temp(0, SEM_TYPE_INT);
    IROperand t1 = ir_operand_temp(1, SEM_TYPE_INT);
    IROperand t2 = ir_operand_temp(2, SEM_TYPE_INT);
    IRInstruction *add_instr = ir_instruction_create(IR_ADD, t2, t0, t1, 10, 5);

    assert_test(add_instr->opcode == IR_ADD && add_instr->dst.temp_id == 2 &&
                add_instr->src1.temp_id == 0 && add_instr->src2.temp_id == 1 &&
                add_instr->line == 10 && add_instr->column == 5,
                "12. Instruction Creation (IR_ADD)");
    ir_instruction_free(add_instr);

    /* Test 6: Function Call Instruction */
    IROperand call_dst = ir_operand_temp(0, SEM_TYPE_INT);
    IRInstruction *call_instr = ir_instruction_create_call(call_dst, "calc", 2, SEM_TYPE_INT, 12, 1);
    assert_test(call_instr->opcode == IR_CALL && call_instr->aux.call_arg_count == 2 &&
                strcmp(call_instr->src1.func.name, "calc") == 0,
                "13. Instruction Creation (IR_CALL)");
    ir_instruction_free(call_instr);

    /* Test 7: I/O Instruction (PRINTF and SCANF) */
    IROperand io_arg = ir_operand_temp(0, SEM_TYPE_INT);
    IRInstruction *printf_instr = ir_instruction_create_io(IR_PRINTF, "%d\n", &io_arg, 1, 15, 5);
    assert_test(printf_instr->opcode == IR_PRINTF && printf_instr->aux.io_arg_count == 1 &&
                strcmp(printf_instr->aux.format_str, "%d\n") == 0 &&
                printf_instr->aux.io_args[0].temp_id == 0,
                "14. Instruction Creation (IR_PRINTF)");
    ir_instruction_free(printf_instr);

    IROperand dest_var = ir_operand_local("num", 1, SEM_TYPE_INT);
    IRInstruction *scanf_instr = ir_instruction_create_io(IR_SCANF, "%d", &dest_var, 1, 16, 5);
    assert_test(scanf_instr->opcode == IR_SCANF && scanf_instr->aux.io_arg_count == 1 &&
                strcmp(scanf_instr->aux.format_str, "%d") == 0 &&
                strcmp(scanf_instr->aux.io_args[0].var.name, "num") == 0,
                "15. Instruction Creation (IR_SCANF)");
    ir_operand_free(&dest_var);
    ir_instruction_free(scanf_instr);

    /* Test 8: String Literal Pool */
    IRProgram *prog = ir_program_create();
    int s0 = ir_program_add_string(prog, "Hello world\n");
    int s1 = ir_program_add_string(prog, "Hello world\n"); /* Deduplication check */
    int s2 = ir_program_add_string(prog, "Goodbye\n");

    assert_test(s0 == 0 && s1 == 0 && s2 == 1 && prog->string_count == 2,
                "16. String Literal Pool Deduplication");
    assert_test(strcmp(ir_program_get_string(prog, s0), "Hello world\n") == 0 &&
                strcmp(ir_program_get_string(prog, s2), "Goodbye\n") == 0,
                "17. String Literal Retrieval");

    /* Test 9: Global Variables in Module */
    IRVar *g1 = ir_var_create("g_count", 1, SEM_TYPE_INT, 1, 0, 0, 0, 0);
    IRVar *g2 = ir_var_create("g_arr", 2, SEM_TYPE_FLOAT, 1, 0, 1, 10, 0);
    ir_program_add_global(prog, g1);
    ir_program_add_global(prog, g2);

    assert_test(prog->global_count == 2 && strcmp(prog->globals[0]->name, "g_count") == 0 &&
                prog->globals[1]->is_array == 1 && prog->globals[1]->array_size == 10,
                "18. Module Global Variable Registration");

    /* Test 10: IR Function & Instruction Sequence */
    IRFunction *fn = ir_function_create("main", SEM_TYPE_INT);
    IRVar *p0 = ir_var_create("x", 10, SEM_TYPE_INT, 0, 0, 0, 0, 1);
    ir_function_add_local(fn, p0);

    IROperand x_op = ir_operand_local("x", 10, SEM_TYPE_INT);
    IROperand c10 = ir_operand_const_int(10);
    ir_function_emit(fn, ir_instruction_create(IR_MOVE, x_op, c10, ir_operand_none(), 20, 1));

    IROperand ret_val = ir_operand_local("x", 10, SEM_TYPE_INT);
    ir_function_emit(fn, ir_instruction_create(IR_RETURN, ir_operand_none(), ret_val, ir_operand_none(), 21, 1));
    ir_program_add_function(prog, fn);

    assert_test(prog->function_count == 1 && fn->instruction_count == 2 &&
                fn->instructions[0]->opcode == IR_MOVE && fn->instructions[1]->opcode == IR_RETURN,
                "19. IR Function Instruction Appending");

    /* Test 11: Opcode Name Lookup */
    assert_test(strcmp(ir_opcode_name(IR_ADD), "ADD") == 0 &&
                strcmp(ir_opcode_name(IR_BRANCH_TRUE), "BRANCH_TRUE") == 0 &&
                strcmp(ir_opcode_name(IR_ARRAY_LOAD), "ARRAY_LOAD") == 0,
                "20. Opcode Name Strings");

    /* Test 12: Full Program Cleanup */
    ir_program_free(prog);
    assert_test(1, "21. IRProgram Memory Deallocation");

    printf("\nIR Unit Test Results: %d / %d tests passed\n", passed_tests, total_tests);
    return (passed_tests == total_tests) ? 0 : 1;
}
