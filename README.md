# C-Compiler by Raghav Pandey 24BCE0290

A complete compiler for a defined subset of the C programming language, implemented from scratch in C. The compiler performs lexical analysis, recursive-descent parsing, Abstract Syntax Tree (AST) construction, scoped symbol-table and type-system analysis, semantic validation, Three-Address Code (TAC) Intermediate Representation generation, runtime interpretation, and native x86-64 code generation.

The compiler provides two independent execution backends that consume the same validated IR: an in-process **IR Interpreter** (reference execution engine) and an **x86-64 Native Backend** that emits Intel-syntax assembly and interfaces with the MinGW-w64 toolchain to produce standalone Windows executables (`.exe`).

---

## 1. Compiler Architecture

```
                       C Source (.c)
                             │
                             ▼
                      [ Lexical Analyzer ]
                             │  Token Stream
                             ▼
                     [ Syntax Parser ]
                             │  Abstract Syntax Tree (AST)
                             ▼
                 [ Symbol Table & Scopes ]
                             │  Scoped Symbol Hierarchy
                             ▼
                    [ Semantic Analyzer ]
                             │  Validated AST & Types
                             ▼
                   [ IR / TAC Generator ]
                             │
                             ▼
                Three-Address Code (TAC / IR)
                             │
             ┌───────────────┴───────────────┐
             ▼                               ▼
   [ Runtime Interpreter ]         [ x86-64 Native Backend ]
   (In-Process Execution)          (Intel Syntax Assembly)
             │                               │
             ▼                               ▼
       Program Output               [ MinGW-w64 GCC ]
                                    (Assembler & Linker)
                                             │
                                             ▼
                                    Native Executable (.exe)
                                             │
                                             ▼
                                       Program Output
```

Both backends consume the exact same Three-Address Code intermediate representation. The interpreter provides immediate in-memory evaluation and execution isolation, while the native backend compiles the IR to machine assembly conforming to the Microsoft x64 ABI calling convention.

---

## 2. Language Subset & Features

The compiler targets a defined subset of the C programming language:

### Supported Language Features
- **Data Types**: `int` (32-bit signed integer), `float` (single-precision IEEE 754), `char` (character), `void` (function return type).
- **Program Structure**: Global variable declarations, external functions, parameterless `int main()` entry point.
- **Functions & Recursion**: User-defined functions with typed parameters (`int`, `float`, `char`), mutual recursion, factorial, Fibonacci.
- **Variables & Arrays**: Scalar variable declarations with optional initializers, 1D arrays with constant integer dimensions (`int arr[N];`), array indexing and assignment.
- **Control Flow**: `if`, `if-else`, chained conditionals, `while`, `do-while`, `for (init; cond; update)` with omitted header elements, `break`, `continue`, `return`.
- **Operators & Precedence**:
  - Arithmetic: `+`, `-`, `*`, `/`, `%` (integer modulus).
  - Unary: `+`, `-`, `!` (logical NOT).
  - Increment / Decrement: Prefix and postfix `++` and `--`.
  - Relational & Equality: `<`, `<=`, `>`, `>=`, `==`, `!=`.
  - Logical with Short-Circuiting: `&&`, `||`.
  - Compound Assignment: `=`, `+=`, `-=`, `*=`, `/=`, `%=`.
  - Explicit Type Casts: `(int)`, `(float)`, `(char)`.
- **Standard I/O**:
  - `printf`: Format strings supporting `%d`, `%i`, `%f`, `%c`, `%s`, and escaped `%%`.
  - `scanf`: Format strings supporting `%d`, `%i`, `%f`, `%c` with address-of destinations (`&identifier`).
- **Scoping & Isolation**: Global scope, function scopes, nested block scopes, and inner-block variable shadowing.

### Excluded Language Constructs
To preserve a minimal and verifiable core, the following are cleanly rejected at parsing or semantic analysis:
- General pointers and pointer arithmetic (`&` is permitted exclusively for `scanf` destinations).
- Structs, unions, enums, and `typedef`.
- Multi-dimensional arrays (`int a[M][N]`).
- Dynamic memory allocation (`malloc`, `free`).
- Preprocessor directives (`#include`, `#define`).

---

## 3. CLI Usage & Stage Inspection

The compiler driver (`compiler.exe`) allows inspecting every major stage of the compilation pipeline:

```bash
# Build the compiler executable
make
```

### Command-Line Modes

