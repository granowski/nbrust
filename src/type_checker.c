#include "type_checker.h"
#include "types.h"
#include <ctype.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static SymbolTable *current_table = NULL;
static Type *tc_self_type = NULL;
static const char *tc_generic_stack[128];
static int tc_generic_top = 0;

static char *tc_module_aliases[32];
static int tc_module_alias_count = 0;

// Records a module name made visible by a 'use' line (for example 'io' from 'use std::io;').
void type_checker_add_module_alias(const char *name) {
    for (int i = 0; i < tc_module_alias_count; i++) {
        if (strcmp(tc_module_aliases[i], name) == 0) return;
    }
    if (tc_module_alias_count < 32) tc_module_aliases[tc_module_alias_count++] = strdup(name);
}

// Returns the length of the module alias prefix ('io::') of a path, or 0 when it has none.
static size_t tc_module_alias_prefix(const char *path) {
    for (int i = 0; i < tc_module_alias_count; i++) {
        size_t n = strlen(tc_module_aliases[i]);
        if (strncmp(path, tc_module_aliases[i], n) == 0 && path[n] == ':' && path[n + 1] == ':') return n + 2;
    }
    return 0;
}

static void tc_fail(int line, const char *fmt, ...) {
    va_list ap;
    va_start(ap, fmt);
    fprintf(stderr, "type error: line %d: ", line);
    vfprintf(stderr, fmt, ap);
    fprintf(stderr, "\n");
    va_end(ap);
    exit(1);
}

static int tc_push_generics(char **names, int count) {
    int old = tc_generic_top;
    for (int i = 0; i < count && tc_generic_top < 128; i++) tc_generic_stack[tc_generic_top++] = names[i];
    return old;
}

static int tc_is_generic_name(const char *name) {
    for (int i = 0; i < tc_generic_top; i++) {
        if (tc_generic_stack[i] && strcmp(tc_generic_stack[i], name) == 0) return 1;
    }
    return 0;
}

static Type *parse_type_string(const char *type_name, int line) {
    if (!type_name) tc_fail(line, "missing type name");
    if (strcmp(type_name, "Self") == 0) {
        if (!tc_self_type) tc_fail(line, "'Self' used outside of an impl block");
        return tc_self_type;
    }
    if (strncmp(type_name, "mut Self", 8) == 0 && type_name[8] == '\0') {
        if (!tc_self_type) tc_fail(line, "'Self' used outside of an impl block");
        return tc_self_type;
    }
    if (strcmp(type_name, "f32") == 0) return type_primitive(PRIM_F32);
    if (strcmp(type_name, "f64") == 0) return type_primitive(PRIM_F64);
    if (strcmp(type_name, "i16") == 0) return type_primitive(PRIM_I16);
    if (strcmp(type_name, "u16") == 0) return type_primitive(PRIM_U16);
    if (strcmp(type_name, "()") == 0 || strcmp(type_name, "nb_unit") == 0) return type_primitive(PRIM_VOID);
    if (strcmp(type_name, "i32") == 0 || strcmp(type_name, "int") == 0) return type_primitive(PRIM_I32);
    if (strcmp(type_name, "i64") == 0 || strcmp(type_name, "long long") == 0) return type_primitive(PRIM_I64);
    if (strcmp(type_name, "u32") == 0 || strcmp(type_name, "unsigned int") == 0) return type_primitive(PRIM_U32);
    if (strcmp(type_name, "u64") == 0 || strcmp(type_name, "unsigned long long") == 0) return type_primitive(PRIM_U64);
    if (strcmp(type_name, "usize") == 0 || strcmp(type_name, "size_t") == 0) return type_primitive(PRIM_USIZE);
    if (strcmp(type_name, "isize") == 0 || strcmp(type_name, "ssize_t") == 0) return type_primitive(PRIM_ISIZE);
    if (strcmp(type_name, "i8") == 0) return type_primitive(PRIM_I8);
    if (strcmp(type_name, "char") == 0) return type_primitive(PRIM_CHAR);
    if (strcmp(type_name, "u8") == 0 || strcmp(type_name, "unsigned char") == 0) return type_primitive(PRIM_U8);
    if (strcmp(type_name, "bool") == 0) return type_primitive(PRIM_BOOL);
    if (strcmp(type_name, "&str") == 0) return type_primitive(PRIM_STR);
    if (strcmp(type_name, "void") == 0) return type_primitive(PRIM_VOID);
    
    if (type_name[0] == '&') {
        int is_mut = (strncmp(type_name + 1, "mut ", 4) == 0);
        return type_reference(parse_type_string(type_name + 1 + (is_mut ? 4 : 0), line), is_mut);
    }
    
    if (type_name[0] == '*') {
        int is_mut = (strncmp(type_name + 1, "mut ", 4) == 0);
        return type_pointer(parse_type_string(type_name + 1 + (is_mut ? 4 : (strncmp(type_name+1, "const ", 6) == 0 ? 6 : 0)), line), is_mut);
    }

    // C-style spellings produced by the parser: 'const char*' is a pointer to C char, 'X*' a pointer to X, 'X[]' a slice passed as a pointer to X.
    size_t tlen = strlen(type_name);
    if (strcmp(type_name, "const char*") == 0) return type_pointer(type_primitive(PRIM_I8), 0);
    if (tlen > 1 && type_name[tlen - 1] == '*') {
        char *inner = strndup(type_name, tlen - 1);
        int is_const = strncmp(inner, "const ", 6) == 0;
        Type *inner_t = parse_type_string(inner + (is_const ? 6 : 0), line);
        free(inner);
        return type_pointer(inner_t, !is_const);
    }
    if (type_name[0] == '[' && type_name[tlen - 1] == ']') {
        // '[T]' is a slice and '[T; N]' is an array. Find the top-level ';' that separates the element type from the length.
        char *body = strndup(type_name + 1, tlen - 2);
        int depth = 0;
        char *semi = NULL;
        for (char *c = body; *c; c++) {
            if (*c == '[' || *c == '<' || *c == '(') depth++;
            else if (*c == ']' || *c == '>' || *c == ')') depth--;
            else if (*c == ';' && depth == 0) semi = c;
        }
        Type *result_t;
        if (semi) {
            *semi = '\0';
            char *len_text = semi + 1;
            while (*len_text == ' ') len_text++;
            char *end = NULL;
            long length = strtol(len_text, &end, 10);
            if (end == len_text || *end != '\0' || length < 0) {
                tc_fail(line, "array length '%s' must be an integer literal", len_text);
            }
            result_t = type_array(parse_type_string(body, line), (int)length);
        } else {
            result_t = type_slice(parse_type_string(body, line));
        }
        free(body);
        return result_t;
    }

    if (tc_is_generic_name(type_name)) return type_generic(type_name);

    // A generic type applied to arguments, such as 'Vec<T>' or 'Option<char>'.
    const char *lt = strchr(type_name, '<');
    if (lt && type_name[tlen - 1] == '>') {
        char *base = strndup(type_name, (size_t)(lt - type_name));
        Symbol *base_sym = symbol_table_lookup(current_table, base);
        if (!base_sym || !base_sym->type) tc_fail(line, "unknown generic type '%s' in '%s'", base, type_name);
        free(base);
        // If any argument names a generic parameter in scope, the instance is only known after specialization.
        const char *c = lt + 1;
        while (*c) {
            if (isalpha((unsigned char)*c) || *c == '_') {
                const char *start = c;
                while (isalnum((unsigned char)*c) || *c == '_') c++;
                char *ident = strndup(start, (size_t)(c - start));
                int is_param = tc_is_generic_name(ident);
                free(ident);
                if (is_param) return type_generic(type_name);
            } else {
                c++;
            }
        }
        // Concrete arguments: the specialized type is registered under its mangled name ('Vec<i32>' -> 'Vec_i32').
        char *mangled = strdup(type_name);
        char *w = mangled;
        for (const char *r = type_name; *r; r++) {
            if (*r == '<' || *r == ',') *w++ = '_';
            else if (*r == '>' || *r == ' ') continue;
            else *w++ = *r;
        }
        *w = '\0';
        Symbol *spec = symbol_table_lookup(current_table, mangled);
        if (spec && spec->type) {
            free(mangled);
            return spec->type;
        }
        tc_fail(line, "no specialization '%s' found for type '%s'", mangled, type_name);
    }

    // Check symbol table for structs/enums
    Symbol *s = symbol_table_lookup(current_table, type_name);
    if (s && s->type) return s->type;

    tc_fail(line, "unknown type '%s'", type_name);
    return NULL;
}

