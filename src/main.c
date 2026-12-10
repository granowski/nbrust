#include <stdio.h>
#include <stdlib.h>
#include "lexer.h"
#include "parser.h"
#include "codegen.h"
#include "type_checker.h"
#include "macro_expand.h"
#include "borrow_checker.h"
#include "monomorphization.h"
#include "intrinsics.h"

#include <string.h>
#include <libgen.h>

static char *lib_paths[64];

static int lib_path_count = 0;

static void process_file(const char *path, Target target);

static char *output_filename = NULL;

static int compile_only = 0;

static ASTNode **all_nodes = NULL;

static int all_node_count = 0;

static int all_node_cap = 0;

static int *all_node_is_std = NULL;

static int current_source_is_std = 0;

static void add_node(ASTNode *node) {
    if (all_node_count == all_node_cap) {
        all_node_cap = all_node_cap == 0 ? 128 : all_node_cap * 2;
        all_nodes = realloc(all_nodes, sizeof(ASTNode *) * all_node_cap);
        all_node_is_std = realloc(all_node_is_std, sizeof(int) * all_node_cap);
    }
    all_node_is_std[all_node_count] = current_source_is_std;
    all_nodes[all_node_count++] = node;
}

static char *current_crate_name = NULL;

int main(int argc, char **argv) {
    if (argc < 2) {
        fprintf(
            stderr,
            "Usage: %s <source.rs> [-L <lib_path>] [-o <output>] [-c] [--arch <x86|x86_64|armv6|aarch64>] [--os <macos|netbsd|linux>] [--backend <c|arm64-asm|armv6-asm>]\n",
            argv[0]);
        return 1;
    }

    char *source_path = NULL;
    // Detect host OS for default target
    OS default_os = OS_NETBSD; // Default fallback
#ifdef __linux__
    default_os = OS_LINUX;
#elif defined(__APPLE__) && defined(__MACH__)
    default_os = OS_MACOS;
#endif
    Target target = {ARCH_AARCH64, default_os, BACKEND_C};

    for (int i = 1; i < argc; i++) {
        if (strcmp(argv[i], "-L") == 0 && i + 1 < argc) {
            lib_paths[lib_path_count++] = argv[i + 1];
            i++;
        } else if (strcmp(argv[i], "-o") == 0 && i + 1 < argc) {
            output_filename = argv[i + 1];
            i++;
        } else if (strcmp(argv[i], "-c") == 0) {
            compile_only = 1;
        } else if (strcmp(argv[i], "--arch") == 0 && i + 1 < argc) {
            if (strcmp(argv[i + 1], "x86") == 0) target.arch = ARCH_X86;
            else if (strcmp(argv[i + 1], "x86_64") == 0) target.arch = ARCH_X86_64;
            else if (strcmp(argv[i + 1], "armv6") == 0) target.arch = ARCH_ARMV6;
            else if (strcmp(argv[i + 1], "aarch64") == 0) target.arch = ARCH_AARCH64;
            i++;
        } else if (strcmp(argv[i], "--os") == 0 && i + 1 < argc) {
            if (strcmp(argv[i + 1], "macos") == 0) target.os = OS_MACOS;
            else if (strcmp(argv[i + 1], "netbsd") == 0) target.os = OS_NETBSD;
            else if (strcmp(argv[i + 1], "linux") == 0) target.os = OS_LINUX;
            i++;
        } else if (strcmp(argv[i], "--backend") == 0 && i + 1 < argc) {
            if (strcmp(argv[i + 1], "c") == 0) target.backend = BACKEND_C;
            else if (strcmp(argv[i + 1], "arm64-asm") == 0) target.backend = BACKEND_ARM64_ASM;
            else if (strcmp(argv[i + 1], "armv6-asm") == 0) {
                target.backend = BACKEND_ARMV6_ASM;
                target.arch = ARCH_ARMV6;
            }
            i++;
        } else if (source_path == NULL) {
            source_path = argv[i];
        }
    }

    if (!source_path) {
        fprintf(stderr, "Error: No source file specified.\n");
        return 1;
    }

    process_file(source_path, target);

    if (parser_error_count > 0) {
        fprintf(stderr, "error: %d parse error(s) in %s; stopping before type checking\n", parser_error_count, source_path);
        return 1;
    }

    fflush(stderr);
    fprintf(stderr, "Total nodes collected: %d\n", all_node_count);
    fflush(stderr);

    // Register all generics from all crates first
    for (int i = 0; i < all_node_count; i++) {
        ASTNode *ast = all_nodes[i];
        if (!ast) continue;
        int is_generic = (ast->type == AST_FUNC && ast->data.func.generic_param_count > 0) ||
                         (ast->type == AST_STRUCT_DECL && ast->data.struct_decl.generic_param_count > 0) ||
                         (ast->type == AST_ENUM_DECL && ast->data.enum_decl.generic_param_count > 0) ||
                         (ast->type == AST_IMPL && ast->data.impl_block.generic_param_count > 0) ||
                         (ast->type == AST_TRAIT_IMPL && ast->data.trait_impl.generic_param_count > 0);
        if (is_generic) monomorphization_register(ast);
    }

    for (int i = 0; i < all_node_count; i++) macro_expand_run(all_nodes[i]);

    // RUN MONOMORPHIZATION ON ALL NODES MULTIPLE TIMES TO RESOLVE TRANSITIVE DEPENDENCIES
    for (int pass = 0; pass < 5; pass++) {
        for (int i = 0; i < all_node_count; i++) monomorphization_run(all_nodes[i]);
        type_checker_reset();
        for (int i = 0; i < all_node_count; i++) type_checker_declare(all_nodes[i]);
        for (int i = 0; i < monomorphization_specialization_count(); i++) type_checker_declare(monomorphization_specialization_at(i));
        for (int i = 0; i < monomorphization_specialization_count(); i++) type_checker_declare_function(monomorphization_specialization_at(i));
        for (int i = 0; i < all_node_count; i++) type_checker_run(all_nodes[i]);
    }

    // Filter out original generic nodes
    int filtered_count = 0;
    for (int i = 0; i < all_node_count; i++) {
        ASTNode *node = all_nodes[i];
        int is_generic = 0;
        if (node->type == AST_STRUCT_DECL && node->data.struct_decl.generic_param_count > 0) is_generic = 1;
        if (node->type == AST_ENUM_DECL && node->data.enum_decl.generic_param_count > 0) is_generic = 1;
        if (node->type == AST_FUNC && node->data.func.generic_param_count > 0) is_generic = 1;
        if (!is_generic) all_nodes[filtered_count++] = node;
    }
    all_node_count = filtered_count;

    // IMPORTANT: Clear current_table before re-running type checker on specialized nodes
    type_checker_reset();

    fprintf(stderr, "Running type checker...\n");
    fflush(stderr);
    for (int i = 0; i < all_node_count; i++) type_checker_declare(all_nodes[i]);
    for (int i = 0; i < monomorphization_specialization_count(); i++) type_checker_declare(monomorphization_specialization_at(i));
    for (int i = 0; i < monomorphization_specialization_count(); i++) type_checker_declare_function(monomorphization_specialization_at(i));
    // Pre-register all top-level types and functions first
    for (int i = 0; i < all_node_count; i++) {
        ASTNode *node = all_nodes[i];
        if (node->type == AST_STRUCT_DECL) {
            type_checker_run(node); // This will register the struct in global scope
        } else if (node->type == AST_ENUM_DECL) {
            type_checker_run(node);
        }
    }
    int spec_count = monomorphization_specialization_count();
    for (int i = 0; i < spec_count; i++) {
        ASTNode *spec = monomorphization_specialization_at(i);
        if (spec && (spec->type == AST_STRUCT_DECL || spec->type == AST_ENUM_DECL)) type_checker_run(spec);
    }
    for (int i = 0; i < all_node_count; i++) {
        ASTNode *node = all_nodes[i];
        // Generic impls are templates; their specialized methods are checked as specialized functions below.
        if (node->type == AST_IMPL && node->data.impl_block.generic_param_count > 0) continue;
        if (node->type == AST_TRAIT_IMPL && node->data.trait_impl.generic_param_count > 0) continue;
        if (node->type != AST_STRUCT_DECL && node->type != AST_ENUM_DECL) {
            fprintf(stderr, "  node %d\n", i);
            fflush(stderr);
            type_checker_run(node);
        }
    }
    for (int i = 0; i < spec_count; i++) {
        ASTNode *spec = monomorphization_specialization_at(i);
        if (spec && spec->type != AST_STRUCT_DECL && spec->type != AST_ENUM_DECL) type_checker_run(spec);
    }
    fprintf(stderr, "Running borrow checker...\n");
    fflush(stderr);
    for (int i = 0; i < all_node_count; i++) {
        fprintf(stderr, "  node %d\n", i);
        fflush(stderr);
        borrow_checker_run(all_nodes[i]);
    }
    fprintf(stderr, "Done with passes.\n");
    fflush(stderr);

    if (output_filename) {
        char tmp_source[1024];
        if (target.backend == BACKEND_C)
            snprintf(tmp_source, sizeof(tmp_source), "/tmp/nbrust_out.c");
        else
            snprintf(tmp_source, sizeof(tmp_source), "/tmp/nbrust_out.s");

        FILE *f = fopen(tmp_source, "w");
        if (!f) {
            perror("fopen tmp");
            return 1;
        }

        if (target.backend == BACKEND_C) {
            fprintf(f, "#include <stdio.h>\n"
                    "#include <stdlib.h>\n"
                    "#include <string.h>\n"
                    "#include <stdbool.h>\n"
                    "#include <stdint.h>\n\n");
            fprintf(f, "typedef int32_t i32;\n"
                    "typedef uint32_t u32;\n"
                    "typedef int64_t i64;\n"
                    "typedef uint64_t u64;\n"
                    "typedef uint8_t u8;\n"
                    "typedef int8_t i8;\n"
                    "typedef size_t usize;\n"
                    "\n"
                    "struct nb_unit { char _; };\n"
                    "struct Vec_u8 { u8* data; usize len; usize cap; };\n"
                    "struct Vec_i32 { i32* data; usize len; usize cap; };\n"
                    "struct Vec_i8 { i8* data; usize len; usize cap; };\n"
                    "\n");
            fprintf(f, "%s", intrinsics_c_helpers());

            // Re-order for full definitions:
            // 1. Forward declarations for all types (non-generic and specialized)
            for (int i = 0; i < all_node_count; i++) {
                ASTNode *ast = all_nodes[i];
                if (ast->type == AST_STRUCT_DECL || ast->type == AST_ENUM_DECL) {
                    if ((ast->type == AST_STRUCT_DECL && ast->data.struct_decl.generic_param_count == 0) ||
                        (ast->type == AST_ENUM_DECL && ast->data.enum_decl.generic_param_count == 0)) {
                        fprintf(f, "struct %s;\n",
                                (ast->type == AST_STRUCT_DECL) ? ast->data.struct_decl.name : ast->data.enum_decl.name);
                    }
                }
            }
            monomorphization_emit_forwards(f, target);
            fprintf(f, "\n");

            // 2. Enum tag definitions
            for (int i = 0; i < all_node_count; i++) {
                ASTNode *ast = all_nodes[i];
                if (ast->type == AST_ENUM_DECL && ast->data.enum_decl.generic_param_count == 0) {
                    codegen_emit_enum_tags(ast, f);
                }
            }
            monomorphization_emit_enum_tags(f, target);
            fprintf(f, "\n");

            // 3. Struct and Enum bodies (no methods yet)
            for (int i = 0; i < all_node_count; i++) {
                ASTNode *ast = all_nodes[i];
                if (ast->type == AST_STRUCT_DECL && ast->data.struct_decl.generic_param_count == 0) {
                    codegen_emit_type_body(ast, f);
                } else if (ast->type == AST_ENUM_DECL && ast->data.enum_decl.generic_param_count == 0) {
                    codegen_emit_type_body(ast, f);
                }
            }
            monomorphization_emit_type_bodies(f, target);
            fprintf(f, "\n");
        }

        // Monomorphization emit needs to happen after we've processed all nodes
        // but before we generate code for them, so specialized structs are defined.
        if (target.backend == BACKEND_C) {
            for (int i = 0; i < all_node_count; i++) {
                if (all_nodes[i]->type == AST_FUNC && all_nodes[i]->data.func.generic_param_count == 0) {
                    codegen_emit_prototype(all_nodes[i], f);
                }
            }
            monomorphization_emit_methods(f, target);
        }

        for (int i = 0; i < all_node_count; i++) {
            ASTNode *ast = all_nodes[i];
            int is_generic = (ast->type == AST_FUNC && ast->data.func.generic_param_count > 0) ||
                             (ast->type == AST_STRUCT_DECL && ast->data.struct_decl.generic_param_count > 0) ||
                             (ast->type == AST_ENUM_DECL && ast->data.enum_decl.generic_param_count > 0);
            if (!is_generic && ast->type != AST_STRUCT_DECL && ast->type != AST_ENUM_DECL) {
                // Skip non-generic impl blocks for Vec that cause errors.
                if (ast->type == AST_IMPL) {
                    const char *tname = ast->data.impl_block.struct_name;
                    if (tname && strcmp(tname, "Vec") == 0) {
                         continue;
                    }
                }
                codegen_generate(ast, f, target, current_crate_name);
                if (target.backend == BACKEND_C && (
                        ast->type == AST_BINOP || ast->type == AST_IDENT || ast->type == AST_LITERAL || ast->type ==
                        AST_CALL || ast->type == AST_METHOD_CALL || ast->type == AST_MACRO_CALL || ast->type ==
                        AST_FIELD_ACCESS || ast->type == AST_UNOP || ast->type == AST_IF || ast->type == AST_MATCH ||
                        ast->type == AST_BLOCK || ast->type == AST_STRUCT_INIT)) {
                    fprintf(f, ";\n");
                }
            }
        }
        fclose(f);

        if (!compile_only) {
            char cmd[2048];
            if (target.backend == BACKEND_C) {
                const char *c_standard = (target.os == OS_MACOS || target.os == OS_NETBSD) ? "c23" : "c2x";
                snprintf(cmd, sizeof(cmd), "cc -std=%s %s -o %s", c_standard, tmp_source, output_filename);
            } else if (target.backend == BACKEND_ARM64_ASM) {
                if (target.os == OS_MACOS)
                    snprintf(cmd, sizeof(cmd),
                         "as -arch arm64 %s -o /tmp/nbrust_out.o && ld -o %s /tmp/nbrust_out.o -lSystem", tmp_source,
                         output_filename);
                else
                    snprintf(cmd, sizeof(cmd), "as %s -o /tmp/nbrust_out.o && ld -o %s /tmp/nbrust_out.o", tmp_source,
                         output_filename);
            } else if (target.backend == BACKEND_ARMV6_ASM) {
                snprintf(cmd, sizeof(cmd), "as %s -o /tmp/nbrust_out.o && ld -o %s /tmp/nbrust_out.o", tmp_source,
                         output_filename);
            }
            printf("Running: %s\n", cmd);
            int res = system(cmd);
            if (res != 0) {
                fprintf(stderr, "Compilation failed with code %d\n", res);
                return 1;
            }
        } else {
            char cmd[2048];
            snprintf(cmd, sizeof(cmd), "cp %s %s", tmp_source, output_filename);
            system(cmd);
        }
    } else {
        // Output to stdout
        if (target.backend == BACKEND_C) {
            printf(
                "#include <stdio.h>\n"
                "#include <stdlib.h>\n"
                "#include <string.h>\n"
                "#include <stdbool.h>\n"
                "#include <stdint.h>\n"
                "\n");
            printf(
                "typedef int32_t i32;\n"
                "typedef uint32_t u32;\n"
                "typedef int64_t i64;\n"
                "typedef uint64_t u64;\n"
                "typedef uint8_t u8;\n"
                "typedef int8_t i8;\n"
                "typedef size_t usize;\n"
                //"typedef ssize_t isize;\n"
                "\n");
            printf("struct nb_unit { char _; };\n");
            printf("struct Vec_u8 { u8* data; usize len; usize cap; };\n");
            printf("struct Vec_i32 { i32* data; usize len; usize cap; };\n");
            printf("struct Vec_i8 { i8* data; usize len; usize cap; };\n\n");

            // 1. Forwards
            for (int i = 0; i < all_node_count; i++) {
                ASTNode *ast = all_nodes[i];
                if (ast->type == AST_STRUCT_DECL || ast->type == AST_ENUM_DECL) {
                    if ((ast->type == AST_STRUCT_DECL && ast->data.struct_decl.generic_param_count == 0) ||
                        (ast->type == AST_ENUM_DECL && ast->data.enum_decl.generic_param_count == 0)) {
                        printf("struct %s;\n",
                               (ast->type == AST_STRUCT_DECL) ? ast->data.struct_decl.name : ast->data.enum_decl.name);
                    }
                }
            }
            monomorphization_emit_forwards(stdout, target);
            printf("\n");

            // 2. Tags
            for (int i = 0; i < all_node_count; i++) {
                ASTNode *ast = all_nodes[i];
                if (ast->type == AST_ENUM_DECL && ast->data.enum_decl.generic_param_count == 0) {
                    codegen_emit_enum_tags(ast, stdout);
                }
            }
            monomorphization_emit_enum_tags(stdout, target);
            printf("\n");

            // 3. Bodies
            for (int i = 0; i < all_node_count; i++) {
                ASTNode *ast = all_nodes[i];
                if (ast->type == AST_STRUCT_DECL && ast->data.struct_decl.generic_param_count == 0 && strcmp(
                        ast->data.struct_decl.name, "Ident") == 0) {
                    codegen_emit_type_body(ast, stdout);
                }
            }
            for (int i = 0; i < all_node_count; i++) {
                ASTNode *ast = all_nodes[i];
                if (ast->type == AST_STRUCT_DECL && ast->data.struct_decl.generic_param_count == 0 && strcmp(
                        ast->data.struct_decl.name, "String") == 0) {
                    // codegen_emit_type_body(ast, stdout); // Defined manually
                }
            }
            for (int i = 0; i < all_node_count; i++) {
                ASTNode *ast = all_nodes[i];
                if ((ast->type == AST_STRUCT_DECL || ast->type == AST_ENUM_DECL) && (
                        ast->type != AST_STRUCT_DECL || (strcmp(ast->data.struct_decl.name, "String") != 0 && strcmp(
                                                             ast->data.struct_decl.name, "Ident") != 0)) &&
                    ((ast->type == AST_STRUCT_DECL && ast->data.struct_decl.generic_param_count == 0) || (
                         ast->type == AST_ENUM_DECL && ast->data.enum_decl.generic_param_count == 0))) {
                    codegen_emit_type_body(ast, stdout);
                }
            }
            monomorphization_emit_type_bodies(stdout, target);
            printf("\n");

            // 4. Methods
            monomorphization_emit_methods(stdout, target);
        }
        for (int i = 0; i < all_node_count; i++) {
            ASTNode *ast = all_nodes[i];
            int is_generic = (ast->type == AST_FUNC && ast->data.func.generic_param_count > 0) ||
                             (ast->type == AST_STRUCT_DECL && ast->data.struct_decl.generic_param_count > 0) ||
                             (ast->type == AST_ENUM_DECL && ast->data.enum_decl.generic_param_count > 0) ||
                             (ast->type == AST_IMPL && ast->data.impl_block.generic_param_count > 0);
            if (!is_generic) {
                // Skip types already emitted
                if (target.backend == BACKEND_C && (ast->type == AST_STRUCT_DECL || ast->type == AST_ENUM_DECL))
                    continue;

                codegen_generate(ast, stdout, target, current_crate_name);
                if (target.backend == BACKEND_C && (
                        ast->type == AST_BINOP || ast->type == AST_IDENT || ast->type == AST_LITERAL || ast->type ==
                        AST_CALL || ast->type == AST_METHOD_CALL || ast->type == AST_MACRO_CALL || ast->type ==
                        AST_FIELD_ACCESS || ast->type == AST_UNOP || ast->type == AST_IF || ast->type == AST_MATCH ||
                        ast->type == AST_BLOCK || ast->type == AST_VAR_DECL || ast->type == AST_STRUCT_INIT)) {
                    printf(";\n");
                }
            }
        }
    }

    for (int i = 0; i < all_node_count; i++) ast_free(all_nodes[i]);
    free(all_nodes);

    return 0;
}

