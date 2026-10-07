# Native Code Generation Backend Design Specification (Phase 3.3)

## 1. Overview and Objectives

Phase 3.3 delivers the **Native Code Generation Backend** for the C compiler project. The backend consumes the Three-Address Code (TAC) Intermediate Representation produced in Phase 3.1 and lowers it into native x86-64 assembly in Intel syntax (`.intel_syntax noprefix`), targeting the 64-bit Windows / MinGW-w64 environment.

```
+-----------------------------------------------------------------------------------------+
|                                    COMPILER PIPELINE                                    |
|                                                                                         |
|  Source (.c)                                                                            |
|      |                                                                                  |
|      v                                                                                  |
|  [Lexer] -> [Parser] -> [AST] -> [Semantic Analyzer] -> [IR Generator]                |
|                                                                |                        |
|                                                                v                        |
|                                                      Validated TAC / IR                 |
|                                                      (30 Opcode TAC Program)            |
|                                                       /              \                  |
|                                                      /                \                 |
|                                                     v                  v                |
|                                              [Interpreter]      [x86-64 Backend]        |
|                                              (Reference)       (Intel Syntax Assembly)  |
|                                                                        |                |
|                                                                        v                |
|                                                                  [MinGW-w64 GCC]        |
|                                                                (Assembler & Linker)     |
|                                                                        |                |
|                                                                        v                |
|                                                                  Native Binary (.exe)   |
|                                                                        |                |
|                                                                        v                |
|                                                                  Program Output         |
+-----------------------------------------------------------------------------------------+
```

### Core Architectural Principles:
1. **Direct IR Lowering**: Generates machine assembly exclusively from the validated TAC IR, without inspecting or depending on the front-end AST.
2. **Standard x86-64 ABI Compliance**: Fully conforms to the Microsoft x64 Calling Convention:
   - 32-byte caller shadow space allocated at the base of every outgoing stack frame.
   - 16-byte stack pointer alignment enforced across all `call` instructions.
   - Integer/pointer arguments in `rcx`, `rdx`, `r8`, `r9`; floating-point arguments in `xmm0`..`xmm3`.
   - Arguments beyond the 4th placed onto the stack above the shadow space (`[rsp + 32]`, `[rsp + 40]`, etc.).
   - Return values returned in `rax` (scalar/pointer) or `xmm0` (float).
3. **Disambiguated Storage Management**: Stack slots for local variables and parameters are keyed on stable variable identifiers (`var_id`), guaranteeing zero collision for shadowed variables in nested lexical scopes.
4. **Dynamic Temporary Allocation**: Function stack frames scan all instructions and I/O argument lists to ensure every virtual temporary register (`t0`, `t1`, ...) receives a dedicated 8-byte stack location.
5. **Toolchain Auto-Discovery**: Automatically discovers modern 64-bit MinGW GCC installations (`x86_64-w64-mingw32-gcc`) across environment variables, standard IDE install directories (e.g. CodeBlocks MinGW64), and system paths.
6. **Interpreter Coexistence**: The Phase 3.2 interpreter remains fully active and selectable (`--interp`), serving as an in-process reference engine and verification oracle.

---

## 2. Toolchain Discovery & Compilation Pipeline

### 2.1 Detection Hierarchy
The backend searches for a compatible 64-bit GCC compiler in the following order:
1. Explicit path in `BackendConfig.gcc_path` or environment variable `C_COMPILER_GCC`.
2. Standard 64-bit MinGW-w64 installations (e.g. `C:\Program Files\CodeBlocks\MinGW\bin\gcc.exe`).
3. Fallback `gcc` on the system `PATH`.

```c
const char *backend_get_toolchain_path(void);
```