// A missing return type means the function returns unit, per the Rust language rules.
static Type *parse_return_type(const char *type_name, int line) {
    if (!type_name) return type_primitive(PRIM_VOID);
    return parse_type_string(type_name, line);
}

// Payload types of enum variants, keyed by "<Enum>_<Variant>". The type strings are parsed when a pattern is bound.
typedef struct {
    char *enum_name;
    char *variant;
    char **payload_types;
    int payload_count;
    char **generics;
    int generic_count;
} TcVariant;

static TcVariant *tc_variants = NULL;
static int tc_variant_count = 0;
static int tc_variant_cap = 0;

static void tc_register_variant(ASTNode *enum_node, ASTNode *variant) {
    for (int i = 0; i < tc_variant_count; i++) {
        if (strcmp(tc_variants[i].enum_name, enum_node->data.enum_decl.name) == 0 &&
            strcmp(tc_variants[i].variant, variant->data.enum_variant.name) == 0) return;
    }
    if (tc_variant_count >= tc_variant_cap) {
        tc_variant_cap = tc_variant_cap ? tc_variant_cap * 2 : 64;
        tc_variants = realloc(tc_variants, sizeof(TcVariant) * tc_variant_cap);
    }
    TcVariant *v = &tc_variants[tc_variant_count++];
    v->enum_name = strdup(enum_node->data.enum_decl.name);
    v->variant = strdup(variant->data.enum_variant.name);
    int n = variant->data.enum_variant.field_count;
    v->payload_count = n;
    v->payload_types = n ? malloc(sizeof(char *) * n) : NULL;
    for (int i = 0; i < n; i++) {
        const char *tn = variant->data.enum_variant.fields[i]->data.param.type_name;
        v->payload_types[i] = tn ? strdup(tn) : NULL;
    }
    int g = enum_node->data.enum_decl.generic_param_count;
    v->generic_count = g;
    v->generics = g ? malloc(sizeof(char *) * g) : NULL;
    for (int i = 0; i < g; i++) v->generics[i] = strdup(enum_node->data.enum_decl.generic_params[i]);
}

// Finds the variant that a pattern name refers to. The name is either '<Enum>_<Variant>' or ends in '_<Variant>'
// (for example 'Result_Ok' matched against the specialized enum 'Result_i32_Refstr').
static TcVariant *tc_find_variant(const char *enum_name, const char *pattern_name) {
    size_t elen = strlen(enum_name);
    size_t plen = strlen(pattern_name);
    TcVariant *best = NULL;
    size_t best_len = 0;
    for (int i = 0; i < tc_variant_count; i++) {
        TcVariant *v = &tc_variants[i];
        if (strcmp(v->enum_name, enum_name) != 0) continue;
        size_t vlen = strlen(v->variant);
        int match = 0;
        if (plen == elen + 1 + vlen && strncmp(pattern_name, enum_name, elen) == 0 && pattern_name[elen] == '_' &&
            strcmp(pattern_name + elen + 1, v->variant) == 0) match = 1;
        else if (strcmp(pattern_name, v->variant) == 0) match = 1;
        else if (plen > vlen + 1 && strcmp(pattern_name + plen - vlen, v->variant) == 0 && pattern_name[plen - vlen - 1] == '_') match = 1;
        if (match && vlen >= best_len) {
            best = v;
            best_len = vlen;
        }
    }
    return best;
}

static Type *tc_variant_payload_type(TcVariant *v, int index, int line) {
    if (index >= v->payload_count || !v->payload_types[index]) {
        tc_fail(line, "variant '%s::%s' has no payload at position %d", v->enum_name, v->variant, index);
    }
    int old = tc_push_generics(v->generics, v->generic_count);
    Type *t = parse_type_string(v->payload_types[index], line);
    tc_generic_top = old;
    return t;
}

// Gives every name bound by 'pat' a type, derived from the type 't' of the value it is matched against.
// Binding through a reference yields a reference to the payload, as in Rust's default binding modes.
static void bind_pattern(ASTNode *pat, Type *t, int line) {
    if (!pat) return;
    int by_ref = 0;
    int ref_mut = 0;
    Type *value_t = t;
    while (value_t && value_t->kind == TYPE_REFERENCE) {
        by_ref = 1;
        ref_mut = value_t->data.reference.is_mut;
        value_t = value_t->data.reference.inner;
    }
    switch (pat->type) {
        case AST_IDENT: {
            const char *name = pat->data.ident.name;
            if (!name || strcmp(name, "_") == 0) return;
            // Capitalized names are variants or constants, not new bindings.
            if (isupper((unsigned char)name[0])) return;
            symbol_table_insert(current_table, name, t);
            return;
        }
        case AST_PATTERN: {
            for (int i = 0; i < pat->data.pattern.or_pattern_count; i++) bind_pattern(pat->data.pattern.or_patterns[i], t, line);
            return;
        }
        case AST_UNOP: {
            if (!pat->data.unop.op || strcmp(pat->data.unop.op, "&") != 0) {
                tc_fail(pat->line ? pat->line : line, "unsupported unary operator in pattern");
            }
            if (t->kind != TYPE_REFERENCE && t->kind != TYPE_POINTER) {
                tc_fail(pat->line ? pat->line : line, "reference pattern '&' used on a value of type %s", type_to_string(t));
            }
            Type *inner = t->kind == TYPE_REFERENCE ? t->data.reference.inner : t->data.pointer.inner;
            bind_pattern(pat->data.unop.expr, inner, line);
            return;
        }
        case AST_CALL: {
            int pline = pat->line ? pat->line : line;
            if (!value_t || value_t->kind != TYPE_ENUM) {
                tc_fail(pline, "pattern '%s(...)' used on a value of type %s, which is not an enum",
                        pat->data.call.name, t ? type_to_string(t) : "<unknown>");
            }
            TcVariant *v = tc_find_variant(value_t->data.enum_type.name, pat->data.call.name);
            if (!v) tc_fail(pline, "enum '%s' has no variant matching pattern '%s'", value_t->data.enum_type.name, pat->data.call.name);
            if (pat->data.call.arg_count != v->payload_count) {
                tc_fail(pline, "pattern '%s' has %d fields but the variant has %d", pat->data.call.name, pat->data.call.arg_count, v->payload_count);
            }
            for (int i = 0; i < pat->data.call.arg_count; i++) {
                Type *pt = tc_variant_payload_type(v, i, pline);
                if (by_ref) pt = type_reference(pt, ref_mut);
                bind_pattern(pat->data.call.args[i], pt, pline);
            }
            return;
        }
        case AST_TUPLE: {
            if (pat->data.tuple.count == 0) return;
            tc_fail(pat->line ? pat->line : line, "tuple patterns are not supported yet");
            return;
        }
        case AST_LITERAL:
        case AST_STRING_LITERAL:
        case AST_CHAR_LITERAL:
        case AST_BOOL_LITERAL:
            return;
        default:
            tc_fail(pat->line ? pat->line : line, "unsupported pattern form (node kind %d)", (int)pat->type);
    }
}

