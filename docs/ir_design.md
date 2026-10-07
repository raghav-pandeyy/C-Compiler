# Intermediate Representation (TAC) Design & Specification

## 1. Overview and Objectives

Phase 3.1 introduces a deterministic Three-Address Code (TAC) Intermediate Representation (IR) layer and an AST-to-TAC lowering engine. The IR layer serves as a clean bridge between the front-end (Lexer, Parser, AST, Semantic Analyzer) and future execution backends (Interpreter or target code generators).

### Design Principles:
1. **Explicit Linear Representation**: Simple, linear three-address instructions without complex SSA forms or premature optimizations.
2. **Deterministic Generation**: Monotonically increasing temporaries (`t0, t1, ...`) and labels (`L0, L1, ...`) that reset at every IR generation run.
3. **Lexical Variable Disambiguation**: Variables in nested scopes with identical names (shadowing) retain distinct internal storage IDs (`var_id`).
4. **First-Class Semantic Types**: Every operand and virtual temporary carries its validated `SemType` (`int`, `float`, `char`, `bool`, `void`).
5. **No General Pointers**: Arrays are addressed via direct indexed storage; `scanf` destinations reference scalar storage locations directly rather than introducing general-purpose pointer semantics.

---

## 2. IR Operands

The `IROperand` tagged structure represents all values, registers, and symbols within instructions.

```c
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
```

### Operand Fields:
- `kind`: `IROperandKind` enum.
- `type`: `SemType` (semantic type).
- `temp_id`: Virtual temporary integer (`0, 1, 2, ...`).
- `label_id`: Target jump label integer (`0, 1, 2, ...`).
- `int_val` / `float_val` / `char_val`: Constant literal values.
- `str_id`: Index into the module string literal table.
- `var`: Storage record containing `name` and stable unique `var_id`.
- `func`: Target function name.

---

## 3. Instruction Set Architecture (TAC)

Instructions are represented by `IRInstruction` containing an opcode, destination operand (`dst`), up to two source operands (`src1`, `src2`), auxiliary metadata (for formatted I/O and call arity), and source line/column coordinates.

| Category | Opcode | Format | Description |
| :--- | :--- | :--- | :--- |
| **Control** | `IR_NOP` | `NOP` | No operation |
| | `IR_LABEL` | `L<id>:` | Defines a jump target |
| | `IR_JUMP` | `goto L<id>` | Unconditional branch |
| | `IR_BRANCH_TRUE` | `if src1 goto L<id>` | Conditional branch if operand is true (non-zero) |
| | `IR_BRANCH_FALSE` | `if false src1 goto L<id>` | Conditional branch if operand is false (zero) |
| **Data Movement** | `IR_MOVE` | `dst = src1` | Scalar value assignment or copy |
| | `IR_DECL` | `DECL var` | Scalar variable allocation metadata |
| | `IR_DECL_ARRAY` | `DECL_ARRAY arr, size` | 1-D array allocation metadata |
| **Arithmetic** | `IR_ADD` | `dst = src1 + src2` | Addition (`+`) |
| | `IR_SUB` | `dst = src1 - src2` | Subtraction (`-`) |
| | `IR_MUL` | `dst = src1 * src2` | Multiplication (`*`) |
| | `IR_DIV` | `dst = src1 / src2` | Division (`/`) |
| | `IR_MOD` | `dst = src1 % src2` | Modulus (`%`, strictly integers) |
| | `IR_NEG` | `dst = -src1` | Unary negation (`-`) |
| | `IR_POS` | `dst = +src1` | Unary positive (`+`) |
| **Comparisons** | `IR_LT` | `dst = src1 < src2` | Less than (produces boolean temp) |
| | `IR_LE` | `dst = src1 <= src2` | Less than or equal |
| | `IR_GT` | `dst = src1 > src2` | Greater than |
| | `IR_GE` | `dst = src1 >= src2` | Greater than or equal |
| | `IR_EQ` | `dst = src1 == src2` | Equal |
| | `IR_NE` | `dst = src1 != src2` | Not equal |
| **Logical** | `IR_NOT` | `dst = !src1` | Logical NOT (inverts boolean temp) |
| **Array Access** | `IR_ARRAY_LOAD` | `dst = src1[src2]` | Indexed read from array `src1` at index `src2` |
| | `IR_ARRAY_STORE` | `src1[src2] = dst` | Indexed write to array `src1` at index `src2` |
| **Casting** | `IR_CAST` | `dst = (type)src1` | Explicit type conversion |
| **Functions** | `IR_PARAM` | `PARAM src1` | Push parameter for upcoming call |
| | `IR_CALL` | `dst = CALL fn, n` | Invoke function with `n` parameters |
| | `IR_RETURN` | `RETURN src1` | Return value from function |
| | `IR_RETURN` | `RETURN` | Void return from function |
| **Formatted I/O** | `IR_PRINTF` | `PRINTF fmt, args...` | Formatted console output |
| | `IR_SCANF` | `SCANF fmt, dests...` | Formatted console input into storage locations |