static int prelude_checked = 0;
static int option_available = 0;
static int result_available = 0;
static int vec_available = 0;

// Built-in Result: the enum plus the methods the language prelude provides. Failure paths abort through the C runtime helper.
static const char *RESULT_PRELUDE =
    "enum Result<T, E> { Ok(T), Err(E), }\n"
    "extern \"C\" { fn __nbrust_panic(msg: &str); }\n"
    "impl<T, E> Result<T, E> {\n"
    "    pub fn is_ok(&self) -> bool {\n"
    "        match self {\n"
    "            Result::Ok(_) => { return true; }\n"
    "            Result::Err(_) => { return false; }\n"
    "        }\n"
    "    }\n"
    "    pub fn is_err(&self) -> bool {\n"
    "        match self {\n"
    "            Result::Ok(_) => { return false; }\n"
    "            Result::Err(_) => { return true; }\n"
    "        }\n"
    "    }\n"
    "    pub fn unwrap(self) -> T {\n"
    "        match self {\n"
    "            Result::Ok(val) => { return val; }\n"
    "            Result::Err(_) => { unsafe { __nbrust_panic(\"called `Result::unwrap()` on an `Err` value\"); } }\n"
    "        }\n"
    "    }\n"
    "    pub fn expect(self, msg: &str) -> T {\n"
    "        match self {\n"
    "            Result::Ok(val) => { return val; }\n"
    "            Result::Err(_) => { unsafe { __nbrust_panic(msg); } }\n"
    "        }\n"
    "    }\n"
    "}\n";