static Type *literal_type(ASTNode *node) {
    const char *v = node->data.literal.value;
    if (!v || !*v) tc_fail(node->line, "literal has no value");
    const char *d = v;
    if (*d == '-') d++;
    if (!isdigit((unsigned char)*d)) tc_fail(node->line, "cannot determine the type of literal '%s'", v);
    static const struct { const char *suffix; PrimitiveType prim; } suffixes[] = {
        {"usize", PRIM_USIZE}, {"isize", PRIM_ISIZE}, {"i32", PRIM_I32}, {"i64", PRIM_I64},
        {"u32", PRIM_U32}, {"u64", PRIM_U64}, {"i16", PRIM_I16}, {"u16", PRIM_U16},
        {"i8", PRIM_I8}, {"u8", PRIM_U8}, {"f32", PRIM_F32}, {"f64", PRIM_F64}
    };
    size_t len = strlen(v);
    for (size_t i = 0; i < sizeof(suffixes) / sizeof(suffixes[0]); i++) {
        size_t sl = strlen(suffixes[i].suffix);
        if (len > sl && strcmp(v + len - sl, suffixes[i].suffix) == 0) return type_primitive(suffixes[i].prim);
    }
    // Unsuffixed literals use the Rust defaults: f64 for floats, i32 for integers.
    if (strchr(v, '.')) return type_primitive(PRIM_F64);
    return type_primitive(PRIM_I32);
}

static Type *check_node(ASTNode *node);

// Returns the unsuffixed numeric literal that ends a branch, or NULL.
static ASTNode *tail_literal(ASTNode *node) {
    while (node && node->type == AST_BLOCK && node->data.block.count > 0) node = node->data.block.statements[node->data.block.count - 1];
    if (node && node->type == AST_LITERAL && node->data.literal.value) {
        size_t n = strlen(node->data.literal.value);
        if (n > 0 && isdigit((unsigned char)node->data.literal.value[n - 1])) return node;
    }
    return NULL;
}

// An array may be used where a slice is expected, and a reference to an array where a reference to a slice is expected.
static int type_assignable(Type *expected, Type *actual) {
    if (!expected || !actual) return 0;
    if (type_equals(expected, actual)) return 1;
    if (expected->kind == TYPE_SLICE && actual->kind == TYPE_ARRAY) {
        return type_equals(expected->data.slice.inner, actual->data.array.inner);
    }
    if (expected->kind == TYPE_REFERENCE && actual->kind == TYPE_REFERENCE) {
        return type_assignable(expected->data.reference.inner, actual->data.reference.inner);
    }
    return 0;
}

static int is_numeric_type(Type *t) {
    return t && t->kind == TYPE_PRIMITIVE && t->data.primitive != PRIM_BOOL && t->data.primitive != PRIM_STR &&
           t->data.primitive != PRIM_VOID && t->data.primitive != PRIM_CHAR;
}

// Registers a struct or enum name so other declarations can refer to it before its body is checked.
void type_checker_declare(ASTNode *node) {
    if (!node || !current_table) return;
    if (node->type == AST_STRUCT_DECL) {
        symbol_table_insert(current_table, node->data.struct_decl.name, type_struct(node->data.struct_decl.name));
    } else if (node->type == AST_ENUM_DECL) {
        symbol_table_insert(current_table, node->data.enum_decl.name, type_enum(node->data.enum_decl.name));
        // Variants are needed to type pattern bindings in function bodies that are checked before the enum itself is.
        for (int i = 0; i < node->data.enum_decl.variant_count; i++) tc_register_variant(node, node->data.enum_decl.variants[i]);
    }
}

// Registers the signature of a specialized function so calls and method calls can resolve it before its body is checked.
void type_checker_declare_function(ASTNode *node) {
    if (!node || !current_table || node->type != AST_FUNC || !node->data.func.name) return;
    if (node->data.func.generic_param_count > 0) return;
    Type *ret_t = parse_return_type(node->data.func.return_type, node->line);
    int pc = node->data.func.param_count;
    Type **params = pc ? malloc(sizeof(Type *) * pc) : NULL;
    for (int i = 0; i < pc; i++) params[i] = parse_type_string(node->data.func.params[i]->data.param.type_name, node->line);
    symbol_table_insert(current_table, node->data.func.name, type_function(ret_t, params, pc));
}