| Command | Action / Stage Output |
| :--- | :--- |
| `.\compiler.exe <file.c>` | **Default**: Full pipeline $\rightarrow$ Native compilation $\rightarrow$ Native execution |
| `.\compiler.exe --tokens <file.c>` | Displays the lexical token stream |
| `.\compiler.exe --ast <file.c>` | Displays the constructed Abstract Syntax Tree |
| `.\compiler.exe --symbols <file.c>` | Displays the scoped symbol table and hierarchy |
| `.\compiler.exe --semantic <file.c>` | Runs semantic analysis and reports diagnostics |
| `.\compiler.exe --ir <file.c>` | Displays generated Three-Address Code (TAC) |
| `.\compiler.exe --asm <file.c>` | Generates and displays native x86-64 assembly in Intel syntax |
| `.\compiler.exe --build <file.c>` | Compiles to native executable (`<file>.exe`) without executing |
| `.\compiler.exe --interp <file.c>` | Executes the program using the Phase 3.2 IR interpreter |

---

## 4. End-to-End Pipeline Demonstration

Using the reference conformance program [`examples/test.c`](file:///c:/Users/Lenovo/Desktop/C-Compiler/examples/test.c):

### Source Code (`examples/test.c`)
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

### 1. Lexical Analysis (`--tokens`)
```text
PS C:\Users\Lenovo\Desktop\C-Compiler> .\compiler.exe --tokens examples/test.c
========================
        C-Compiler
========================

Source file: examples/test.c

--- Lexical Analysis ---

Token(TOKEN_INT, "int", line: 6, col: 1)
Token(TOKEN_IDENTIFIER, "sum", line: 6, col: 5)
Token(TOKEN_LEFT_PAREN, "(", line: 6, col: 8)
Token(TOKEN_INT, "int", line: 6, col: 9)
Token(TOKEN_IDENTIFIER, "a", line: 6, col: 13)
Token(TOKEN_COMMA, ",", line: 6, col: 14)
Token(TOKEN_INT, "int", line: 6, col: 16)
Token(TOKEN_IDENTIFIER, "b", line: 6, col: 20)
Token(TOKEN_RIGHT_PAREN, ")", line: 6, col: 21)
Token(TOKEN_LEFT_BRACE, "{", line: 6, col: 23)
Token(TOKEN_RETURN, "return", line: 7, col: 5)
Token(TOKEN_IDENTIFIER, "a", line: 7, col: 12)
Token(TOKEN_PLUS, "+", line: 7, col: 14)
Token(TOKEN_IDENTIFIER, "b", line: 7, col: 16)
Token(TOKEN_SEMICOLON, ";", line: 7, col: 17)
Token(TOKEN_RIGHT_BRACE, "}", line: 8, col: 1)
...
Token(TOKEN_EOF, "", line: 23, col: 1)

--- Lexical Analysis Complete: 78 tokens, 0 errors ---
```

### 2. Abstract Syntax Tree (`--ast`)
```text
PS C:\Users\Lenovo\Desktop\C-Compiler> .\compiler.exe --ast examples/test.c
========================
        C-Compiler
========================

Source file: examples/test.c
--- Lexical Analysis Complete: 78 tokens, 0 errors ---
--- Syntax Analysis Complete: Valid AST Constructed ---

--- Abstract Syntax Tree ---

Program (line: 6, col: 1, count: 2)
  Function: sum -> int (params: 2, line: 6, col: 1)
    Param: int a
    Param: int b
    Body:
      Block (statements: 1, line: 6, col: 23)
        Return (line: 7, col: 5)
          BinaryExpr: TOKEN_PLUS (line: 7, col: 14)
            Left:
              Identifier: a (line: 7, col: 12)
            Right:
              Identifier: b (line: 7, col: 16)
  Function: main -> int (params: 0, line: 10, col: 1)
    Body:
      Block (statements: 6, line: 10, col: 12)
        Declaration: int values[5] (line: 11, col: 9)
        Declaration: int i (line: 12, col: 9)
        Declaration: int total (line: 13, col: 9)
          Initializer:
            Literal: 0 (int, raw: "0", line: 13, col: 17)
        For (line: 15, col: 5)
          Init:
            Assignment: TOKEN_ASSIGN (line: 15, col: 12)
              Left:
                Identifier: i (line: 15, col: 10)
              Right:
                Literal: 0 (int, raw: "0", line: 15, col: 14)
          Condition:
            BinaryExpr: TOKEN_LESS (line: 15, col: 19)
              Left:
                Identifier: i (line: 15, col: 17)
              Right:
                Literal: 5 (int, raw: "5", line: 15, col: 21)
          Update:
            UnaryExpr: TOKEN_INCREMENT (postfix: 1, line: 15, col: 25)
              Operand:
                Identifier: i (line: 15, col: 24)
          Body:
            Block (statements: 2, line: 15, col: 29)
              Assignment: TOKEN_ASSIGN (line: 16, col: 19)
                Left:
                  ArrayAccess (line: 16, col: 9)
                    Array:
                      Identifier: values (line: 16, col: 9)
                    Index:
                      Identifier: i (line: 16, col: 16)
                Right:
                  BinaryExpr: TOKEN_MULTIPLY (line: 16, col: 23)
                    Left:
                      Identifier: i (line: 16, col: 21)
                    Right:
                      Literal: 10 (int, raw: "10", line: 16, col: 25)
              Assignment: TOKEN_PLUS_ASSIGN (line: 17, col: 15)
                Left:
                  Identifier: total (line: 17, col: 9)
                Right:
                  ArrayAccess (line: 17, col: 18)
                    Array:
                      Identifier: values (line: 17, col: 18)
                    Index:
                      Identifier: i (line: 17, col: 25)
        Call: printf (args: 2, line: 20, col: 5)
          Literal: "total = %d\n" (string, raw: ""total = %d\n"", line: 20, col: 12)
          Identifier: total (line: 20, col: 28)
        Return (line: 21, col: 5)
          Literal: 0 (int, raw: "0", line: 21, col: 12)

--- Abstract Syntax Tree Complete ---
```

### 3. Symbol Table / Scopes (`--symbols`)
```text
PS C:\Users\Lenovo\Desktop\C-Compiler> .\compiler.exe --symbols examples/test.c
========================
        C-Compiler
========================

Source file: examples/test.c
--- Lexical Analysis Complete: 78 tokens, 0 errors ---
--- Syntax Analysis Complete: Valid AST Constructed ---

--- Symbol Table / Scope Information ---

Scope [Global: 'global', level: 0, symbols: 4]:
  - predefined function printf(format: char) -> int (line: 0, col: 0)
  - predefined function scanf(format: char) -> int (line: 0, col: 0)
  - function sum(a: int, b: int) -> int (line: 6, col: 1)
  - function main() -> int (line: 10, col: 1)
  Scope [Function: 'sum', level: 1, symbols: 2]:
    - parameter a : int (line: 6, col: 1)
    - parameter b : int (line: 6, col: 1)
  Scope [Function: 'main', level: 1, symbols: 3]:
    - array values[5] : int (line: 11, col: 9)
    - variable i : int (line: 12, col: 9)
    - variable total : int (line: 13, col: 9)
    Scope [Block: 'block', level: 2, symbols: 0]:

--- Symbol Table Construction Complete ---
```

### 4. Semantic Analysis (`--semantic`)
```text
PS C:\Users\Lenovo\Desktop\C-Compiler> .\compiler.exe --semantic examples/test.c
========================
        C-Compiler
========================

Source file: examples/test.c
--- Lexical Analysis Complete: 78 tokens, 0 errors ---
--- Syntax Analysis Complete: Valid AST Constructed ---

--- Semantic Analysis ---
--- Semantic Analysis Complete: 0 Errors Found ---
```

### 5. Three-Address Code (`--ir`)
```text
PS C:\Users\Lenovo\Desktop\C-Compiler> .\compiler.exe --ir examples/test.c
========================
        C-Compiler
========================

Source file: examples/test.c
--- Lexical Analysis Complete: 78 tokens, 0 errors ---
--- Syntax Analysis Complete: Valid AST Constructed ---
--- Semantic Analysis Complete: 0 Errors Found ---

--- Three-Address Code (TAC) ---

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

--- IR Generation Complete ---
```

### 6. Native x86-64 Assembly (`--asm`)
```assembly
PS C:\Users\Lenovo\Desktop\C-Compiler> .\compiler.exe --asm examples/test.c
========================
        C-Compiler
========================

Source file: examples/test.c
--- Lexical Analysis Complete: 78 tokens, 0 errors ---
--- Syntax Analysis Complete: Valid AST Constructed ---
--- Semantic Analysis Complete: 0 Errors Found ---

--- Native x86-64 Assembly ---

    .intel_syntax noprefix
    .section .rdata,"dr"
.LC_str_0:
    .byte 116, 111, 116, 97, 108, 32, 61, 32, 37, 100, 10, 0
    .text

    .globl sum
sum:
    push rbp
    mov rbp, rsp
    sub rsp, 48
    mov DWORD PTR [rbp + 16], ecx
    mov DWORD PTR [rbp + 24], edx
    mov eax, DWORD PTR [rbp + 16]
    mov edx, DWORD PTR [rbp + 24]
    add eax, edx
    mov DWORD PTR [rbp - 8], eax
    mov eax, DWORD PTR [rbp - 8]
    jmp .sum_epilogue
.sum_epilogue:
    mov rsp, rbp
    pop rbp
    ret

    .globl main
main:
    push rbp
    mov rbp, rsp
    sub rsp, 128
    call __global_init
    mov eax, 0
    mov DWORD PTR [rbp - 40], eax
    mov eax, 0
    mov DWORD PTR [rbp - 32], eax
.main_L0:
    mov eax, DWORD PTR [rbp - 32]
    mov edx, 5
    cmp eax, edx
    setl al
    movzx eax, al
    mov DWORD PTR [rbp - 48], eax
    mov eax, DWORD PTR [rbp - 48]
    cmp eax, 0
    jne .main_L1
    jmp .main_L3
.main_L1:
    mov eax, DWORD PTR [rbp - 32]
    mov edx, 10
    imul eax, edx
    mov DWORD PTR [rbp - 56], eax
    mov eax, DWORD PTR [rbp - 32]
    movsxd rax, eax
    lea rcx, [rbp - 24]
    mov edx, DWORD PTR [rbp - 56]
    mov DWORD PTR [rcx + rax * 4], edx
    ...
.main_L3:
    lea rcx, [rip + .LC_str_0]
    mov edx, DWORD PTR [rbp - 40]
    call printf
    mov eax, 0
    jmp .main_epilogue
.main_epilogue:
    mov rsp, rbp
    pop rbp
    ret

--- Assembly Generation Complete ---
```

### 7. Interpreter Execution (`--interp`)
```text
PS C:\Users\Lenovo\Desktop\C-Compiler> .\compiler.exe --interp examples/test.c
========================
        C-Compiler
========================

Source file: examples/test.c
--- Lexical Analysis Complete: 78 tokens, 0 errors ---
--- Syntax Analysis Complete: Valid AST Constructed ---
--- Semantic Analysis Complete: 0 Errors Found ---

--- Interpreter Execution ---

total = 100

--- Program Execution Complete (exit code 0) ---
```

### 8. Native Execution (Default)
```text
PS C:\Users\Lenovo\Desktop\C-Compiler> .\compiler.exe examples/test.c
========================
        C-Compiler
========================

Source file: examples/test.c
--- Lexical Analysis Complete: 78 tokens, 0 errors ---
--- Syntax Analysis Complete: Valid AST Constructed ---
--- Semantic Analysis Complete: 0 Errors Found ---

--- Native Program Execution ---

total = 100

--- Native Execution Complete (exit code 0) ---
```

---

## 5. Build and Toolchain Configuration

### Requirements
- **Host & Target OS**: Windows 10/11 (64-bit x86-64).
- **C Implementation Standard**: C99 (`-Wall -Wextra -std=c99`).
- **Toolchain**: MinGW-w64 GCC (`x86_64-w64-mingw32-gcc` v6.3.0 or higher).
- **Build Utility**: GNU Make (`make` or `mingw32-make`).

### Build Commands
```bash
# Clean compilation artifacts
make clean

# Build the main compiler binary
make all
```

---

## 6. Project Structure

```
C-Compiler/
├── include/                      # Public module headers
│   ├── token.h                   # Lexical token definitions
│   ├── lexer.h                   # Lexical scanner interface
│   ├── ast.h                     # AST nodes, constructors, and pretty-printer
│   ├── parser.h                  # Recursive descent syntax parser
│   ├── symbol_table.h            # Scoped symbol tables and scope visualization
│   ├── type_system.h             # Semantic type rules and conversion matrices
│   ├── semantic.h                # Semantic analysis and diagnostic contexts
│   ├── ir.h                      # Three-Address Code (TAC) data structures
│   ├── ir_generator.h            # AST to TAC lowering engine
│   ├── interpreter.h             # Runtime interpreter interface
│   └── backend.h                 # x86-64 native code generator interface
│
├── src/                          # Compiler source code
│   ├── main.c                    # Multi-stage CLI driver
│   ├── token.c                   # Token stringification and diagnostics
│   ├── lexer.c                   # Lexical scanner implementation
│   ├── ast.c                     # AST node allocation and ast_print
│   ├── parser.c                  # Recursive descent parser implementation
│   ├── symbol_table.c            # Scoped symbol table and scope_print
│   ├── type_system.c             # Type rules and conversions
│   ├── semantic.c                # Full semantic analyzer and I/O checks
│   ├── ir.c                      # IRProgram and instruction lifecycle
│   ├── ir_generator.c            # AST -> TAC lowering implementation
│   ├── interpreter.c             # Phase 3.2 execution engine implementation
│   └── backend.c                 # Phase 3.3 x86-64 code generator implementation
│
├── tests/                        # Verification and test suites
│   ├── lexer/                    # Lexer test fixtures
│   ├── parser/                   # AST, expressions, statements, program parser tests
│   ├── semantic/                 # Symbol table, scope, type, and semantic tests
│   ├── conformance/              # 66-program end-to-end conformance suite
│   ├── ir/                       # IR data structures and lowering tests
│   ├── interpreter/              # Interpreter execution tests
│   └── backend/                  # Native code generation and equivalence tests
│
├── examples/
│   └── test.c                    # Reference conformance program (Section 28.1)
│
├── docs/                         # Architecture and design specifications
│   ├── architecture.md           # Front-end pipeline architecture
│   ├── semantic_rules.md         # Semantic rules catalogue (SEM-01 .. SEM-20)
│   ├── testing.md                # Verification methodology
│   ├── ir_design.md              # Intermediate representation specification (Phase 3.1)
│   ├── interpreter_design.md     # Runtime interpreter specification (Phase 3.2)
│   └── backend_design.md         # Native code generation specification (Phase 3.3)
│
├── build/                        # Build artifacts and compiled test runners
├── Makefile                      # Warning-free Makefile (-Wall -Wextra -std=c99)
└── README.md                     # Project documentation
```

---

## 7. Verification & Test Suite Summary

The compiler includes an extensive test harness containing **15 test suites** and **429 total tests**, all passing with a 100% success rate:

```bash
# Run individual test suites
make test_ast                 # AST node tests (1/1 passed)
make test_expressions         # Expression parser tests (49/49 passed)
make test_statements          # Statement parser tests (42/42 passed)
make test_program             # Program parser tests (14/14 passed)
make test_symbol_table        # Symbol table unit tests (11/11 passed)
make test_scope_analysis      # Scope analysis tests (5/5 passed)
make test_type_system         # Type system rule tests (22/22 passed)
make test_semantic_analyzer   # Semantic analyzer tests (29/29 passed)
make test_full_semantic       # Full semantic integration tests (2/2 passed)
make test_io_semantics        # printf/scanf semantic tests (33/33 passed)
make test_conformance         # End-to-end conformance suite (66/66 passed)
make test_ir                  # IR unit tests (21/21 passed)
make test_ir_generation       # AST -> TAC lowering tests (54/54 passed)
make test_interpreter         # IR interpreter execution tests (40/40 passed)
make test_backend             # Native x86-64 backend tests (40/40 passed)
```

| Phase | Test Suite | Executable Target | Tests Passed | Pass Rate |
| :--- | :--- | :--- | :---: | :---: |
| Phase 2 | AST Unit Tests | `make test_ast` | 1 / 1 | 100.0% |
| Phase 2 | Expression Parser Tests | `make test_expressions` | 49 / 49 | 100.0% |
| Phase 2 | Statement Parser Tests | `make test_statements` | 42 / 42 | 100.0% |
| Phase 2 | Program Parser Tests | `make test_program` | 14 / 14 | 100.0% |
| Phase 2 | Symbol Table Tests | `make test_symbol_table` | 11 / 11 | 100.0% |
| Phase 2 | Scope Analysis Tests | `make test_scope_analysis` | 5 / 5 | 100.0% |
| Phase 2 | Type System Tests | `make test_type_system` | 22 / 22 | 100.0% |
| Phase 2 | Semantic Analyzer Tests | `make test_semantic_analyzer` | 29 / 29 | 100.0% |
| Phase 2 | Full Semantic Integration | `make test_full_semantic` | 2 / 2 | 100.0% |
| Phase 2 | I/O Semantic Checking | `make test_io_semantics` | 33 / 33 | 100.0% |
| Phase 2 | End-to-End Conformance | `make test_conformance` | 66 / 66 | 100.0% |
| Phase 3.1 | IR Data Structure Tests | `make test_ir` | 21 / 21 | 100.0% |
| Phase 3.1 | AST $\rightarrow$ IR Lowering Tests | `make test_ir_generation` | 54 / 54 | 100.0% |
| Phase 3.2 | Interpreter Execution Tests | `make test_interpreter` | 40 / 40 | 100.0% |
| Phase 3.3 | Native Code Generation Tests| `make test_backend` | 40 / 40 | 100.0% |
| **Total** | **All Verification Suites** | | **429 / 429** | **100.0%** |

---

## 8. License

This project is licensed under the MIT License.