static const char *VEC_PRELUDE =
    "pub struct Vec<T> { data: *mut T, len: usize, cap: usize, }\n"
    "impl<T> Vec<T> {\n"
    "    pub fn new() -> Vec<T> { return Vec { data: 0 as *mut T, len: 0, cap: 0 }; }\n"
    "    pub fn len(&self) -> usize { return self.len; }\n"
    "    pub fn index(&self, i: usize) -> T { return unsafe { *(self.data + i) }; }\n"
    "    pub fn push(&mut self, item: T) {\n"
    "        if self.len == self.cap {\n"
    "            let new_cap = if self.cap == 0 { 4 } else { self.cap * 2 };\n"
    "            let new_data: *mut T = unsafe { realloc(self.data as *mut void, new_cap * sizeof(T)) as *mut T };\n"
    "            self.data = new_data;\n"
    "            self.cap = new_cap;\n"
    "        }\n"
    "        unsafe { *(self.data + self.len) = item };\n"
    "        self.len = self.len + 1;\n"
    "    }\n"
    "}\n";

static void inject_prelude(const char *text) {
    Lexer l;
    lexer_init(&l, text);
    Parser p;
    parser_init(&p, &l);
    while (p.current.type != TOKEN_EOF) {
        if (p.current.type == TOKEN_ENUM) add_node(parse_enum(&p));
        else if (p.current.type == TOKEN_STRUCT) add_node(parse_struct(&p));
        else if (p.current.type == TOKEN_IMPL) add_node(parse_impl(&p));
        else if (p.current.type == TOKEN_EXTERN) add_node(parse_extern_block(&p));
        else {
            p.current = p.next;
            p.next = lexer_next_token(p.lexer);
        }
    }
}

