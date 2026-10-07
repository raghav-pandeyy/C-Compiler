# Interpreter & Execution Engine Design Specification (Phase 3.2)

## 1. Overview and Objectives

Phase 3.2 delivers the **Runtime Interpreter and Execution Engine** for the C compiler project. The execution engine consumes the Three-Address Code (TAC) Intermediate Representation produced in Phase 3.1 and directly executes the instructions in a safe, memory-bounded, portable runtime environment.

### Core Architectural Principles:
1. **Direct IR Interpretation**: Executes the existing 30-opcode TAC instruction set without altering or mutating the IR.
2. **Tagged Value Representation (`RuntimeValue`)**: Strongly-typed runtime values matching `SemType` (`int`, `float`, `char`, `bool`, `void`, `string`).
3. **Structured Call Frames (`CallFrame`)**: Function execution environments with dedicated local variable slots, temporary registers, argument passing queues, and stack depth protection (1024 frames).
4. **Disambiguated Storage via `var_id`**: Storage slots keyed on stable unique variable identifiers (`var_id`) to provide robust variable shadowing isolation across nested lexical scopes.
5. **Array Safety & Bounds Checking**: Runtime array representations (`RuntimeArray`) with explicit upper and lower index validation preventing memory corruption.
6. **Graceful Error Diagnostics**: Zero-division, zero-modulus, out-of-bounds, and call stack overflows generate structured `RuntimeError` records with precise source line/column mappings without crashing the host process.
7. **Stream Redirection & Testability**: Execution engine supports configurable standard I/O streams (`in_stream`, `out_stream`, `err_stream`) allowing headless unit testing and string capture.

---

## 2. Runtime Value System

The runtime represents all evaluated expressions, intermediate temporaries, and variable contents using a tagged `RuntimeValue` structure:

```c
typedef enum {
    VAL_VOID,
    VAL_INT,
    VAL_FLOAT,
    VAL_CHAR,
    VAL_BOOL,
    VAL_STRING,
    VAL_ERROR
} ValueKind;

typedef struct {
    ValueKind kind;
    union {
        int int_val;
        double float_val;
        char char_val;
        int bool_val;         /* 0 or 1 */
        const char *str_val;  /* Reference to string pool */
    };
} RuntimeValue;
```

### Conversion & Arithmetic Coercion Helpers:
- `rt_val_to_int(RuntimeValue v)`: Converts scalar kinds to `int` via standard truncation.
- `rt_val_to_float(RuntimeValue v)`: Promotes `int`, `char`, or `bool` to double-precision `float`.
- `rt_val_to_char(RuntimeValue v)`: Truncates integer/float values to `char`.
- `rt_val_to_bool(RuntimeValue v)`: Evaluates truthiness (`non-zero` / `non-empty`).
- `rt_val_equal(RuntimeValue a, RuntimeValue b)`: Type-aware equality check with float promotion.

---

## 3. Storage and Memory Model

### 3.1 Variable Slots (`VariableSlot`)
Variable storage is maintained inside dynamic slot arrays:
```c
typedef struct {
    int var_id;
    char *name;
    SemType type;
    int is_array;
    RuntimeValue val;
    RuntimeArray *arr;
} VariableSlot;
```
- **Disambiguation**: Slot lookup matches against `var_id` when `var_id > 0`. This guarantees that an inner variable `int x` (`var_id = 3`) never collides with an outer variable `int x` (`var_id = 1`) in the same activation frame.
- **Initialization**: Declared scalar variables are default-initialized according to their type (`0`, `0.0`, `'\0'`).

### 3.2 Runtime Arrays (`RuntimeArray`)
Arrays are managed as bounded heap allocations attached to variable slots:
```c
typedef struct {
    SemType element_type;
    int size;
    RuntimeValue *elements;
} RuntimeArray;
```
- **Bounds Checking**: Every `IR_ARRAY_LOAD` and `IR_ARRAY_STORE` checks `index >= 0 && index < arr->size`. Violations produce `RUNTIME_ERR_ARRAY_OUT_OF_BOUNDS`.

### 3.3 Call Stack & Frames (`CallFrame`)
Every function activation instantiates a `CallFrame`:
```c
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
```
- **Temporaries**: Virtual registers (`t0, t1, ...`) are stored in contiguous `temps[]` indexed directly by `temp_id` in $O(1)$ time.
- **Parameter Queue**: `IR_PARAM` pushes arguments to `pending_args[]`. `IR_CALL` binds them to the callee's parameters in left-to-right order.
- **Recursion Guard**: Call depth is tracked globally up to `MAX_CALL_DEPTH = 1024`, raising `RUNTIME_ERR_STACK_OVERFLOW` on infinite recursion.

---

## 4. Control Flow and Label Resolution

To avoid linear instruction scanning during branch and jump operations, the interpreter builds a precomputed `LabelMap` for each function during initialization:

```c
typedef struct {
    int label_id;
    int instruction_index;
} LabelMapEntry;
```