### 2.2 Compilation and Execution Workflow
The backend exposes clean, modular interfaces in `include/backend.h`:
- `backend_emit_assembly(const IRProgram *program, FILE *out)`: Formats and emits x86-64 assembly in Intel syntax.
- `backend_emit_assembly_file(const IRProgram *program, const char *asm_filepath)`: Writes assembly to disk.
- `backend_compile_to_executable(const IRProgram *program, const char *exe_filepath, const BackendConfig *config)`: Emits assembly, invokes GCC via Windows `CreateProcessA`, and links the final `.exe`.
- `backend_run_executable(const char *exe_filepath, int *exit_code)`: Executes the native binary, capturing process exit code.
- `backend_run_executable_extended(...)`: Executes the native binary with support for headless standard input injection (`stdin`) and output capture (`stdout`) with automatic CRLF-to-LF newline normalization.

---

## 3. Memory Model & Stack Frame Architecture

### 3.1 Stack Frame Layout
Each function activation frame conforms to the Windows x64 ABI with a 16-byte aligned base pointer (`rbp`):

```
Higher Addresses
+--------------------------------------------------------+
| Caller's Stack Frame                                   |
| Stack Parameter 6+ (if > 4 arguments)                  | [rbp + 48]
| Stack Parameter 5  (if > 4 arguments)                  | [rbp + 40]
| Shadow Space for Arg 4 (r9 / xmm3 home)               | [rbp + 32]
| Shadow Space for Arg 3 (r8 / xmm2 home)               | [rbp + 24]
| Shadow Space for Arg 2 (rdx / xmm1 home)              | [rbp + 16]
| Shadow Space for Arg 1 (rcx / xmm0 home)              | [rbp + 8]  (before call)
| Return Address (pushed by CALL)                       | [rbp + 8]
+--------------------------------------------------------+
| Saved RBP (pushed in Prologue)                         | [rbp + 0]  <-- RBP
+--------------------------------------------------------+
| Local Variables & Arrays                              | [rbp - 8], [rbp - 16], ...
| Virtual Temporaries (t0, t1, ...)                      |
+--------------------------------------------------------+
| Outgoing Arguments (if > 4 params)                     | [rsp + 32], [rsp + 40]
| Windows x64 Shadow Space (32 bytes required for calls)| [rsp + 0 .. 31] <-- RSP
+--------------------------------------------------------+
Lower Addresses
```

### 3.2 Frame Sizing and Alignment
Stack sizes are computed dynamically per function:
$$\text{local\_space} = \sum \text{sizeof(local\_vars)} + \sum \text{sizeof(arrays)} + (\text{temp\_count} \times 8)$$
$$\text{outgoing\_space} = \max(32, \text{max\_outgoing\_args} \times 8)$$
$$\text{total\_frame\_size} = \text{align16}(\text{local\_space} + \text{outgoing\_space})$$

### 3.3 Prologue and Epilogue
- **Prologue**:
  ```assembly
  push rbp
  mov rbp, rsp
  sub rsp, <total_frame_size>
  ```
  Register parameters 0..3 are immediately spilled into their caller-provided shadow space at `[rbp + 16]`, `[rbp + 24]`, `[rbp + 32]`, `[rbp + 40]`. This allows all parameter accesses to use standard, uniform `[rbp + ...]` memory addresses.
- **Epilogue**:
  ```assembly
  mov rsp, rbp
  pop rbp
  ret
  ```

---

## 4. Intermediate Representation (TAC) Lowering

The backend provides complete coverage for all 30 TAC intermediate opcodes:

| Opcode | Description | x86-64 Machine Translation Strategy |
| :--- | :--- | :--- |
| `IR_NOP` | No operation | Ignored / zero emitted instructions |
| `IR_LABEL` | Label marker | `.<func>_L<id>:` emitted as local assembler symbol |
| `IR_JUMP` | Unconditional jump | `jmp .<func>_L<target>` |
| `IR_BRANCH_TRUE` | Conditional branch | `cmp eax, 0` $\rightarrow$ `jne .<func>_L<target>` |
| `IR_BRANCH_FALSE` | Conditional branch | `cmp eax, 0` $\rightarrow$ `je .<func>_L<target>` |
| `IR_MOVE` | Assignment | Load source into `eax` / `xmm0`, store into destination slot |
| `IR_DECL` | Variable declaration | Stack slot reserved in frame analysis |
| `IR_DECL_ARRAY` | Array declaration | Contiguous stack slot reserved (`array_size * elem_size`) |
| `IR_ADD` | Addition | `add eax, edx` (int) or `addss xmm0, xmm1` (float) |
| `IR_SUB` | Subtraction | `sub eax, edx` (int) or `subss xmm0, xmm1` (float) |
| `IR_MUL` | Multiplication | `imul eax, edx` (int) or `mulss xmm0, xmm1` (float) |
| `IR_DIV` | Division | `cdq; idiv edx` (int) or `divss xmm0, xmm1` (float) |
| `IR_MOD` | Modulus | `cdq; idiv edx; mov eax, edx` (int) |
| `IR_NEG` | Unary negation | `neg eax` (int) or `xorps` with sign bit mask (float) |
| `IR_POS` | Unary positive | Identity move into destination |
| `IR_NOT` | Logical NOT | `cmp eax, 0; sete al; movzx eax, al` |
| `IR_LT` | Less than | `cmp eax, edx; setl al; movzx eax, al` / `comiss` + `setb` |
| `IR_LE` | Less equal | `cmp eax, edx; setle al; movzx eax, al` / `comiss` + `setbe` |
| `IR_GT` | Greater than | `cmp eax, edx; setg al; movzx eax, al` / `comiss` + `seta` |
| `IR_GE` | Greater equal | `cmp eax, edx; setge al; movzx eax, al` / `comiss` + `setae` |
| `IR_EQ` | Equal | `cmp eax, edx; sete al; movzx eax, al` / `comiss` + `sete` |
| `IR_NE` | Not equal | `cmp eax, edx; setne al; movzx eax, al` / `comiss` + `setne` |
| `IR_ARRAY_LOAD` | Array read | `lea rcx, [rbp - base]; movsxd rax, idx; mov eax, [rcx + rax*scale]` |
| `IR_ARRAY_STORE` | Array write | `lea rcx, [rbp - base]; movsxd rax, idx; mov [rcx + rax*scale], edx` |
| `IR_CAST` | Type conversion | `cvtsi2ss` (int $\rightarrow$ float), `cvttss2si` (float $\rightarrow$ int) |
| `IR_PARAM` | Call parameter | Buffered in call context, dispatched into `rcx`/`rdx`/`r8`/`r9`/stack |
| `IR_CALL` | Function call | `call <target>`, return value read from `eax` or `xmm0` |
| `IR_RETURN` | Return statement | Return value loaded into `eax` or `xmm0`, jumps to `.<func>_epilogue` |
| `IR_PRINTF` | Printf call | Format string address loaded into `rcx`, arguments placed into registers/stack, floats promoted via `cvtss2sd` with shadow integer register mirroring, `call printf` |
| `IR_SCANF` | Scanf call | Format string in `rcx`, destination slot memory addresses computed via `lea` into `rdx`/`r8`/`r9`/stack, `call scanf` |

---

## 5. Global Variables, Constant Pools, and Initialization

### 5.1 String Literals
String literals are emitted into `.section .rdata,"dr"` as exact, safe byte arrays to avoid any compiler/assembler quote-escaping ambiguities:
```assembly
    .section .rdata,"dr"
.LC_str_0:
    .byte 116, 111, 116, 97, 108, 32, 61, 32, 37, 100, 10, 0
```

### 5.2 Floating-Point Constant Pool
32-bit single precision IEEE 754 constants are emitted as bitwise `.long` declarations aligned to 4 bytes in `.rdata`:
```assembly
    .align 4
.LC_flt_0:
    .long 1069547520   /* 1.5f */
```

### 5.3 Global Variables & Synthetic `__global_init`
Global variables are allocated in `.data` using 8-byte aligned `.space` directives:
```assembly
    .data
    .globl total
    .align 8
total:
    .space 8
```
All global initializations emitted by the front end into the synthetic `__global_init` function are executed deterministically by inserting `call __global_init` at the beginning of `main()` before user code runs.