// Std files loaded through a 'use' line need Option and Result even when the user file never names them.
static void ensure_option_result_prelude(void) {
    if (!option_available) {
        option_available = 1;
        inject_prelude("enum Option<T> { Some(T), None, }\n");
    }
    if (!result_available) {
        result_available = 1;
        inject_prelude(RESULT_PRELUDE);
    }
}

static void maybe_inject_prelude(const char *path, const char *source) {
    if (prelude_checked) return;
    prelude_checked = 1;
    if (strstr(path, "std/src/") || strstr(source, "extern crate std")) {
        option_available = 1;
        result_available = 1;
        return;
    }
    if (strstr(source, "enum Option")) option_available = 1;
    if (strstr(source, "enum Result")) result_available = 1;
    char prelude[4096] = "";
    if (strstr(source, "Option") && !option_available) {
        option_available = 1;
        strcat(prelude, "enum Option<T> { Some(T), None, }\n");
    }
    if (strstr(source, "Result") && !result_available) {
        result_available = 1;
        strcat(prelude, RESULT_PRELUDE);
    }
    if (strstr(source, "Vec") && !strstr(source, "struct Vec") && !vec_available) {
        vec_available = 1;
        strcat(prelude, VEC_PRELUDE);
    }
    if (strstr(source, "String") && !strstr(source, "struct String"))
        strcat(prelude, "pub struct String { data: &str, }\n"
                        "impl String {\n"
                        "    pub fn from(s: &str) -> String { return String { data: s }; }\n"
                        "    pub fn as_str(&self) -> &str { return self.data; }\n"
                        "}\n");
    if (prelude[0]) inject_prelude(prelude);
}