- When `IR_JUMP`, `IR_BRANCH_TRUE`, or `IR_BRANCH_FALSE` executes, the target `label_id` is resolved in $O(1)$ or small bounded time.
- Short-circuit logical operators (`&&`, `||`) lower to conditional branches in TAC, allowing the interpreter to execute them naturally without evaluating unreached branches.

---

## 5. Instruction Dispatch Summary

| Opcode | Runtime Behavior |
| :--- | :--- |
| `IR_NOP` / `IR_LABEL` | No-op. |
| `IR_MOVE` | Evaluates `src1` and stores in `dst` (local, temp, or global). |
| `IR_ADD` / `IR_SUB` / `IR_MUL` | Arithmetic evaluation with automatic `float` promotion if either operand is `VAL_FLOAT`. |
| `IR_DIV` | Arithmetic division; checks for integer zero (`i2 == 0`) and float zero (`d2 == 0.0`), reporting `RUNTIME_ERR_DIVISION_BY_ZERO`. |
| `IR_MOD` | Modulus on integer operands; checks `i2 == 0`, reporting `RUNTIME_ERR_MODULUS_BY_ZERO`. |
| `IR_NEG` / `IR_POS` | Unary negation / positive pass-through. |
| `IR_NOT` | Logical inversion (`!truthy`). |
| `IR_LT` .. `IR_NE` | Relational and equality comparisons producing `VAL_BOOL` (`0` or `1`). |
| `IR_JUMP` | Sets `frame->pc = label_target`. |
| `IR_BRANCH_TRUE` | Tests truthiness of `src1`; jumps to `label_target` if non-zero. |
| `IR_BRANCH_FALSE` | Tests truthiness of `src1`; jumps to `label_target` if zero. |
| `IR_ARRAY_LOAD` | Verifies index bounds; reads `arr->elements[idx]` into temporary `dst`. |
| `IR_ARRAY_STORE` | Verifies index bounds; writes value `src2` into `arr->elements[idx]`. |
| `IR_CAST` | Explicitly converts operand to destination's `SemType`. |
| `IR_PARAM` | Evaluates argument and appends to caller's `pending_args`. |
| `IR_CALL` | Allocates callee frame, binds arguments, executes until `IR_RETURN`, returns value to `dst`. |
| `IR_RETURN` | Evaluates return operand, sets `frame->return_value`, flags `has_returned = 1`. |
| `IR_PRINTF` | Formats and outputs scalar values (`%d`, `%f`, `%c`, `%s`) to `out_stream`. |
| `IR_SCANF` | Reads from `in_stream` and directly writes scanned value into destination variable slot. |

---

## 6. Execution Lifecycle & Pipeline Integration

The full compiler CLI driver (`compiler.exe`) supports two operating modes:

1. **IR Inspection Mode (`--ir`)**:
   `Source` $\rightarrow$ `Lexer` $\rightarrow$ `Parser` $\rightarrow$ `Semantic Analysis` $\rightarrow$ `IR Generation` $\rightarrow$ Dumps Three-Address Code to `stdout`.
2. **Normal Execution Mode**:
   `Source` $\rightarrow$ `Lexer` $\rightarrow$ `Parser` $\rightarrow$ `Semantic Analysis` $\rightarrow$ `IR Generation` $\rightarrow$ `Interpreter Engine` $\rightarrow$ Program Output.

### Initialization Sequence:
1. Load global declarations from `IRProgram`.
2. Execute synthetic `__global_init` function if present to evaluate top-level initializers.
3. Locate `main()` function entry point (raising `RUNTIME_ERR_NO_MAIN` if absent).
4. Execute `main()`, returning its exit code to the host environment.
5. Deallocate all call frames, heap arrays, variable slots, and interpreter state.

---

## 7. Verification and Test Matrix

The interpreter engine is validated by a dedicated 40-test suite (`tests/interpreter/test_interpreter.c`):
- **Basic Scalars & Literals**: Tests 01–04
- **Arithmetic & Precedence**: Tests 05–07
- **Comparisons & Logical Operations**: Tests 08–10
- **Short-Circuit Evaluation**: Tests 11–12
- **Conditional Branching**: Tests 13–15
- **Loops & Control Transfers**: Tests 16–21 (`while`, `do-while`, `for`, `break`, `continue`, nested loops)
- **Increment & Decrement**: Tests 22–23 (prefix and postfix)
- **Arrays & Indexing**: Tests 24–25
- **Runtime Error Trapping**: Tests 26–29 (division by zero, modulus by zero, array negative index, array overflow)
- **Functions & Recursion**: Tests 30–34 (parameter binding, call nesting, factorial recursion, Fibonacci recursion)
- **Global Variables & Scope Shadowing**: Tests 35–36
- **Type Conversions & Explicit Casts**: Test 37
- **I/O Formats (`printf` & `scanf`)**: Tests 38–39
- **End-to-End Conformance (`examples/test.c`)**: Test 40 (validates `total = 100` output)