static Type *check_node(ASTNode *node) {
    if (!node) return type_primitive(PRIM_VOID);
//    fprintf(stderr, "DEBUG: check_node type=%d at line %d\n", node->type, node->line);
    
    Type *result = type_primitive(PRIM_VOID);
    switch (node->type) {
        case AST_LITERAL:
            result = literal_type(node);
            break;
        case AST_BOOL_LITERAL:
            result = type_primitive(PRIM_BOOL);
            break;
        case AST_CHAR_LITERAL:
            result = type_primitive(PRIM_CHAR);
            break;
        case AST_STRING_LITERAL:
            result = type_primitive(PRIM_STR);
            break;
        case AST_IDENT: {
            if (strcmp(node->data.ident.name, "self") == 0) {
                Symbol *s = symbol_table_lookup(current_table, "self");
                if (s) {
                    result = s->type;
                    node->resolved_type = result;
                    break;
                }
            }
            if (strcmp(node->data.ident.name, "Self") == 0) {
                SymbolTable *curr = current_table;
                while (curr && curr->is_block) curr = curr->parent;
                if (curr && curr->name) {
                     result = type_struct(curr->name);
                     node->resolved_type = result;
                     break;
                }
            }
            Symbol *s = symbol_table_lookup_path(current_table, node->data.ident.name);
            if (!s) {
                // Try replacing Message::Quit with Message_Quit for lookup
                char *alt_name = strdup(node->data.ident.name);
                char *p = alt_name;
                while (*p) { if (*p == ':' && *(p+1) == ':') { *p = '_'; memmove(p+1, p+2, strlen(p+2)+1); } p++; }
                s = symbol_table_lookup_path(current_table, alt_name);
                if (!s) s = symbol_table_lookup(current_table, alt_name);
                free(alt_name);
            }
            if (!s) {
                // If not found as a path, try simple lookup (standard behavior for local variables)
                s = symbol_table_lookup(current_table, node->data.ident.name);
            }
            if (!s) {
                // Try global table as last resort
                SymbolTable *t = current_table;
                while (t->parent) t = t->parent;
                s = symbol_table_lookup(t, node->data.ident.name);
            }
            if (!s) {
                // Unit variant path such as Option::None resolves to its enum
                char *sep = strstr(node->data.ident.name, "::");
                if (sep) {
                    char *prefix = strndup(node->data.ident.name, sep - node->data.ident.name);
                    Symbol *es = symbol_table_lookup(current_table, prefix);
                    if (es && es->type && es->type->kind == TYPE_ENUM) s = es;
                    free(prefix);
                }
            }
            if (!s && (strcmp(node->data.ident.name, "None") == 0 || strcmp(node->data.ident.name, "Some") == 0)) {
                Symbol *os = symbol_table_lookup(current_table, "Option");
                if (os && os->type && os->type->kind == TYPE_ENUM) s = os;
            }
            if (!s || !s->type) {
                tc_fail(node->line, "unresolved identifier '%s'", node->data.ident.name);
            }
            result = s->type;
            node->resolved_type = result;
            break;
        }
        case AST_VAR_DECL: {
            Type *t = NULL;
            if (node->data.var_decl.type_name) {
                char *tname = node->data.var_decl.type_name;
                if (strcmp(tname, "int") == 0) t = type_primitive(PRIM_I32);
                else if (strcmp(tname, "i32") == 0) t = type_primitive(PRIM_I32);
                else if (strcmp(tname, "i64") == 0) t = type_primitive(PRIM_I64);
                else if (strcmp(tname, "u32") == 0) t = type_primitive(PRIM_U32);
                else if (strcmp(tname, "u64") == 0) t = type_primitive(PRIM_U64);
                else if (strcmp(tname, "usize") == 0) t = type_primitive(PRIM_USIZE);
                else if (strcmp(tname, "char") == 0) t = type_primitive(PRIM_CHAR);
                else if (strcmp(tname, "bool") == 0) t = type_primitive(PRIM_BOOL);
                else t = parse_type_string(tname, node->line);
            }
            if (node->data.var_decl.init) {
                Type *init_t = check_node(node->data.var_decl.init);
                // An explicit annotation wins; without one the type comes from the initializer.
                int annotated = t != NULL;
                if (!t) t = init_t;

                // If t is Result<i32, &str> and init_t is Result_int_Refstr, use the specialized type
                if (t && init_t && (t->kind == TYPE_ENUM || t->kind == TYPE_STRUCT) && init_t->kind == TYPE_STRUCT && !(annotated && t->kind == TYPE_STRUCT)) {
                    const char *target_name = (t->kind == TYPE_ENUM) ? t->data.enum_type.name : t->data.struct_type.name;
                    if (target_name && strstr(init_t->data.struct_type.name, target_name)) {
                        t = init_t;
                    }
                }
            }
            if (!t || t->kind == TYPE_UNKNOWN) {
                tc_fail(node->line, "cannot determine the type of variable '%s'", node->data.var_decl.name);
            }
            symbol_table_insert(current_table, node->data.var_decl.name, t);
            result = t;
            node->resolved_type = t;
            // Ensure initializer also knows the type if it's a call
            if (node->data.var_decl.init) {
                node->data.var_decl.init->resolved_type = t;
            }
            break;
        }
        case AST_IMPL: {
            const char *struct_name = node->data.impl_block.struct_name;
            Symbol *struct_sym = symbol_table_lookup(current_table, struct_name);
            SymbolTable *impl_scope;
            
            if (!struct_sym || !struct_sym->type) {
                tc_fail(node->line, "impl for unknown type '%s'", struct_name);
            }
            if (!struct_sym->scope) {
                struct_sym->scope = symbol_table_new(current_table, struct_name);
            }
            impl_scope = struct_sym->scope;

            SymbolTable *old_table = current_table;
            Type *old_self_type = tc_self_type;
            int old_generic_top = tc_push_generics(node->data.impl_block.generic_params, node->data.impl_block.generic_param_count);
            tc_self_type = struct_sym->type;
            current_table = impl_scope;
            for (int i = 0; i < node->data.impl_block.method_count; i++) {
                ASTNode *method = node->data.impl_block.methods[i];
                if (method->type == AST_FUNC) {
                    // Pre-register method in impl scope
                    int method_generic_top = tc_push_generics(method->data.func.generic_params, method->data.func.generic_param_count);
                    Type *ret_t = parse_return_type(method->data.func.return_type, method->line);
                    // Methods that take self record their parameter types so a call can tell how self is passed.
                    Type **mparams = NULL;
                    int mparam_count = 0;
                    if (method->data.func.param_count > 0 && method->data.func.params[0]->data.param.name &&
                        strcmp(method->data.func.params[0]->data.param.name, "self") == 0) {
                        mparam_count = method->data.func.param_count;
                        mparams = malloc(sizeof(Type *) * mparam_count);
                        for (int j = 0; j < mparam_count; j++) {
                            mparams[j] = parse_type_string(method->data.func.params[j]->data.param.type_name, method->line);
                        }
                    }
                    tc_generic_top = method_generic_top;
                    Type *func_t = type_function(ret_t, mparams, mparam_count);
                    symbol_table_insert(impl_scope, method->data.func.name, func_t);
                    method->resolved_type = func_t;
                }
            }
            // Bodies of generic impls are checked in their specialized copies, where the type arguments are concrete.
            int check_bodies = node->data.impl_block.generic_param_count == 0;
            for (int i = 0; check_bodies && i < node->data.impl_block.method_count; i++) {
                ASTNode *method = node->data.impl_block.methods[i];
                if (method->type == AST_FUNC) {
                    SymbolTable *method_scope = symbol_table_new(current_table, method->data.func.name);
                    method_scope->is_block = 1; // It is a block scope for Self lookup
                    method->scope = method_scope;
                    SymbolTable *prev_table = current_table;
                    current_table = method_scope;
                    int method_generic_top = tc_push_generics(method->data.func.generic_params, method->data.func.generic_param_count);
                    
                    for (int j = 0; j < method->data.func.param_count; j++) {
                        ASTNode *param = method->data.func.params[j];
                        if (param->type == AST_PARAM) {
                            Type *pt = parse_type_string(param->data.param.type_name, method->line);
                            symbol_table_insert(current_table, param->data.param.name, pt);
                            param->resolved_type = pt;
                        }
                    }
                    
                    check_node(method->data.func.body);
                    tc_generic_top = method_generic_top;
                    current_table = prev_table;
                }
            }
            current_table = old_table;
            tc_self_type = old_self_type;
            tc_generic_top = old_generic_top;
            result = type_primitive(PRIM_VOID);
            break;
        }
        case AST_FUNC: {
            Type *old_self_type = tc_self_type;
            int old_generic_top = tc_push_generics(node->data.func.generic_params, node->data.func.generic_param_count);
            const char *self_owner = (current_table && !current_table->is_block) ? current_table->name : NULL;
            if (self_owner) {
                Symbol *owner_sym = symbol_table_lookup(current_table, self_owner);
                if (owner_sym && owner_sym->type && (owner_sym->type->kind == TYPE_STRUCT || owner_sym->type->kind == TYPE_ENUM)) {
                    tc_self_type = owner_sym->type;
                }
            }
            Type *ret_t = parse_return_type(node->data.func.return_type, node->line);
            Type **params = malloc(sizeof(Type*) * node->data.func.param_count);
            for (int i = 0; i < node->data.func.param_count; i++) {
                const char *ptn = node->data.func.params[i]->data.param.type_name;
                params[i] = parse_type_string(ptn, node->line);
                node->data.func.params[i]->resolved_type = params[i];
            }
            Type *func_t = type_function(ret_t, params, node->data.func.param_count);
            symbol_table_insert(current_table, node->data.func.name, func_t);
            node->resolved_type = func_t;

            SymbolTable *old_table = current_table;
            current_table = symbol_table_new(old_table, node->data.func.name);
            node->scope = current_table;
            for (int i = 0; i < node->data.func.param_count; i++) {
                symbol_table_insert(current_table, node->data.func.params[i]->data.param.name, params[i]);
            }
            check_node(node->data.func.body);
            current_table = old_table;
            tc_self_type = old_self_type;
            tc_generic_top = old_generic_top;
            result = func_t;
            break;
        }
        case AST_BLOCK: {
            SymbolTable *old_table = current_table;
            current_table = symbol_table_new(old_table, "block");
            current_table->is_block = 1; // Mark as block scope
            node->scope = current_table;
            Type *last_type = type_primitive(PRIM_VOID);
            for (int i = 0; i < node->data.block.count; i++) {
                last_type = check_node(node->data.block.statements[i]);
            }
            node->resolved_type = last_type;
            current_table = old_table; 
            result = last_type;
            break;
        }
        case AST_IF: {
            check_node(node->data.if_stmt.condition);
            Type *then_t = check_node(node->data.if_stmt.then_branch);
            if (node->data.if_stmt.else_branch) {
                Type *else_t = check_node(node->data.if_stmt.else_branch);
                // An unsuffixed literal ending one branch takes the numeric type of the other branch.
                ASTNode *then_lit = tail_literal(node->data.if_stmt.then_branch);
                ASTNode *else_lit = tail_literal(node->data.if_stmt.else_branch);
                if (then_lit && !else_lit && is_numeric_type(else_t) && is_numeric_type(then_t)) {
                    then_lit->resolved_type = else_t;
                    then_t = else_t;
                } else if (else_lit && !then_lit && is_numeric_type(then_t) && is_numeric_type(else_t)) {
                    else_lit->resolved_type = then_t;
                    else_t = then_t;
                }
                if (then_t && else_t && then_t->kind != TYPE_UNKNOWN && else_t->kind != TYPE_UNKNOWN &&
                    !(then_t->kind == TYPE_PRIMITIVE && then_t->data.primitive == PRIM_VOID) &&
                    !(else_t->kind == TYPE_PRIMITIVE && else_t->data.primitive == PRIM_VOID) &&
                    !type_equals(then_t, else_t)) {
                    tc_fail(node->line, "if/else branches have incompatible types %s and %s",
                            type_to_string(then_t), type_to_string(else_t));
                }
                result = then_t;
            } else {
                result = type_primitive(PRIM_VOID);
            }
            break;
        }
        case AST_WHILE: {
            check_node(node->data.while_loop.condition);
            check_node(node->data.while_loop.body);
            result = type_primitive(PRIM_VOID);
            break;
        }
        case AST_FOR_STMT: {
            ASTNode *iterable = node->data.for_loop.iterable;
            Type *iter_t = check_node(iterable);
            if (!iterable || iterable->type != AST_BINOP || !iterable->data.binop.op ||
                (strcmp(iterable->data.binop.op, "..") != 0 && strcmp(iterable->data.binop.op, "..=") != 0)) {
                tc_fail(node->line, "cannot determine the element type of the iterable in 'for %s' (only ranges are supported)",
                        node->data.for_loop.var_name ? node->data.for_loop.var_name : "_");
            }
            SymbolTable *old_table = current_table;
            current_table = symbol_table_new(old_table, "block");
            current_table->is_block = 1;
            if (node->data.for_loop.var_name) symbol_table_insert(current_table, node->data.for_loop.var_name, iter_t);
            check_node(node->data.for_loop.body);
            current_table = old_table;
            result = type_primitive(PRIM_VOID);
            break;
        }
        case AST_MATCH: {
            Type *scrutinee_t = check_node(node->data.match_stmt.expr);
            if (scrutinee_t && (!node->data.match_stmt.expr->resolved_type || node->data.match_stmt.expr->resolved_type->kind == TYPE_UNKNOWN)) {
                node->data.match_stmt.expr->resolved_type = scrutinee_t;
            }
            Type *arm_t = type_primitive(PRIM_VOID);
            for (int i = 0; i < node->data.match_stmt.arm_count; i++) {
                ASTNode *arm = node->data.match_stmt.arms[i];
                SymbolTable *saved_table = current_table;
                current_table = symbol_table_new(saved_table, "block");
                current_table->is_block = 1;
                if (arm->data.match_arm.or_patterns && arm->data.match_arm.or_pattern_count > 0) {
                    for (int k = 0; k < arm->data.match_arm.or_pattern_count; k++) {
                        bind_pattern(arm->data.match_arm.or_patterns[k], scrutinee_t, arm->line ? arm->line : node->line);
                    }
                } else {
                    bind_pattern(arm->data.match_arm.pattern, scrutinee_t, arm->line ? arm->line : node->line);
                }
                if (arm->data.match_arm.guard_expr) check_node(arm->data.match_arm.guard_expr);
                arm_t = check_node(arm->data.match_arm.body);
                current_table = saved_table;
            }
            result = arm_t;
            break;
        }
        case AST_BINOP: {
            Type *left_t = check_node(node->data.binop.left);
            Type *right_t = check_node(node->data.binop.right);
            const char *op = node->data.binop.op;
            if (!op) tc_fail(node->line, "binary expression has no operator");
            if (strcmp(op, "==") == 0 || strcmp(op, "!=") == 0 || strcmp(op, "<") == 0 ||
                strcmp(op, ">") == 0 || strcmp(op, "<=") == 0 || strcmp(op, ">=") == 0 ||
                strcmp(op, "&&") == 0 || strcmp(op, "||") == 0) {
                result = type_primitive(PRIM_BOOL);
            } else if (strcmp(op, "=") == 0 || strcmp(op, "+=") == 0 || strcmp(op, "-=") == 0 ||
                       strcmp(op, "*=") == 0 || strcmp(op, "/=") == 0 || strcmp(op, "%=") == 0) {
                result = type_primitive(PRIM_VOID);
            } else if (strcmp(op, "+") == 0 || strcmp(op, "-") == 0 || strcmp(op, "*") == 0 ||
                       strcmp(op, "/") == 0 || strcmp(op, "%") == 0 || strcmp(op, "&") == 0 ||
                       strcmp(op, "|") == 0 || strcmp(op, "^") == 0 || strcmp(op, "<<") == 0 ||
                       strcmp(op, ">>") == 0 || strcmp(op, "..") == 0 || strcmp(op, "..=") == 0) {
                // An unsuffixed literal takes its type from the other operand.
                if (node->data.binop.left->type == AST_LITERAL && node->data.binop.right->type != AST_LITERAL) result = right_t;
                else result = left_t;
            } else {
                tc_fail(node->line, "cannot determine the result type of operator '%s'", op);
            }
            break;
        }
        case AST_CALL: {
            size_t alias_len = tc_module_alias_prefix(node->data.call.name);
            if (alias_len > 0) {
                char *stripped = strdup(node->data.call.name + alias_len);
                free(node->data.call.name);
                node->data.call.name = stripped;
            }
            char *name = node->data.call.name;
            Symbol *s = symbol_table_lookup_path(current_table, name);
            Type *variant_enum = NULL;
            if (!s) {
                // Try replacing Point::new with Point_new for lookup
                char *alt_name = strdup(name);
                char *p = alt_name;
                while (*p) { if (*p == ':' && *(p+1) == ':') { *p = '_'; memmove(p+1, p+2, strlen(p+2)+1); } p++; }
                s = symbol_table_lookup_path(current_table, alt_name);
                if (!s) s = symbol_table_lookup(current_table, alt_name);
                
                // Try split Struct_method
                if (!s && strchr(alt_name, '_')) {
                     char *copy = strdup(alt_name);
                     char *underscore = strchr(copy, '_');
                     *underscore = '\0';
                     Symbol *ss = symbol_table_lookup(current_table, copy);
                     if (ss && ss->scope) {
                          s = symbol_table_lookup(ss->scope, underscore + 1);
                     }
                     if (!s && ss && ss->type && ss->type->kind == TYPE_ENUM) {
                          variant_enum = ss->type;
                     }
                     free(copy);
                }
                free(alt_name);
            }
            if (!s) {
                s = symbol_table_lookup(current_table, node->data.call.name);
            }
            if (s && s->type && s->type->kind == TYPE_ENUM) {
                result = s->type;
            } else if (!s && variant_enum) {
                result = variant_enum;
            } else if (!s || !s->type || s->type->kind != TYPE_FUNCTION) {
                tc_fail(node->line, "call to unresolved function '%s'", node->data.call.name);
            } else {
                result = s->type->data.function.return_type;
                // If it's a static method call Point::new or Point_new, the result should be Point
                char *name_copy = strdup(node->data.call.name);
                char *last_sep = strstr(name_copy, "::");
                if (!last_sep) last_sep = strchr(name_copy, '_');
                
                if (last_sep && last_sep > name_copy) {
                    *last_sep = '\0';
                    Symbol *ss = symbol_table_lookup(current_table, name_copy);
                    if (!ss) {
                         SymbolTable *t = current_table;
                         while (t->parent) t = t->parent;
                         ss = symbol_table_lookup(t, name_copy);
                    }
                    if (ss && ss->type && (ss->type->kind == TYPE_STRUCT || ss->type->kind == TYPE_ENUM)) {
                        result = ss->type;
                    }
                }
                free(name_copy);
            }
            for (int i = 0; i < node->data.call.arg_count; i++) check_node(node->data.call.args[i]);
            node->resolved_type = result;
            break;
        }
        case AST_RETURN: {
            if (node->data.ret_stmt.value) {
                result = check_node(node->data.ret_stmt.value);
                // Propagate return type to value if it's generic
                if (current_table->parent && current_table->parent->name) {
                     Symbol *fs = symbol_table_lookup(current_table->parent, current_table->name);
                     if (fs && fs->type->kind == TYPE_FUNCTION) {
                          Type *ret_t = fs->type->data.function.return_type;
                          node->data.ret_stmt.value->resolved_type = ret_t;
                     }
                }
            }
            else result = type_primitive(PRIM_VOID);
            break;
        }
        case AST_FIELD_ACCESS: {
            Type *recv_t = check_node(node->data.field_access.receiver);
            node->data.field_access.receiver->resolved_type = recv_t;
            Type *base_t = recv_t;
            if (base_t && base_t->kind == TYPE_REFERENCE) base_t = base_t->data.reference.inner;
            else if (base_t && base_t->kind == TYPE_POINTER) base_t = base_t->data.pointer.inner;
            result = NULL;
            if (base_t && base_t->kind == TYPE_STRUCT) {
                Symbol *s = symbol_table_lookup(current_table, base_t->data.struct_type.name);
                if (!s) {
                    SymbolTable *t = current_table;
                    while (t->parent) t = t->parent;
                    s = symbol_table_lookup(t, base_t->data.struct_type.name);
                }
                if (s && s->scope) {
                    Symbol *f = symbol_table_lookup(s->scope, node->data.field_access.field_name);
                    if (f && f->type) result = f->type;
                }
            }
            if (!result) {
                tc_fail(node->line, "cannot determine the type of field '%s' on type %s",
                        node->data.field_access.field_name, base_t ? type_to_string(base_t) : "<unknown>");
            }
            node->resolved_type = result;
            break;
        }
        case AST_METHOD_CALL: {
            Type *receiver_t = check_node(node->data.method_call.receiver);
            for (int ai = 0; ai < node->data.method_call.arg_count; ai++) check_node(node->data.method_call.args[ai]);
            // Ensure receiver IDENT has the same type
            node->data.method_call.receiver->resolved_type = receiver_t;
            Type *inner_t = receiver_t;
            if (receiver_t->kind == TYPE_REFERENCE) inner_t = receiver_t->data.reference.inner;
            else if (receiver_t->kind == TYPE_POINTER) inner_t = receiver_t->data.pointer.inner;
            
            result = NULL;
            if (inner_t && (inner_t->kind == TYPE_STRUCT || inner_t->kind == TYPE_ENUM)) {
                const char *owner_name = inner_t->kind == TYPE_STRUCT ? inner_t->data.struct_type.name : inner_t->data.enum_type.name;
                Symbol *s = symbol_table_lookup(current_table, owner_name);
                if (!s) {
                    // Try global table
                    SymbolTable *t = current_table;
                    while (t->parent) t = t->parent;
                    s = symbol_table_lookup(t, owner_name);
                }
                if (s && s->scope) {
                    const char *mname = node->data.method_call.method_name;
                    Symbol *m = symbol_table_lookup(s->scope, mname);
                    if (!m) {
                        // Monomorphization prefixes the call with the receiver type; impl methods are registered by their plain name.
                        size_t olen = strlen(owner_name);
                        if (strncmp(mname, owner_name, olen) == 0 && mname[olen] == '_') {
                            m = symbol_table_lookup(s->scope, mname + olen + 1);
                        }
                    }
                    if (m && m->type && m->type->kind == TYPE_FUNCTION) {
                        result = m->type->data.function.return_type;
                        if (m->type->data.function.param_count > 0) {
                            Type *self_t = m->type->data.function.params[0];
                            const char *plain = m->name;
                            size_t olen = strlen(owner_name);
                            int prefixed = strncmp(plain, owner_name, olen) == 0 && plain[olen] == '_';
                            char *full = malloc(olen + 1 + strlen(plain) + 1);
                            if (prefixed) strcpy(full, plain);
                            else sprintf(full, "%s_%s", owner_name, plain);
                            node->data.method_call.resolved_func = full;
                            node->data.method_call.self_by_ref = (self_t->kind == TYPE_REFERENCE || self_t->kind == TYPE_POINTER);
                        }
                    }
                }
                if (!result) {
                    // Methods of a specialized generic type are registered as free functions named '<Type>_<method>'.
                    const char *mname = node->data.method_call.method_name;
                    size_t owner_len = strlen(owner_name);
                    int already_prefixed = strncmp(mname, owner_name, owner_len) == 0 && mname[owner_len] == '_';
                    char *full = malloc(owner_len + 1 + strlen(mname) + 1);
                    if (already_prefixed) strcpy(full, mname);
                    else sprintf(full, "%s_%s", owner_name, mname);
                    Symbol *fs = symbol_table_lookup(current_table, full);
                    if (fs && fs->type && fs->type->kind == TYPE_FUNCTION) {
                        result = fs->type->data.function.return_type;
                        Type *self_t = fs->type->data.function.param_count > 0 ? fs->type->data.function.params[0] : NULL;
                        if (!self_t) tc_fail(node->line, "method '%s' has no self parameter", full);
                        node->data.method_call.resolved_func = full;
                        node->data.method_call.self_by_ref = (self_t->kind == TYPE_REFERENCE || self_t->kind == TYPE_POINTER);
                    } else {
                        free(full);
                    }
                }
            }
            if (!result) {
                tc_fail(node->line, "cannot resolve method '%s' on type %s",
                        node->data.method_call.method_name, type_to_string(receiver_t));
            }
            node->resolved_type = result;
            break;
        }
        case AST_MATCH_ARM: {
            // Check guard expression (must be bool)
            if (node->data.match_arm.guard_expr) {
                Type *guard_t = check_node(node->data.match_arm.guard_expr);
                if (!type_equals(guard_t, type_primitive(PRIM_BOOL))) {
                    tc_fail(node->line, "guard expression must be a boolean (got %s)",
                            type_to_string(guard_t));
                }
            }

            // Check range pattern (must be comparable types)
            if (node->data.match_arm.range_start && node->data.match_arm.range_end) {
                Type *start_t = check_node(node->data.match_arm.range_start);
                Type *end_t = check_node(node->data.match_arm.range_end);
                if (!type_equals(start_t, end_t)) {
                    tc_fail(node->line, "range bounds must have compatible types (%s vs %s)",
                            type_to_string(start_t), type_to_string(end_t));
                }
            }

            // Check or-patterns (all must have same type)
            if (node->data.match_arm.or_patterns && node->data.match_arm.or_pattern_count > 0) {
                Type *first_t = check_node(node->data.match_arm.or_patterns[0]);
                for (int i = 1; i < node->data.match_arm.or_pattern_count; i++) {
                    Type *t = check_node(node->data.match_arm.or_patterns[i]);
                    if (!type_equals(first_t, t)) {
                        tc_fail(node->line, "or-patterns must have compatible types (%s vs %s)",
                                type_to_string(first_t), type_to_string(t));
                    }
                }
            }

            // Check body expression
            result = check_node(node->data.match_arm.body);
            break;
        }
        case AST_STRUCT_DECL: {
            Type *t = type_struct(node->data.struct_decl.name);
            symbol_table_insert(current_table, node->data.struct_decl.name, t);
            node->resolved_type = t;
            
            // Add a scope for the struct to hold methods
            SymbolTable *struct_scope = symbol_table_new(current_table, node->data.struct_decl.name);
            Symbol *s = symbol_table_lookup(current_table, node->data.struct_decl.name);
            if (s) s->scope = struct_scope;
            int old_generic_top = tc_push_generics(node->data.struct_decl.generic_params, node->data.struct_decl.generic_param_count);
            for (int i = 0; i < node->data.struct_decl.field_count; i++) {
                ASTNode *field = node->data.struct_decl.fields[i];
                if (field && field->type == AST_PARAM && field->data.param.name) {
                    symbol_table_insert(struct_scope, field->data.param.name, parse_type_string(field->data.param.type_name, node->line));
                }
            }
            tc_generic_top = old_generic_top;

            result = type_primitive(PRIM_VOID);
            break;
        }
        case AST_STRUCT_INIT: {
            const char *sname = node->data.struct_init.struct_name;
            if (sname && strcmp(sname, "Self") == 0) {
                 SymbolTable *curr = current_table;
                 while (curr && curr->is_block) curr = curr->parent;
                 if (curr && curr->name) sname = curr->name;
            }
            Symbol *s = symbol_table_lookup(current_table, sname);
            if (!s) {
                // Try variant lookup Message::Move -> Message_Move
                char *alt_name = strdup(sname);
                char *p = alt_name;
                while (*p) { if (*p == ':' && *(p+1) == ':') { *p = '_'; memmove(p+1, p+2, strlen(p+2)+1); } p++; }
                s = symbol_table_lookup(current_table, alt_name);
                free(alt_name);
            }
            if (!s || !s->type) {
                tc_fail(node->line, "struct literal of unknown type '%s'", sname ? sname : "<unnamed>");
            }
            Type *t = s->type;
            for (int i = 0; i < node->data.struct_init.field_count; i++) {
                check_node(node->data.struct_init.fields[i]);
            }
            result = t;
            // Robustly set specialized name for generics
            char *type_str = (char *)type_to_string(t);
            if (t->kind == TYPE_STRUCT && strstr(type_str, "<")) {
                 char *lt = strchr(type_str, '<');
                 char *gt = strrchr(type_str, '>');
                 if (lt && gt) {
                      char *mangled = strdup(type_str);
                      char *mlt = strchr(mangled, '<');
                      char *mgt = strrchr(mangled, '>');
                      *mlt = '_'; *mgt = '\0';
                      // Align with C-style primitives
                      if (strstr(mangled, "_i32")) { /* already i32 */ }
                      else if (strstr(mangled, "_int")) { char *p = strstr(mangled, "_int"); strcpy(p, "_i32"); }
                      else if (strstr(mangled, "_i8")) { char *p = strstr(mangled, "_i8"); strcpy(p, "_char"); }
                      
                      if (node->data.struct_init.struct_name) free(node->data.struct_init.struct_name);
                      node->data.struct_init.struct_name = mangled;
                 }
            }
            break;
        }
        case AST_ENUM_DECL: {
            Type *t = type_enum(node->data.enum_decl.name);
            symbol_table_insert(current_table, node->data.enum_decl.name, t);
            
            // Register variants with prefix for flat lookup
            for (int i = 0; i < node->data.enum_decl.variant_count; i++) {
                ASTNode *variant = node->data.enum_decl.variants[i];
                char buf[256];
                snprintf(buf, sizeof(buf), "%s_%s", node->data.enum_decl.name, variant->data.enum_variant.name);
                symbol_table_insert(current_table, buf, t);
                tc_register_variant(node, variant);
            }
            node->resolved_type = t;
            
            // Create a scope for the enum to store its variants
            SymbolTable *enum_scope = symbol_table_new(current_table, node->data.enum_decl.name);
            Symbol *s = symbol_table_lookup(current_table, node->data.enum_decl.name);
            if (s) s->scope = enum_scope;
            
            for (int i = 0; i < node->data.enum_decl.variant_count; i++) {
                ASTNode *variant = node->data.enum_decl.variants[i];
                symbol_table_insert(enum_scope, variant->data.enum_variant.name, t);
            }
            
            result = type_primitive(PRIM_VOID);
            break;
        }
        case AST_TRAIT: {
            Type *t = type_trait(node->data.trait_decl.name);
            symbol_table_insert(current_table, node->data.trait_decl.name, t);
            result = type_primitive(PRIM_VOID);
            break;
        }
        case AST_UNOP: {
            if (strcmp(node->data.unop.op, "&") == 0) {
                 result = type_reference(check_node(node->data.unop.expr), 0);
            } else if (strcmp(node->data.unop.op, "&mut ") == 0) {
                 result = type_reference(check_node(node->data.unop.expr), 1);
            } else if (strcmp(node->data.unop.op, "*") == 0) {
                 Type *inner = check_node(node->data.unop.expr);
                 if (inner->kind == TYPE_POINTER) result = inner->data.pointer.inner;
                 else if (inner->kind == TYPE_REFERENCE) result = inner->data.reference.inner;
                 else tc_fail(node->line, "cannot dereference a value of type %s", type_to_string(inner));
            } else {
                result = check_node(node->data.unop.expr);
            }
            break;
        }
        case AST_MOD: {
            SymbolTable *old_table = current_table;
            SymbolTable *mod_table = symbol_table_new(old_table, node->data.module.name);
            symbol_table_insert_scope(old_table, node->data.module.name, mod_table);
            
            if (node->data.module.body) {
                current_table = mod_table;
                check_node(node->data.module.body);
                current_table = old_table;
            }
            result = type_primitive(PRIM_VOID);
            break;
        }
        case AST_USE: {
            // For now, we don't fully resolve 'use' but we could record it in the current scope
            // Simplified: if it's use a::b::c; we might want to make 'c' available locally.
            char *last_part = strrchr(node->data.use_stmt.path, ':');
            if (last_part && last_part > node->data.use_stmt.path && *(last_part-1) == ':') {
                last_part++; // Skip ':'
                Symbol *s = symbol_table_lookup_path(current_table, node->data.use_stmt.path);
                if (s) {
                    if (s->scope) {
                        symbol_table_insert_scope(current_table, last_part, s->scope);
                    } else if (s->type) {
                        symbol_table_insert(current_table, last_part, s->type);
                    }
                }
            }
            result = type_primitive(PRIM_VOID);
            break;
        }
        case AST_TYPE_ALIAS: {
            Type *t = parse_type_string(node->data.type_alias.type_name, node->line);
            symbol_table_insert(current_table, node->data.type_alias.name, t);
            result = type_primitive(PRIM_VOID);
            break;
        }
        case AST_CONST: {
            Type *t = parse_type_string(node->data.const_decl.type_name, node->line);
            if (node->data.const_decl.value) {
                ASTNode *value = node->data.const_decl.value;
                Type *val_t = check_node(value);
                int numeric_target = t->kind == TYPE_PRIMITIVE && t->data.primitive != PRIM_BOOL &&
                                     t->data.primitive != PRIM_STR && t->data.primitive != PRIM_VOID &&
                                     t->data.primitive != PRIM_CHAR;
                // An unsuffixed numeric literal takes the declared type of the const.
                if (value->type == AST_LITERAL && numeric_target) {
                    value->resolved_type = t;
                } else if (!type_assignable(t, val_t)) {
                    tc_fail(node->line, "type mismatch in const '%s'. Expected %s, found %s",
                            node->data.const_decl.name, type_to_string(t), type_to_string(val_t));
                }
            }
            symbol_table_insert(current_table, node->data.const_decl.name, t);
            result = type_primitive(PRIM_VOID);
            break;
        }
        case AST_TRAIT_IMPL: {
            // Find the struct in the symbol table
            Symbol *s = symbol_table_lookup(current_table, node->data.trait_impl.struct_name);
            if (!s || !s->type) {
                tc_fail(node->line, "trait impl for unknown type '%s'", node->data.trait_impl.struct_name);
            }
            if (!s->scope) {
                s->scope = symbol_table_new(current_table, node->data.trait_impl.struct_name);
            }
            SymbolTable *old_table = current_table;
            Type *old_self_type = tc_self_type;
            tc_self_type = s->type;
            current_table = s->scope;

            // Register associated items in the struct's scope
            for (int i = 0; i < node->data.trait_impl.method_count; i++) {
                check_node(node->data.trait_impl.methods[i]);
            }
            current_table = old_table;
            tc_self_type = old_self_type;
            result = type_primitive(PRIM_VOID);
            break;
        }
        case AST_EXTERN_BLOCK: {
            for (int i = 0; i < node->data.extern_block.count; i++) {
                check_node(node->data.extern_block.items[i]);
            }
            result = type_primitive(PRIM_VOID);
            break;
        }
        case AST_EXTERN_CRATE: {
            result = type_primitive(PRIM_VOID);
            break;
        }
        case AST_MACRO_RULES: {
            result = type_primitive(PRIM_VOID);
            break;
        }
        case AST_GENERIC_TYPE: {
            result = type_primitive(PRIM_VOID); // Or something else
            break;
        }
        case AST_MACRO_CALL:
            for (int i = 0; i < node->data.macro_call.arg_count; i++) check_node(node->data.macro_call.args[i]);
            break;
        case AST_ARRAY_LITERAL: {
            if (node->data.array_literal.count == 0) {
                tc_fail(node->line, "cannot determine the element type of an empty array literal");
            }
            Type *elem_t = check_node(node->data.array_literal.elements[0]);
            for (int i = 1; i < node->data.array_literal.count; i++) {
                Type *t = check_node(node->data.array_literal.elements[i]);
                if (!type_equals(elem_t, t)) {
                    tc_fail(node->line, "array elements have incompatible types %s and %s", type_to_string(elem_t), type_to_string(t));
                }
            }
            result = type_array(elem_t, node->data.array_literal.count);
            break;
        }
        case AST_INDEX: {
            ASTNode *base = node->data.index.base;
            ASTNode *idx = node->data.index.index;
            Type *base_t = check_node(base);
            Type *idx_t = check_node(idx);
            Type *inner = base_t;
            while (inner->kind == TYPE_REFERENCE) inner = inner->data.reference.inner;
            if (inner->kind == TYPE_STRUCT) {
                // Indexing a user or std collection type calls its 'index' method.
                node->type = AST_METHOD_CALL;
                node->data.method_call.receiver = base;
                node->data.method_call.method_name = strdup("index");
                node->data.method_call.args = malloc(sizeof(ASTNode*));
                node->data.method_call.args[0] = idx;
                node->data.method_call.arg_count = 1;
                return check_node(node);
            }
            if (idx->type != AST_LITERAL && !(idx_t->kind == TYPE_PRIMITIVE && idx_t->data.primitive == PRIM_USIZE)) {
                tc_fail(node->line, "index must be of type usize, found %s", type_to_string(idx_t));
            }
            if (inner->kind == TYPE_ARRAY) result = inner->data.array.inner;
            else if (inner->kind == TYPE_SLICE) result = inner->data.slice.inner;
            else tc_fail(node->line, "cannot index into a value of type %s", type_to_string(base_t));
            break;
        }
        default:
            result = type_primitive(PRIM_VOID);
            break;
    }
    if (node) node->resolved_type = result;
    return result;
}

void type_checker_reset() {
    current_table = symbol_table_new(NULL, "crate");
}

void type_checker_run(ASTNode *root) {
    if (!current_table) {
        current_table = symbol_table_new(NULL, "crate");
    }
    check_node(root);
}