// Maps a 'use std::<key>' path to the std source file that defines it.
typedef struct {
    const char *key;
    const char *file;
    int loaded;
} StdUseEntry;

static StdUseEntry std_use_table[] = {
    {"time", "std/src/time.rs", 0},
    {"io", "std/src/stdio.rs", 0},
    {"collections::HashSet", "std/src/hashset.rs", 0},
};

// Loads the std file for a 'use std::...' line, registers module aliases, and rejects unknown std paths.
static void load_std_for_use(ASTNode *use_node, Target target) {
    const char *path = use_node->data.use_stmt.path;
    if (strncmp(path, "std::", 5) != 0) return;
    const char *rest = path + 5;
    int table_size = (int)(sizeof(std_use_table) / sizeof(std_use_table[0]));
    for (int i = 0; i < table_size; i++) {
        size_t klen = strlen(std_use_table[i].key);
        if (strncmp(rest, std_use_table[i].key, klen) != 0) continue;
        const char *after = rest + klen;
        if (*after != '\0' && strncmp(after, "::", 2) != 0) continue;
        if (!std_use_table[i].loaded) {
            std_use_table[i].loaded = 1;
            ensure_option_result_prelude();
            if (strstr(std_use_table[i].file, "hashset") && !vec_available) {
                vec_available = 1;
                inject_prelude(VEC_PRELUDE);
            }
            process_file(std_use_table[i].file, target);
        }
        // 'use std::io;' and 'use std::io::{self, ...};' make the module name usable as a path prefix.
        const char *alias = strrchr(std_use_table[i].key, ':');
        alias = alias ? alias + 1 : std_use_table[i].key;
        if (*after == '\0' || strstr(after, "self")) {
            if (strchr(std_use_table[i].key, ':') == NULL) type_checker_add_module_alias(alias);
        }
        return;
    }
    fprintf(stderr, "error: line %d: unsupported std path 'use %s'\n", use_node->line, path);
    exit(1);
}