---

## 6. CLI Driver Integration

The top-level compiler driver `src/main.c` provides full command-line control:

| Flag | Description |
| :--- | :--- |
| `(no flag)` | **Default Mode**: Full pipeline $\rightarrow$ Native assembly $\rightarrow$ GCC linking $\rightarrow$ Native execution |
| `--tokens` | Display token stream from lexical analysis |
| `--ir` | Display Three-Address Code (TAC) Intermediate Representation |
| `--asm` | Emit and display generated x86-64 assembly in Intel syntax |
| `--build` | Compile source into native `.exe` binary without executing |
| `--interp` | Execute program using Phase 3.2 in-process interpreter |

---

## 7. Verification and Quality Assurance

### 7.1 Backend Test Suite (`tests/backend/test_backend.c`)
The dedicated backend test suite executes 40 comprehensive tests covering all aspects of native compilation:
- **Core Primitives & Operations**: Minimal returns, negative returns, character returns, arithmetic precedence, modulo, unary operators, relational operators.
- **Control Flow**: If/else branching, while loops, for loops with break and continue, do-while loops, nested loops.
- **Functions & ABI**: Multi-argument functions (testing stack arguments > 4 parameters), recursion (Factorial, Fibonacci), multiple function interactions.
- **Data Structures**: Local arrays, global arrays, variable shadowing across nested blocks.
- **Types & Casts**: Floating-point operations, explicit casts between int and float.
- **I/O Functions**: `printf` with integer, char, string, and float arguments; `scanf` with single and multiple inputs.
- **Language Conformance**: Full end-to-end execution of `examples/test.c`.
- **Interpreter vs. Native Equivalence Matrices**: Battery of cross-verification tests running through both the interpreter and the native binary, verifying 100% exit code and output string identity.

### 7.2 Full Compiler Test Matrix
Across the entire compiler pipeline, all 15 test suites pass with 100% success:

| Phase | Test Suite | Executable / Target | Tests Passed | Pass Rate |
| :--- | :--- | :--- | :---: | :---: |
| Phase 2 | AST Unit Tests | `make test_ast` | 11 / 11 | 100.0% |
| Phase 2 | Expression Parser Tests | `make test_expressions` | 24 / 24 | 100.0% |
| Phase 2 | Statement Parser Tests | `make test_statements` | 18 / 18 | 100.0% |
| Phase 2 | Program Parser Tests | `make test_program` | 14 / 14 | 100.0% |
| Phase 2 | Symbol Table Tests | `make test_symbol_table` | 16 / 16 | 100.0% |
| Phase 2 | Scope Analysis Tests | `make test_scope_analysis` | 25 / 25 | 100.0% |
| Phase 2 | Type System Tests | `make test_type_system` | 25 / 25 | 100.0% |
| Phase 2 | Semantic Analyzer Tests | `make test_semantic_analyzer` | 29 / 29 | 100.0% |
| Phase 2 | Full Semantic Integration | `make test_full_semantic` | 31 / 31 | 100.0% |
| Phase 2 | I/O Semantic Checking | `make test_io_semantics` | 15 / 15 | 100.0% |
| Phase 2 | End-to-End Conformance | `make test_conformance` | 66 / 66 | 100.0% |
| Phase 3.1 | IR Data Structure Tests | `make test_ir` | 21 / 21 | 100.0% |
| Phase 3.1 | AST $\rightarrow$ IR Lowering Tests | `make test_ir_generation` | 54 / 54 | 100.0% |
| Phase 3.2 | Interpreter Execution Tests | `make test_interpreter` | 40 / 40 | 100.0% |
| Phase 3.3 | Native Code Generation Tests| `make test_backend` | 40 / 40 | 100.0% |
| **Total** | **All Compiler Suites** | | **429 / 429** | **100.0%** |