---

## 4. Lowering Rules

### 4.1 Short-Circuit Logical Operators
`&&` and `||` are never lowered into single arithmetic instructions. Short-circuit evaluation is guaranteed through branching:

#### `a && b`:
```
    if false a goto L_false
    if false b goto L_false
    res = 1
    goto L_end
L_false:
    res = 0
L_end:
```

#### `a || b`:
```
    if a goto L_true
    if b goto L_true
    res = 0
    goto L_end
L_true:
    res = 1
L_end:
```

### 4.2 Prefix and Postfix Operators
- **Prefix `++x`**:
  ```
  t0 = x + 1
  x = t0
  result is t0
  ```
- **Postfix `x++`**:
  ```
  t_old = x
  t_new = x + 1
  x = t_new
  result is t_old
  ```
Array elements `++a[i]` and `a[i]++` evaluate the index expression only once and load/store the updated element accordingly.

### 4.3 Control Flow Structures
- **If / Else**:
  Evaluates condition, branches true to `then_label`, jumps to `else_label` (or `end_label`).
- **While**:
  `L_cond:` evaluates condition, branches true to `L_body`, jumps to `L_end`. `L_body:` executes statements and jumps back to `L_cond`.
  - Continue target: `L_cond`
  - Break target: `L_end`
- **Do-While**:
  `L_body:` executes body statements, falls through to `L_cond:`. `L_cond:` evaluates condition, branches true to `L_body`.
  - Continue target: `L_cond` (evaluates condition before next iteration)
  - Break target: `L_end`
- **For**:
  Executes `init`. `L_cond:` evaluates condition, branches true to `L_body`, jumps to `L_end`. `L_body:` executes body, jumps to `L_update`. `L_update:` evaluates update expression and jumps to `L_cond`.
  - Continue target: `L_update`
  - Break target: `L_end`

### 4.4 Global Variables & `__global_init`
Global variables are stored at the `IRProgram` module level. To support deterministic initialization before `main()` executes:
- A synthetic `__global_init` function is emitted at the beginning of the program.
- All global variable initializer expressions are evaluated and stored into global variables inside `__global_init`.
- The function concludes with a trailing `RETURN`.

### 4.5 Formatted I/O (printf / scanf)
- `IR_PRINTF`: Stores the format string and an ordered list of argument operands. Format strings are also stored in the string literal table.
- `IR_SCANF`: Stores the format string and ordered scalar destination variable operands. No pointer types or raw memory addresses are created.

---

## 5. Memory Ownership and Lifecycle

- `IRProgram`:
  Owns all module-level global variables (`IRVar`), functions (`IRFunction`), and string table entries (`IRStringConstant`).
- `IRFunction`:
  Owns its parameter list (`params`), local variables (`locals`), and linear instruction stream (`instructions`).
- `IRInstruction`:
  Owns its operands, copied format strings, and dynamic argument arrays.
- Memory cleanup is centralized in `ir_program_free(IRProgram *prog)` and `ir_free(IRProgram *prog)` with zero leaks.

---

## 6. Example Generated TAC (`examples/test.c`)

### Source C Program:
```c
int sum(int a, int b) {
    return a + b;
}

int main() {
    int values[5];
    int i;
    int total = 0;

    for (i = 0; i < 5; i++) {
        values[i] = i * 10;
        total += values[i];
    }

    printf("total = %d\n", total);
    return 0;
}
```

### Generated Three-Address Code:
```
FUNCTION __global_init:
    RETURN

FUNCTION sum:
    PARAM a
    PARAM b
    t0 = a + b
    RETURN t0

FUNCTION main:
    DECL_ARRAY values, 5
    DECL i
    DECL total
    total = 0
    i = 0
L0:
    t1 = i < 5
    if t1 goto L1
    goto L3
L1:
    t2 = i * 10
    values[i] = t2
    t3 = values[i]
    t4 = total + t3
    total = t4
L2:
    t5 = i
    t6 = i + 1
    i = t6
    goto L0
L3:
    PRINTF "total = %d\n", total
    RETURN 0
```