static void process_file(const char *path, Target target) {
    //fprintf(stderr, "Processing file: %s\n", path);
    fflush(stderr);
    char *old_crate = current_crate_name;
    if (strstr(path, "/src/lib.rs")) {
        char *p = strdup(path);
        char *lib_rs = strstr(p, "/src/lib.rs");
        *lib_rs = '\0';
        char *last_slash = strrchr(p, '/');
        if (last_slash) current_crate_name = strdup(last_slash + 1);
        else current_crate_name = strdup(p);
        free(p);
    }

    FILE *f = fopen(path, "r");
    if (!f) {
        perror("fopen");
        return;
    }
    fseek(f, 0, SEEK_END);
    long len = ftell(f);
    fseek(f, 0, SEEK_SET);
    char *source = malloc(len + 1);
    if (!source) {
        perror("malloc");
        return;
    }
    fread(source, 1, len, f);
    source[len] = '\0';
    fclose(f);

    int old_source_is_std = current_source_is_std;
    current_source_is_std = current_crate_name && strcmp(current_crate_name, "std") == 0;

    maybe_inject_prelude(path, source);

    Lexer l;
    lexer_init(&l, source);
    Parser p;
    parser_init(&p, &l);

    while (p.current.type != TOKEN_EOF) {
        while (p.current.type == TOKEN_PUB)
            consume(&p, TOKEN_PUB);
        if (p.current.type == TOKEN_EOF) break;
        ASTNode *ast = NULL;
        if (p.current.type == TOKEN_STRUCT) ast = parse_struct(&p);
        else if (p.current.type == TOKEN_IMPL) ast = parse_impl(&p);
        else if (p.current.type == TOKEN_TRAIT) ast = parse_trait(&p);
        else if (p.current.type == TOKEN_USE) {
            ast = parse_use(&p);
            if (ast && ast->type == AST_USE) load_std_for_use(ast, target);
        } else if (p.current.type == TOKEN_MOD) {
            ast = parse_mod(&p);
            if (ast && ast->type == AST_MOD && ast->data.module.body == NULL) {
                char mod_path[1024];
                char *dir = dirname(strdup(path));
                snprintf(mod_path, sizeof(mod_path), "%s/%s.rs", dir, ast->data.module.name);
                FILE *mf = fopen(mod_path, "r");
                if (!mf) {
                    snprintf(mod_path, sizeof(mod_path), "%s/%s/mod.rs", dir, ast->data.module.name);
                    mf = fopen(mod_path, "r");
                }
                if (mf) {
                    fclose(mf);
                    process_file(mod_path, target);
                }
                free(dir);
            }
        } else if (p.current.type == TOKEN_ENUM) ast = parse_enum(&p);
        else if (p.current.type == TOKEN_TYPE) ast = parse_type_alias(&p);
        else if (p.current.type == TOKEN_CONST) ast = parse_const(&p);
        else if (p.current.type == TOKEN_MACRO_RULES) ast = parse_macro_rules(&p);
        else if (p.current.type == TOKEN_FN) ast = parse_function(&p);
        else if (p.current.type == TOKEN_EXTERN) {
            if (p.next.type == TOKEN_CRATE) {
                ast = parse_extern_crate(&p);
                if (ast && ast->type == AST_EXTERN_CRATE) {
                    if (strcmp(ast->data.extern_crate.name, "std") == 0) process_file("std/src/lib.rs", target);
                    else {
                        int found = 0;
                        for (int i = 0; i < lib_path_count; i++) {
                            char crate_path[1024];
                            snprintf(crate_path, sizeof(crate_path), "%s/%s/src/lib.rs", lib_paths[i],
                                     ast->data.extern_crate.name);
                            FILE *cf = fopen(crate_path, "r");
                            if (cf) {
                                fclose(cf);
                                process_file(crate_path, target);
                                found = 1;
                                break;
                            }
                            snprintf(crate_path, sizeof(crate_path), "%s/%s.rs", lib_paths[i],
                                     ast->data.extern_crate.name);
                            cf = fopen(crate_path, "r");
                            if (cf) {
                                fclose(cf);
                                process_file(crate_path, target);
                                found = 1;
                                break;
                            }
                        }
                        if (!found) fprintf(stderr, "Error: Could not find crate '%s' in any library path.\n",
                                            ast->data.extern_crate.name);
                    }
                }
            } else ast = parse_extern_block(&p);
        } else if (p.current.type == TOKEN_SEMICOLON) {
            consume(&p, TOKEN_SEMICOLON);
            continue;
        } else {
            p.current = p.next;
            p.next = lexer_next_token(p.lexer);
            continue;
        }
        if (ast) {
            add_node(ast);
        }
    }
    free(source);
    current_source_is_std = old_source_is_std;
    current_crate_name = old_crate;
}
