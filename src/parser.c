#include "parser.h"
#include <stdlib.h>
#include <string.h>

static char *parse_type(Parser *p);
ASTNode *parse_expression(Parser *p);
static ASTNode *parse_expression_no_struct(Parser *p);
static ASTNode *parse_postfix(Parser *p, int allow_struct_init);
static ASTNode *parse_unary(Parser *p, int allow_struct_init);
static ASTNode *parse_expression_precedence(Parser *p, int min_precedence, int allow_struct_init);
static ASTNode *parse_primary(Parser *p, int allow_struct_init);
static ASTNode *parse_pattern(Parser *p);

static char *safe_strdup(const char *s) {
    return s ? strdup(s) : NULL;
}

ASTNode *ast_clone(ASTNode *node) {
    if (!node) return NULL;
    ASTNode *new_node = ast_new_at(node->type, node->line, node->col);
    new_node->resolved_type = node->resolved_type;
    new_node->scope = node->scope;
    switch (node->type) {
        case AST_FUNC:
            new_node->data.func.name = safe_strdup(node->data.func.name);
            new_node->data.func.return_type = safe_strdup(node->data.func.return_type);
            new_node->data.func.param_count = node->data.func.param_count;
            if (node->data.func.params) {
                new_node->data.func.params = malloc(sizeof(ASTNode*) * node->data.func.param_count);
                for (int i = 0; i < node->data.func.param_count; i++) {
                    new_node->data.func.params[i] = ast_clone(node->data.func.params[i]);
                }
            }
            new_node->data.func.body = ast_clone(node->data.func.body);
            new_node->data.func.generic_param_count = node->data.func.generic_param_count;
            new_node->data.func.is_generic = node->data.func.is_generic;
            new_node->data.func.is_specialized = node->data.func.is_specialized;
            if (node->data.func.generic_params) {
                new_node->data.func.generic_params = malloc(sizeof(char*) * node->data.func.generic_param_count);
                new_node->data.func.generic_bounds = malloc(sizeof(ASTNode**) * node->data.func.generic_param_count);
                new_node->data.func.generic_bounds_counts = malloc(sizeof(int) * node->data.func.generic_param_count);
                for (int i = 0; i < node->data.func.generic_param_count; i++) {
                    new_node->data.func.generic_params[i] = safe_strdup(node->data.func.generic_params[i]);
                    new_node->data.func.generic_bounds_counts[i] = node->data.func.generic_bounds_counts[i];
                    if (node->data.func.generic_bounds[i]) {
                        new_node->data.func.generic_bounds[i] = malloc(sizeof(ASTNode*) * node->data.func.generic_bounds_counts[i]);
                        for (int j = 0; j < node->data.func.generic_bounds_counts[i]; j++) {
                            new_node->data.func.generic_bounds[i][j] = ast_clone(node->data.func.generic_bounds[i][j]);
                        }
                    } else {
                        new_node->data.func.generic_bounds[i] = NULL;
                    }
                }
            }
            new_node->data.func.where_clause_count = node->data.func.where_clause_count;
            if (node->data.func.where_clauses) {
                new_node->data.func.where_clauses = malloc(sizeof(ASTNode*) * node->data.func.where_clause_count);
                for (int i = 0; i < node->data.func.where_clause_count; i++) {
                    new_node->data.func.where_clauses[i] = ast_clone(node->data.func.where_clauses[i]);
                }
            }
            break;
        case AST_PARAM:
            new_node->data.param.name = safe_strdup(node->data.param.name);
            new_node->data.param.type_name = safe_strdup(node->data.param.type_name);
            break;
        case AST_VAR_DECL:
            new_node->data.var_decl.name = safe_strdup(node->data.var_decl.name);
            new_node->data.var_decl.type_name = safe_strdup(node->data.var_decl.type_name);
            new_node->data.var_decl.init = ast_clone(node->data.var_decl.init);
            new_node->data.var_decl.is_mutable = node->data.var_decl.is_mutable;
            break;
        case AST_LITERAL:
            new_node->data.literal.value = safe_strdup(node->data.literal.value);
            break;
        case AST_IDENT:
            new_node->data.ident.name = safe_strdup(node->data.ident.name);
            break;
        case AST_BINOP:
            new_node->data.binop.op = safe_strdup(node->data.binop.op);
            new_node->data.binop.left = ast_clone(node->data.binop.left);
            new_node->data.binop.right = ast_clone(node->data.binop.right);
            break;
        case AST_BLOCK:
            new_node->data.block.count = node->data.block.count;
            if (node->data.block.statements) {
                new_node->data.block.statements = malloc(sizeof(ASTNode*) * node->data.block.count);
                for (int i = 0; i < node->data.block.count; i++) {
                    new_node->data.block.statements[i] = ast_clone(node->data.block.statements[i]);
                }
            }
            break;
        case AST_IF:
            new_node->data.if_stmt.condition = ast_clone(node->data.if_stmt.condition);
            new_node->data.if_stmt.then_branch = ast_clone(node->data.if_stmt.then_branch);
            new_node->data.if_stmt.else_branch = ast_clone(node->data.if_stmt.else_branch);
            break;
        case AST_WHILE:
            new_node->data.while_loop.condition = ast_clone(node->data.while_loop.condition);
            new_node->data.while_loop.body = ast_clone(node->data.while_loop.body);
            break;
        case AST_FOR_STMT:
            new_node->data.for_loop.var_name = safe_strdup(node->data.for_loop.var_name);
            new_node->data.for_loop.iterable = ast_clone(node->data.for_loop.iterable);
            new_node->data.for_loop.body = ast_clone(node->data.for_loop.body);
            break;
        case AST_RETURN:
            new_node->data.ret_stmt.value = ast_clone(node->data.ret_stmt.value);
            break;
        case AST_CALL:
            new_node->data.call.name = safe_strdup(node->data.call.name);
            new_node->data.call.arg_count = node->data.call.arg_count;
            if (node->data.call.args) {
                new_node->data.call.args = malloc(sizeof(ASTNode*) * node->data.call.arg_count);
                for (int i = 0; i < node->data.call.arg_count; i++) {
                    new_node->data.call.args[i] = ast_clone(node->data.call.args[i]);
                }
            }
            break;
        case AST_STRUCT_DECL:
            new_node->data.struct_decl.name = safe_strdup(node->data.struct_decl.name);
            new_node->data.struct_decl.field_count = node->data.struct_decl.field_count;
            if (node->data.struct_decl.fields && node->data.struct_decl.field_count > 0) {
                new_node->data.struct_decl.fields = malloc(sizeof(ASTNode*) * node->data.struct_decl.field_count);
                for (int i = 0; i < node->data.struct_decl.field_count; i++) {
                    new_node->data.struct_decl.fields[i] = ast_clone(node->data.struct_decl.fields[i]);
                }
            } else {
                new_node->data.struct_decl.fields = NULL;
            }
            new_node->data.struct_decl.generic_param_count = node->data.struct_decl.generic_param_count;
            new_node->data.struct_decl.is_generic = node->data.struct_decl.is_generic;
            new_node->data.struct_decl.is_specialized = node->data.struct_decl.is_specialized;
            if (node->data.struct_decl.generic_params && node->data.struct_decl.generic_param_count > 0) {
                new_node->data.struct_decl.generic_params = malloc(sizeof(char*) * node->data.struct_decl.generic_param_count);
                new_node->data.struct_decl.generic_bounds = malloc(sizeof(ASTNode**) * node->data.struct_decl.generic_param_count);
                new_node->data.struct_decl.generic_bounds_counts = malloc(sizeof(int) * node->data.struct_decl.generic_param_count);
                for (int i = 0; i < node->data.struct_decl.generic_param_count; i++) {
                    new_node->data.struct_decl.generic_params[i] = safe_strdup(node->data.struct_decl.generic_params[i]);
                    new_node->data.struct_decl.generic_bounds_counts[i] = node->data.struct_decl.generic_bounds_counts[i];
                    if (node->data.struct_decl.generic_bounds[i]) {
                        new_node->data.struct_decl.generic_bounds[i] = malloc(sizeof(ASTNode*) * node->data.struct_decl.generic_bounds_counts[i]);
                        for (int j = 0; j < node->data.struct_decl.generic_bounds_counts[i]; j++) {
                            new_node->data.struct_decl.generic_bounds[i][j] = ast_clone(node->data.struct_decl.generic_bounds[i][j]);
                        }
                    } else {
                        new_node->data.struct_decl.generic_bounds[i] = NULL;
                    }
                }
            } else {
                new_node->data.struct_decl.generic_params = NULL;
                new_node->data.struct_decl.generic_bounds = NULL;
                new_node->data.struct_decl.generic_bounds_counts = NULL;
            }
            new_node->data.struct_decl.where_clause_count = node->data.struct_decl.where_clause_count;
            if (node->data.struct_decl.where_clauses && node->data.struct_decl.where_clause_count > 0) {
                new_node->data.struct_decl.where_clauses = malloc(sizeof(ASTNode*) * node->data.struct_decl.where_clause_count);
                for (int i = 0; i < node->data.struct_decl.where_clause_count; i++) {
                    new_node->data.struct_decl.where_clauses[i] = ast_clone(node->data.struct_decl.where_clauses[i]);
                }
            } else {
                new_node->data.struct_decl.where_clauses = NULL;
            }
            break;
        case AST_STRUCT_INIT:
            new_node->data.struct_init.struct_name = safe_strdup(node->data.struct_init.struct_name);
            new_node->data.struct_init.field_count = node->data.struct_init.field_count;
            if (node->data.struct_init.fields) {
                new_node->data.struct_init.fields = malloc(sizeof(ASTNode*) * node->data.struct_init.field_count);
                for (int i = 0; i < node->data.struct_init.field_count; i++) {
                    new_node->data.struct_init.fields[i] = ast_clone(node->data.struct_init.fields[i]);
                }
            }
            break;
        case AST_FIELD_INIT:
            new_node->data.field_init.name = safe_strdup(node->data.field_init.name);
            new_node->data.field_init.value = ast_clone(node->data.field_init.value);
            break;
        case AST_FIELD_ACCESS:
            new_node->data.field_access.receiver = ast_clone(node->data.field_access.receiver);
            new_node->data.field_access.field_name = safe_strdup(node->data.field_access.field_name);
            break;
        case AST_IMPL:
            new_node->data.impl_block.struct_name = safe_strdup(node->data.impl_block.struct_name);
            new_node->data.impl_block.method_count = node->data.impl_block.method_count;
            if (node->data.impl_block.methods) {
                new_node->data.impl_block.methods = malloc(sizeof(ASTNode*) * node->data.impl_block.method_count);
                for (int i = 0; i < node->data.impl_block.method_count; i++) {
                    new_node->data.impl_block.methods[i] = ast_clone(node->data.impl_block.methods[i]);
                }
            }
            break;
        case AST_METHOD_CALL:
            new_node->data.method_call.receiver = ast_clone(node->data.method_call.receiver);
            new_node->data.method_call.method_name = safe_strdup(node->data.method_call.method_name);
            new_node->data.method_call.arg_count = node->data.method_call.arg_count;
            if (node->data.method_call.args) {
                new_node->data.method_call.args = malloc(sizeof(ASTNode*) * node->data.method_call.arg_count);
                for (int i = 0; i < node->data.method_call.arg_count; i++) {
                    new_node->data.method_call.args[i] = ast_clone(node->data.method_call.args[i]);
                }
            }
            break;
        case AST_MACRO_CALL:
            new_node->data.macro_call.name = safe_strdup(node->data.macro_call.name);
            new_node->data.macro_call.arg_count = node->data.macro_call.arg_count;
            if (node->data.macro_call.args) {
                new_node->data.macro_call.args = malloc(sizeof(ASTNode*) * node->data.macro_call.arg_count);
                for (int i = 0; i < node->data.macro_call.arg_count; i++) {
                    new_node->data.macro_call.args[i] = ast_clone(node->data.macro_call.args[i]);
                }
            }
            break;
        case AST_STRING_LITERAL:
            new_node->data.string_literal.value = safe_strdup(node->data.string_literal.value);
            break;
        case AST_TUPLE:
            new_node->data.tuple.count = node->data.tuple.count;
            if (node->data.tuple.elements) {
                new_node->data.tuple.elements = malloc(sizeof(ASTNode*) * node->data.tuple.count);
                for (int i = 0; i < node->data.tuple.count; i++) {
                    new_node->data.tuple.elements[i] = ast_clone(node->data.tuple.elements[i]);
                }
            }
            break;
        case AST_BOOL_LITERAL:
            new_node->data.bool_literal.value = node->data.bool_literal.value;
            break;
        case AST_UNOP:
            new_node->data.unop.op = safe_strdup(node->data.unop.op);
            new_node->data.unop.expr = ast_clone(node->data.unop.expr);
            break;
        case AST_ENUM_DECL:
            new_node->data.enum_decl.name = safe_strdup(node->data.enum_decl.name);
            new_node->data.enum_decl.variant_count = node->data.enum_decl.variant_count;
            if (node->data.enum_decl.variants) {
                new_node->data.enum_decl.variants = malloc(sizeof(ASTNode*) * node->data.enum_decl.variant_count);
                for (int i = 0; i < node->data.enum_decl.variant_count; i++) {
                    new_node->data.enum_decl.variants[i] = ast_clone(node->data.enum_decl.variants[i]);
                }
            }
            new_node->data.enum_decl.generic_param_count = node->data.enum_decl.generic_param_count;
            new_node->data.enum_decl.is_generic = node->data.enum_decl.is_generic;
            new_node->data.enum_decl.is_specialized = node->data.enum_decl.is_specialized;
            if (node->data.enum_decl.generic_params) {
                new_node->data.enum_decl.generic_params = malloc(sizeof(char*) * node->data.enum_decl.generic_param_count);
                new_node->data.enum_decl.generic_bounds = malloc(sizeof(ASTNode**) * node->data.enum_decl.generic_param_count);
                new_node->data.enum_decl.generic_bounds_counts = malloc(sizeof(int) * node->data.enum_decl.generic_param_count);
                for (int i = 0; i < node->data.enum_decl.generic_param_count; i++) {
                    new_node->data.enum_decl.generic_params[i] = safe_strdup(node->data.enum_decl.generic_params[i]);
                    new_node->data.enum_decl.generic_bounds_counts[i] = node->data.enum_decl.generic_bounds_counts[i];
                    if (node->data.enum_decl.generic_bounds[i]) {
                        new_node->data.enum_decl.generic_bounds[i] = malloc(sizeof(ASTNode*) * node->data.enum_decl.generic_bounds_counts[i]);
                        for (int j = 0; j < node->data.enum_decl.generic_bounds_counts[i]; j++) {
                            new_node->data.enum_decl.generic_bounds[i][j] = ast_clone(node->data.enum_decl.generic_bounds[i][j]);
                        }
                    } else {
                        new_node->data.enum_decl.generic_bounds[i] = NULL;
                    }
                }
            }
            new_node->data.enum_decl.where_clause_count = node->data.enum_decl.where_clause_count;
            if (node->data.enum_decl.where_clauses) {
                new_node->data.enum_decl.where_clauses = malloc(sizeof(ASTNode*) * node->data.enum_decl.where_clause_count);
                for (int i = 0; i < node->data.enum_decl.where_clause_count; i++) {
                    new_node->data.enum_decl.where_clauses[i] = ast_clone(node->data.enum_decl.where_clauses[i]);
                }
            }
            break;
        case AST_ENUM_VARIANT:
            new_node->data.enum_variant.name = safe_strdup(node->data.enum_variant.name);
            new_node->data.enum_variant.variant_type = node->data.enum_variant.variant_type;
            new_node->data.enum_variant.field_count = node->data.enum_variant.field_count;
            if (node->data.enum_variant.fields) {
                new_node->data.enum_variant.fields = malloc(sizeof(ASTNode*) * node->data.enum_variant.field_count);
                for (int i = 0; i < node->data.enum_variant.field_count; i++) {
                    new_node->data.enum_variant.fields[i] = ast_clone(node->data.enum_variant.fields[i]);
                }
            }
            break;
        case AST_MATCH:
            new_node->data.match_stmt.expr = ast_clone(node->data.match_stmt.expr);
            new_node->data.match_stmt.arm_count = node->data.match_stmt.arm_count;
            if (node->data.match_stmt.arms) {
                new_node->data.match_stmt.arms = malloc(sizeof(ASTNode*) * node->data.match_stmt.arm_count);
                for (int i = 0; i < node->data.match_stmt.arm_count; i++) {
                    new_node->data.match_stmt.arms[i] = ast_clone(node->data.match_stmt.arms[i]);
                }
            }
            break;
        case AST_MATCH_ARM:
            new_node->data.match_arm.pattern = ast_clone(node->data.match_arm.pattern);
            new_node->data.match_arm.body = ast_clone(node->data.match_arm.body);
            new_node->data.match_arm.guard_expr = ast_clone(node->data.match_arm.guard_expr);
            new_node->data.match_arm.range_start = ast_clone(node->data.match_arm.range_start);
            new_node->data.match_arm.range_end = ast_clone(node->data.match_arm.range_end);
            if (node->data.match_arm.or_patterns) {
                new_node->data.match_arm.or_patterns = malloc(sizeof(ASTNode*) * node->data.match_arm.or_pattern_count);
                for (int i = 0; i < node->data.match_arm.or_pattern_count; i++) {
                    new_node->data.match_arm.or_patterns[i] = ast_clone(node->data.match_arm.or_patterns[i]);
                }
            }
            break;
        case AST_TRAIT:
            new_node->data.trait_decl.name = safe_strdup(node->data.trait_decl.name);
            new_node->data.trait_decl.method_count = node->data.trait_decl.method_count;
            if (node->data.trait_decl.methods) {
                new_node->data.trait_decl.methods = malloc(sizeof(ASTNode*) * node->data.trait_decl.method_count);
                for (int i = 0; i < node->data.trait_decl.method_count; i++) {
                    new_node->data.trait_decl.methods[i] = ast_clone(node->data.trait_decl.methods[i]);
                }
            }
            break;
        case AST_GENERIC_TYPE:
            new_node->data.generic_type.base_name = safe_strdup(node->data.generic_type.base_name);
            new_node->data.generic_type.param_count = node->data.generic_type.param_count;
            if (node->data.generic_type.params) {
                new_node->data.generic_type.params = malloc(sizeof(char*) * node->data.generic_type.param_count);
                for (int i = 0; i < node->data.generic_type.param_count; i++) {
                    new_node->data.generic_type.params[i] = safe_strdup(node->data.generic_type.params[i]);
                }
            }
            break;
        case AST_MOD:
            new_node->data.module.name = safe_strdup(node->data.module.name);
            new_node->data.module.body = ast_clone(node->data.module.body);
            break;
        case AST_USE:
            new_node->data.use_stmt.path = safe_strdup(node->data.use_stmt.path);
            break;
        case AST_EXTERN_BLOCK:
            new_node->data.extern_block.abi = safe_strdup(node->data.extern_block.abi);
            new_node->data.extern_block.count = node->data.extern_block.count;
            if (node->data.extern_block.items) {
                new_node->data.extern_block.items = malloc(sizeof(ASTNode*) * node->data.extern_block.count);
                for (int i = 0; i < node->data.extern_block.count; i++) {
                    new_node->data.extern_block.items[i] = ast_clone(node->data.extern_block.items[i]);
                }
            }
            break;
        case AST_EXTERN_CRATE:
            new_node->data.extern_crate.name = safe_strdup(node->data.extern_crate.name);
            break;
        case AST_MACRO_RULES:
            new_node->data.macro_rules.name = safe_strdup(node->data.macro_rules.name);
            new_node->data.macro_rules.body_text = safe_strdup(node->data.macro_rules.body_text);
            break;
        case AST_TYPE_ALIAS:
            new_node->data.type_alias.name = safe_strdup(node->data.type_alias.name);
            new_node->data.type_alias.type_name = safe_strdup(node->data.type_alias.type_name);
            break;
        case AST_CONST:
            new_node->data.const_decl.name = safe_strdup(node->data.const_decl.name);
            new_node->data.const_decl.type_name = safe_strdup(node->data.const_decl.type_name);
            new_node->data.const_decl.value = ast_clone(node->data.const_decl.value);
            break;
        case AST_TRAIT_IMPL:
            new_node->data.trait_impl.trait_name = safe_strdup(node->data.trait_impl.trait_name);
            new_node->data.trait_impl.struct_name = safe_strdup(node->data.trait_impl.struct_name);
            new_node->data.trait_impl.method_count = node->data.trait_impl.method_count;
            if (node->data.trait_impl.methods) {
                new_node->data.trait_impl.methods = malloc(sizeof(ASTNode*) * node->data.trait_impl.method_count);
                for (int i = 0; i < node->data.trait_impl.method_count; i++) {
                    new_node->data.trait_impl.methods[i] = ast_clone(node->data.trait_impl.methods[i]);
                }
            }
            new_node->data.trait_impl.generic_param_count = node->data.trait_impl.generic_param_count;
            new_node->data.trait_impl.is_generic = node->data.trait_impl.is_generic;
            new_node->data.trait_impl.is_specialized = node->data.trait_impl.is_specialized;
            if (node->data.trait_impl.generic_params) {
                new_node->data.trait_impl.generic_params = malloc(sizeof(char*) * node->data.trait_impl.generic_param_count);
                new_node->data.trait_impl.generic_bounds = malloc(sizeof(ASTNode**) * node->data.trait_impl.generic_param_count);
                new_node->data.trait_impl.generic_bounds_counts = malloc(sizeof(int) * node->data.trait_impl.generic_param_count);
                for (int i = 0; i < node->data.trait_impl.generic_param_count; i++) {
                    new_node->data.trait_impl.generic_params[i] = safe_strdup(node->data.trait_impl.generic_params[i]);
                    new_node->data.trait_impl.generic_bounds_counts[i] = node->data.trait_impl.generic_bounds_counts[i];
                    if (node->data.trait_impl.generic_bounds[i]) {
                        new_node->data.trait_impl.generic_bounds[i] = malloc(sizeof(ASTNode*) * node->data.trait_impl.generic_bounds_counts[i]);
                        for (int j = 0; j < node->data.trait_impl.generic_bounds_counts[i]; j++) {
                            new_node->data.trait_impl.generic_bounds[i][j] = ast_clone(node->data.trait_impl.generic_bounds[i][j]);
                        }
                    } else {
                        new_node->data.trait_impl.generic_bounds[i] = NULL;
                    }
                }
            }
            new_node->data.trait_impl.where_clause_count = node->data.trait_impl.where_clause_count;
            if (node->data.trait_impl.where_clauses) {
                new_node->data.trait_impl.where_clauses = malloc(sizeof(ASTNode*) * node->data.trait_impl.where_clause_count);
                for (int i = 0; i < node->data.trait_impl.where_clause_count; i++) {
                    new_node->data.trait_impl.where_clauses[i] = ast_clone(node->data.trait_impl.where_clauses[i]);
                }
            }
            break;
        case AST_CAST:
            new_node->data.cast.expr = ast_clone(node->data.cast.expr);
            new_node->data.cast.type_name = safe_strdup(node->data.cast.type_name);
            break;
        case AST_ARRAY_LITERAL:
            new_node->data.array_literal.count = node->data.array_literal.count;
            new_node->data.array_literal.elements = malloc(sizeof(ASTNode*) * (node->data.array_literal.count > 0 ? node->data.array_literal.count : 1));
            for (int i = 0; i < node->data.array_literal.count; i++) new_node->data.array_literal.elements[i] = ast_clone(node->data.array_literal.elements[i]);
            break;
        case AST_INDEX:
            new_node->data.index.base = ast_clone(node->data.index.base);
            new_node->data.index.index = ast_clone(node->data.index.index);
            break;
        case AST_CLOSURE:
            new_node->data.closure.param_count = node->data.closure.param_count;
            new_node->data.closure.params = malloc(sizeof(ASTNode*) * (node->data.closure.param_count > 0 ? node->data.closure.param_count : 1));
            new_node->data.closure.pattern_ref = malloc(sizeof(int) * (node->data.closure.param_count > 0 ? node->data.closure.param_count : 1));
            for (int i = 0; i < node->data.closure.param_count; i++) {
                new_node->data.closure.params[i] = ast_clone(node->data.closure.params[i]);
                new_node->data.closure.pattern_ref[i] = node->data.closure.pattern_ref[i];
            }
            new_node->data.closure.body = ast_clone(node->data.closure.body);
            break;
        case AST_PATTERN:
            new_node->data.pattern.or_patterns = malloc(sizeof(ASTNode*) * node->data.pattern.or_pattern_count);
            new_node->data.pattern.or_pattern_count = node->data.pattern.or_pattern_count;
            for (int i = 0; i < node->data.pattern.or_pattern_count; i++) {
                new_node->data.pattern.or_patterns[i] = ast_clone(node->data.pattern.or_patterns[i]);
            }
            break;
    }
    return new_node;
}

ASTNode *ast_new_at(ASTNodeType type, int line, int col) {
    ASTNode *node = calloc(1, sizeof(ASTNode));
    node->type = type;
    node->line = line;
    node->col = col;
    return node;
}

ASTNode *ast_new_old(ASTNodeType type) {
    ASTNode *node = calloc(1, sizeof(ASTNode));
    node->type = type;
    return node;
}

void ast_free(ASTNode *node) {
    if (!node) return;
    switch (node->type) {
        case AST_FUNC:
            free(node->data.func.name);
            if (node->data.func.return_type) free(node->data.func.return_type);
            for (int i = 0; i < node->data.func.param_count; i++) {
                ast_free(node->data.func.params[i]);
            }
            if (node->data.func.params) free(node->data.func.params);
            ast_free(node->data.func.body);
            if (node->data.func.generic_params) {
                for (int i = 0; i < node->data.func.generic_param_count; i++) {
                    free(node->data.func.generic_params[i]);
                    if (node->data.func.generic_bounds && node->data.func.generic_bounds[i]) {
                        for (int j = 0; j < node->data.func.generic_bounds_counts[i]; j++) {
                            ast_free(node->data.func.generic_bounds[i][j]);
                        }
                        free(node->data.func.generic_bounds[i]);
                    }
                }
                free(node->data.func.generic_params);
                if (node->data.func.generic_bounds) free(node->data.func.generic_bounds);
                if (node->data.func.generic_bounds_counts) free(node->data.func.generic_bounds_counts);
            }
            if (node->data.func.where_clauses) {
                for (int i = 0; i < node->data.func.where_clause_count; i++) {
                    ast_free(node->data.func.where_clauses[i]);
                }
                free(node->data.func.where_clauses);
            }
            break;
        case AST_PARAM:
            free(node->data.param.name);
            free(node->data.param.type_name);
            break;
        case AST_VAR_DECL:
            free(node->data.var_decl.name);
            if (node->data.var_decl.type_name) free(node->data.var_decl.type_name);
            ast_free(node->data.var_decl.init);
            break;
        case AST_LITERAL:
            free(node->data.literal.value);
            break;
        case AST_IDENT:
            free(node->data.ident.name);
            break;
        case AST_BINOP:
            free(node->data.binop.op);
            ast_free(node->data.binop.left);
            ast_free(node->data.binop.right);
            break;
        case AST_BLOCK:
            if (node->data.block.statements) {
                for (int i = 0; i < node->data.block.count; i++) {
                    ast_free(node->data.block.statements[i]);
                }
                free(node->data.block.statements);
            }
            break;
        case AST_IF:
            ast_free(node->data.if_stmt.condition);
            ast_free(node->data.if_stmt.then_branch);
            ast_free(node->data.if_stmt.else_branch);
            break;
        case AST_WHILE:
            ast_free(node->data.while_loop.condition);
            ast_free(node->data.while_loop.body);
            break;
        case AST_FOR_STMT:
            free(node->data.for_loop.var_name);
            ast_free(node->data.for_loop.iterable);
            ast_free(node->data.for_loop.body);
            break;
        case AST_RETURN:
            ast_free(node->data.ret_stmt.value);
            break;
        case AST_CALL:
            free(node->data.call.name);
            for (int i = 0; i < node->data.call.arg_count; i++) {
                ast_free(node->data.call.args[i]);
            }
            if (node->data.call.args) free(node->data.call.args);
            break;
        case AST_STRUCT_DECL:
            free(node->data.struct_decl.name);
            for (int i = 0; i < node->data.struct_decl.field_count; i++) {
                ast_free(node->data.struct_decl.fields[i]);
            }
            if (node->data.struct_decl.fields) free(node->data.struct_decl.fields);
            if (node->data.struct_decl.generic_params) {
                for (int i = 0; i < node->data.struct_decl.generic_param_count; i++) {
                    free(node->data.struct_decl.generic_params[i]);
                    if (node->data.struct_decl.generic_bounds && node->data.struct_decl.generic_bounds[i]) {
                        for (int j = 0; j < node->data.struct_decl.generic_bounds_counts[i]; j++) {
                            ast_free(node->data.struct_decl.generic_bounds[i][j]);
                        }
                        free(node->data.struct_decl.generic_bounds[i]);
                    }
                }
                free(node->data.struct_decl.generic_params);
                if (node->data.struct_decl.generic_bounds) free(node->data.struct_decl.generic_bounds);
                if (node->data.struct_decl.generic_bounds_counts) free(node->data.struct_decl.generic_bounds_counts);
            }
            if (node->data.struct_decl.where_clauses) {
                for (int i = 0; i < node->data.struct_decl.where_clause_count; i++) {
                    ast_free(node->data.struct_decl.where_clauses[i]);
                }
                free(node->data.struct_decl.where_clauses);
            }
            break;
        case AST_STRUCT_INIT:
            free(node->data.struct_init.struct_name);
            for (int i = 0; i < node->data.struct_init.field_count; i++) {
                ast_free(node->data.struct_init.fields[i]);
            }
            if (node->data.struct_init.fields) free(node->data.struct_init.fields);
            break;
        case AST_FIELD_INIT:
            free(node->data.field_init.name);
            ast_free(node->data.field_init.value);
            break;
        case AST_FIELD_ACCESS:
            ast_free(node->data.field_access.receiver);
            free(node->data.field_access.field_name);
            break;
        case AST_IMPL:
            free(node->data.impl_block.struct_name);
            for (int i = 0; i < node->data.impl_block.method_count; i++) {
                ast_free(node->data.impl_block.methods[i]);
            }
            if (node->data.impl_block.methods) free(node->data.impl_block.methods);
            break;
        case AST_METHOD_CALL:
            ast_free(node->data.method_call.receiver);
            free(node->data.method_call.method_name);
            for (int i = 0; i < node->data.method_call.arg_count; i++) {
                ast_free(node->data.method_call.args[i]);
            }
            if (node->data.method_call.args) free(node->data.method_call.args);
            break;
        case AST_MACRO_CALL:
            free(node->data.macro_call.name);
            for (int i = 0; i < node->data.macro_call.arg_count; i++) {
                ast_free(node->data.macro_call.args[i]);
            }
            if (node->data.macro_call.args) free(node->data.macro_call.args);
            break;
        case AST_STRING_LITERAL:
            free(node->data.string_literal.value);
            break;
        case AST_BOOL_LITERAL:
            break;
        case AST_UNOP:
            free(node->data.unop.op);
            ast_free(node->data.unop.expr);
            break;
        case AST_ENUM_DECL:
            free(node->data.enum_decl.name);
            for (int i = 0; i < node->data.enum_decl.variant_count; i++) {
                ast_free(node->data.enum_decl.variants[i]);
            }
            if (node->data.enum_decl.variants) free(node->data.enum_decl.variants);
            if (node->data.enum_decl.generic_params) {
                for (int i = 0; i < node->data.enum_decl.generic_param_count; i++) {
                    free(node->data.enum_decl.generic_params[i]);
                    if (node->data.enum_decl.generic_bounds && node->data.enum_decl.generic_bounds[i]) {
                        for (int j = 0; j < node->data.enum_decl.generic_bounds_counts[i]; j++) {
                            ast_free(node->data.enum_decl.generic_bounds[i][j]);
                        }
                        free(node->data.enum_decl.generic_bounds[i]);
                    }
                }
                free(node->data.enum_decl.generic_params);
                if (node->data.enum_decl.generic_bounds) free(node->data.enum_decl.generic_bounds);
                if (node->data.enum_decl.generic_bounds_counts) free(node->data.enum_decl.generic_bounds_counts);
            }
            if (node->data.enum_decl.where_clauses) {
                for (int i = 0; i < node->data.enum_decl.where_clause_count; i++) {
                    ast_free(node->data.enum_decl.where_clauses[i]);
                }
                free(node->data.enum_decl.where_clauses);
            }
            break;
        case AST_ENUM_VARIANT:
            free(node->data.enum_variant.name);
            for (int i = 0; i < node->data.enum_variant.field_count; i++) {
                ast_free(node->data.enum_variant.fields[i]);
            }
            if (node->data.enum_variant.fields) free(node->data.enum_variant.fields);
            break;
        case AST_MATCH:
            ast_free(node->data.match_stmt.expr);
            for (int i = 0; i < node->data.match_stmt.arm_count; i++) {
                ast_free(node->data.match_stmt.arms[i]);
            }
            if (node->data.match_stmt.arms) free(node->data.match_stmt.arms);
            break;
        case AST_MATCH_ARM:
            ast_free(node->data.match_arm.pattern);
            ast_free(node->data.match_arm.body);
            break;
        case AST_TRAIT:
            free(node->data.trait_decl.name);
            for (int i = 0; i < node->data.trait_decl.method_count; i++) {
                ast_free(node->data.trait_decl.methods[i]);
            }
            if (node->data.trait_decl.methods) free(node->data.trait_decl.methods);
            break;
        case AST_GENERIC_TYPE:
            free(node->data.generic_type.base_name);
            for (int i = 0; i < node->data.generic_type.param_count; i++) {
                free(node->data.generic_type.params[i]);
            }
            if (node->data.generic_type.params) free(node->data.generic_type.params);
            break;
        case AST_MOD:
            free(node->data.module.name);
            ast_free(node->data.module.body);
            break;
        case AST_USE:
            free(node->data.use_stmt.path);
            break;
        case AST_EXTERN_BLOCK:
            if (node->data.extern_block.abi) free(node->data.extern_block.abi);
            for (int i = 0; i < node->data.extern_block.count; i++) {
                ast_free(node->data.extern_block.items[i]);
            }
            if (node->data.extern_block.items) free(node->data.extern_block.items);
            break;
        case AST_EXTERN_CRATE:
            if (node->data.extern_crate.name) free(node->data.extern_crate.name);
            break;
        case AST_MACRO_RULES:
            free(node->data.macro_rules.name);
            if (node->data.macro_rules.body_text) free(node->data.macro_rules.body_text);
            break;
        case AST_TYPE_ALIAS:
            free(node->data.type_alias.name);
            free(node->data.type_alias.type_name);
            break;
        case AST_CONST:
            free(node->data.const_decl.name);
            free(node->data.const_decl.type_name);
            ast_free(node->data.const_decl.value);
            break;
        case AST_TRAIT_IMPL:
            if (node->data.trait_impl.trait_name) free(node->data.trait_impl.trait_name);
            if (node->data.trait_impl.struct_name) free(node->data.trait_impl.struct_name);
            for (int i = 0; i < node->data.trait_impl.method_count; i++) {
                ast_free(node->data.trait_impl.methods[i]);
            }
            if (node->data.trait_impl.methods) free(node->data.trait_impl.methods);
            if (node->data.trait_impl.generic_params) {
                for (int i = 0; i < node->data.trait_impl.generic_param_count; i++) {
                    free(node->data.trait_impl.generic_params[i]);
                    if (node->data.trait_impl.generic_bounds && node->data.trait_impl.generic_bounds[i]) {
                        for (int j = 0; j < node->data.trait_impl.generic_bounds_counts[i]; j++) {
                            ast_free(node->data.trait_impl.generic_bounds[i][j]);
                        }
                        free(node->data.trait_impl.generic_bounds[i]);
                    }
                }
                free(node->data.trait_impl.generic_params);
                if (node->data.trait_impl.generic_bounds) free(node->data.trait_impl.generic_bounds);
                if (node->data.trait_impl.generic_bounds_counts) free(node->data.trait_impl.generic_bounds_counts);
            }
            if (node->data.trait_impl.where_clauses) {
                for (int i = 0; i < node->data.trait_impl.where_clause_count; i++) {
                    ast_free(node->data.trait_impl.where_clauses[i]);
                }
                free(node->data.trait_impl.where_clauses);
            }
            break;
        case AST_CAST:
            ast_free(node->data.cast.expr);
            free(node->data.cast.type_name);
            break;
        case AST_ARRAY_LITERAL:
            for (int i = 0; i < node->data.array_literal.count; i++) ast_free(node->data.array_literal.elements[i]);
            free(node->data.array_literal.elements);
            break;
        case AST_INDEX:
            ast_free(node->data.index.base);
            ast_free(node->data.index.index);
            break;
        case AST_CLOSURE:
            for (int i = 0; i < node->data.closure.param_count; i++) ast_free(node->data.closure.params[i]);
            free(node->data.closure.params);
            free(node->data.closure.pattern_ref);
            ast_free(node->data.closure.body);
            break;
        case AST_PATTERN:
            for (int i = 0; i < node->data.pattern.or_pattern_count; i++) {
                ast_free(node->data.pattern.or_patterns[i]);
            }
            free(node->data.pattern.or_patterns);
            break;
    }
    free(node);
}

void parser_init(Parser *p, Lexer *l) {
    p->lexer = l;
    p->current = lexer_next_token(l);
    p->next = lexer_next_token(l);
}

#undef ast_new
#define ast_new(type) ast_new_at(type, p->current.line, p->current.col)

// Generic parsing helpers
static void parse_generic_params_with_bounds(Parser *p, char ***names, ASTNode ****bounds, int **bounds_counts, int *count) {
    if (p->current.type != TOKEN_LT) return;
    consume(p, TOKEN_LT);
    *names = malloc(sizeof(char*) * 10);
    *bounds = malloc(sizeof(ASTNode**) * 10);
    *bounds_counts = malloc(sizeof(int) * 10);
    *count = 0;
    while (p->current.type != TOKEN_GT && p->current.type != TOKEN_EOF) {
        if (p->current.type == TOKEN_LIFETIME) {
            consume(p, TOKEN_LIFETIME);
            if (p->current.type == TOKEN_COLON) {
                consume(p, TOKEN_COLON);
                while (p->current.type == TOKEN_LIFETIME || p->current.type == TOKEN_PLUS) {
                    consume(p, p->current.type);
                }
            }
        } else if (p->current.type == TOKEN_IDENT) {
            (*names)[*count] = strdup(p->current.text);
            consume(p, TOKEN_IDENT);
            
            // Parse bounds if present: T: Bound1 + Bound2
            if (p->current.type == TOKEN_COLON) {
                consume(p, TOKEN_COLON);
                ASTNode **current_bounds = malloc(sizeof(ASTNode*) * 5);
                int current_count = 0;
                while (p->current.type != TOKEN_COMMA && p->current.type != TOKEN_GT && p->current.type != TOKEN_EOF) {
                    char *bound_name = parse_type(p);
                    ASTNode *bound = ast_new(AST_IDENT);
                    bound->data.ident.name = bound_name;
                    current_bounds[current_count++] = bound;
                    if (p->current.type == TOKEN_PLUS) consume(p, TOKEN_PLUS);
                    else break;
                }
                (*bounds)[*count] = current_bounds;
                (*bounds_counts)[*count] = current_count;
            } else {
                (*bounds)[*count] = NULL;
                (*bounds_counts)[*count] = 0;
            }
            (*count)++;
        }
        if (p->current.type == TOKEN_COMMA) consume(p, TOKEN_COMMA);
    }
    consume(p, TOKEN_GT);
}

static void parse_where_clause(Parser *p, ASTNode ***clauses, int *count) {
    if (p->current.type != TOKEN_WHERE) return;
    consume(p, TOKEN_WHERE);
    *clauses = malloc(sizeof(ASTNode*) * 10);
    *count = 0;
    while (p->current.type != TOKEN_LBRACE && p->current.type != TOKEN_SEMICOLON && p->current.type != TOKEN_EOF) {
        // T: Bound
        char *type_name = parse_type(p);
        consume(p, TOKEN_COLON);
        while (p->current.type != TOKEN_COMMA && p->current.type != TOKEN_LBRACE && p->current.type != TOKEN_SEMICOLON && p->current.type != TOKEN_EOF) {
            char *bound_name = parse_type(p);
            ASTNode *clause = ast_new(AST_BINOP); // Using binop for Type: Bound for now
            clause->data.binop.op = strdup(":");
            ASTNode *left = ast_new(AST_IDENT);
            left->data.ident.name = strdup(type_name);
            ASTNode *right = ast_new(AST_IDENT);
            right->data.ident.name = bound_name;
            clause->data.binop.left = left;
            clause->data.binop.right = right;
            (*clauses)[(*count)++] = clause;
            if (p->current.type == TOKEN_PLUS) consume(p, TOKEN_PLUS);
            else break;
        }
        free(type_name);
        if (p->current.type == TOKEN_COMMA) consume(p, TOKEN_COMMA);
        else break;
    }
}

int parser_error_count = 0;

void real_consume(Parser *p, TokenType type, int call_line, const char *type_name) {
    if (p->current.type == type) {
        token_free(p->current);
        p->current = p->next;
        p->next = lexer_next_token(p->lexer);
    } else {
        parser_error_count++;
        fprintf(stderr, "Unexpected token '%s' (type %d), expected %s (%d) at line %d (called from %d)\n", 
               p->current.text ? p->current.text : "NULL", p->current.type, type_name, type, p->current.line, call_line);
        fflush(stderr);
        token_free(p->current);
        p->current = p->next;
        p->next = lexer_next_token(p->lexer);
        // If we are at EOF, we should stop
        if (p->current.type == TOKEN_EOF) exit(1);
    }
}

static char *parse_type(Parser *p) {
    char buf[256] = "";
    if (p->current.type == TOKEN_DYN) {
        strcat(buf, "dyn ");
        consume(p, TOKEN_DYN);
    }
    if (p->current.type == TOKEN_LPAREN) {
        // The unit type '()'. Non-empty tuple types are not supported.
        consume(p, TOKEN_LPAREN);
        consume(p, TOKEN_RPAREN);
        return strdup("()");
    }
    if (p->current.type == TOKEN_STAR) {
        consume(p, TOKEN_STAR);
        if (p->current.type == TOKEN_MUT) {
            consume(p, TOKEN_MUT);
        } else if (p->current.type == TOKEN_CONST) {
            consume(p, TOKEN_CONST);
            strcat(buf, "const ");
        }
        char *inner = parse_type(p);
        if (strcmp(inner, "char") == 0) {
            sprintf(buf, "const char*");
        } else if (inner[0] == '&') {
            // A trailing '*' would read as a pointer inside the reference, so keep the prefix form for a pointer to a reference.
            char temp[256];
            int is_const = strncmp(buf, "const ", 6) == 0;
            snprintf(temp, sizeof(temp), "*%s %s", is_const ? "const" : "mut", inner);
            strcpy(buf, temp);
        } else {
            char temp[256];
            snprintf(temp, sizeof(temp), "%s%s*", buf, inner);
            strcpy(buf, temp);
        }
        free(inner);
    } else if (p->current.type == TOKEN_AMP) {
        strcat(buf, "&");
        consume(p, TOKEN_AMP);
        if (p->current.type == TOKEN_LIFETIME) consume(p, TOKEN_LIFETIME);
        if (p->current.type == TOKEN_MUT) {
            strcat(buf, "mut ");
            consume(p, TOKEN_MUT);
        }
        char *inner = parse_type(p);
        strcat(buf, inner);
        free(inner);
    } else if (p->current.type == TOKEN_IDENT || p->current.type == TOKEN_SELF_UPPER) {
        char *type_name = strdup(p->current.text);
        if (p->current.type == TOKEN_IDENT) consume(p, TOKEN_IDENT);
        else consume(p, TOKEN_SELF_UPPER);
        
        while (p->current.type == TOKEN_COLON_COLON) {
            consume(p, TOKEN_COLON_COLON);
            if (p->current.type == TOKEN_IDENT) {
                char *next_part = strdup(p->current.text);
                consume(p, TOKEN_IDENT);
                char *fullname = malloc(strlen(type_name) + 2 + strlen(next_part) + 1);
                sprintf(fullname, "%s_%s", type_name, next_part);
                free(type_name);
                free(next_part);
                type_name = fullname;
            } else {
                break;
            }
        }
        
        // Map Rust primitive types to C-style types for the C backend
        if (strcmp(type_name, "i32") == 0) {
            strcat(buf, "int");
        } else if (strcmp(type_name, "i64") == 0) {
            strcat(buf, "long long");
        } else if (strcmp(type_name, "u32") == 0) {
            strcat(buf, "unsigned int");
        } else if (strcmp(type_name, "u64") == 0) {
            strcat(buf, "unsigned long long");
        } else if (strcmp(type_name, "usize") == 0) {
            strcat(buf, "size_t");
        } else if (strcmp(type_name, "isize") == 0) {
            strcat(buf, "ssize_t");
        } else if (strcmp(type_name, "i8") == 0) {
            strcat(buf, "char");
        } else if (strcmp(type_name, "u8") == 0) {
            strcat(buf, "unsigned char");
        } else if (strcmp(type_name, "str") == 0) {
            strcat(buf, "str");
        } else if (p->current.type == TOKEN_LT) {
            // Generic type or Box<T>
            consume(p, TOKEN_LT);
            char *ptype_buf = strdup("");
            int first = 1;
            while (p->current.type != TOKEN_GT && p->current.type != TOKEN_EOF) {
                if (!first) {
                    if (p->current.type == TOKEN_COMMA) {
                        consume(p, TOKEN_COMMA);
                    } else {
                        break; 
                    }
                }
                first = 0;
                
                // Handle possible trailing comma or empty generics
                if (p->current.type == TOKEN_GT) break;

                char *arg = parse_type(p);
                // The unit type as a generic argument becomes the named struct 'nb_unit' so it can be mangled and emitted.
                if (strcmp(arg, "()") == 0) {
                    free(arg);
                    arg = strdup("nb_unit");
                }
                if (p->current.type == TOKEN_EQUAL) {
                    consume(p, TOKEN_EQUAL);
                    char *val = parse_type(p);
                    char *combined = malloc(strlen(arg) + 3 + strlen(val) + 1);
                    sprintf(combined, "%s = %s", arg, val);
                    free(arg); free(val);
                    arg = combined;
                }
                
                if (strlen(ptype_buf) == 0) {
                    free(ptype_buf);
                    ptype_buf = arg;
                } else {
                    char *new_ptype = malloc(strlen(ptype_buf) + 2 + strlen(arg) + 1);
                    sprintf(new_ptype, "%s, %s", ptype_buf, arg);
                    free(ptype_buf);
                    free(arg);
                    ptype_buf = new_ptype;
                }
            }
            
            if (p->current.type == TOKEN_GT) {
                consume(p, TOKEN_GT);
            }
            
            char *full_type = malloc(strlen(type_name) + 2 + strlen(ptype_buf) + 1);
            sprintf(full_type, "%s<%s>", type_name, ptype_buf);
            strcat(buf, full_type);
            free(full_type);
            free(ptype_buf);
            free(type_name);
        } else {
            strcat(buf, type_name);
            free(type_name);
        }
    } else if (p->current.type == TOKEN_SELF_LOWER) {
        strcat(buf, "self");
        consume(p, TOKEN_SELF_LOWER);
    } else if (p->current.type == TOKEN_SELF_UPPER) {
        strcat(buf, "Self");
        consume(p, TOKEN_SELF_UPPER);
        while (p->current.type == TOKEN_COLON_COLON) {
            consume(p, TOKEN_COLON_COLON);
            if (p->current.type == TOKEN_IDENT) {
                char *next_part = strdup(p->current.text);
                consume(p, TOKEN_IDENT);
                strcat(buf, "_");
                strcat(buf, next_part);
                free(next_part);
            } else {
                break;
            }
        }
    } else if (p->current.type == TOKEN_BANG) {
        strcat(buf, "void");
        consume(p, TOKEN_BANG);
    } else if (p->current.type == TOKEN_LBRACKET) {
        consume(p, TOKEN_LBRACKET);
        char *inner = parse_type(p);
        if (p->current.type == TOKEN_SEMICOLON) {
            consume(p, TOKEN_SEMICOLON);
            char *len_text = strdup(p->current.text);
            consume(p, p->current.type);
            consume(p, TOKEN_RBRACKET);
            snprintf(buf, sizeof(buf), "[%s; %s]", inner, len_text);
            free(len_text);
        } else {
            consume(p, TOKEN_RBRACKET);
            snprintf(buf, sizeof(buf), "[%s]", inner);
        }
        free(inner);
    }
    return strdup(buf);
}

static ASTNode *parse_pattern(Parser *p) {
    // The pattern parsing logic is refactored into a loop to handle 'pattern1 | pattern2 | pattern3'.
    
    ASTNode **or_patterns = malloc(sizeof(ASTNode*) * 20);
    int or_pattern_count = 0;

    // Loop to parse patterns separated by '|'
    while (p->current.type != TOKEN_EOF) {
        ASTNode *pattern = parse_single_pattern_internal(p);
        if (!pattern) {
            // Failed to parse pattern, stop OR-list parsing
            break;
        }
        
        // Store the successfully parsed pattern
        or_patterns[or_pattern_count++] = pattern;

        // Check for separator
        if (p->current.type == TOKEN_PIPE) {
            consume(p, TOKEN_PIPE); // Consume '|'
            // Continue to parse the next pattern
        } else {
            break; // Not followed by '|', so this is the last pattern
        }
    }

    if (or_pattern_count == 1) {
        ASTNode *single = or_patterns[0];
        free(or_patterns);
        return single;
    }
    
    ASTNode *node = ast_new(AST_PATTERN); 
    node->data.pattern.or_patterns = or_patterns;
    node->data.pattern.or_pattern_count = or_pattern_count;
    
    return node;
}

static ASTNode *parse_single_pattern_internal(Parser *p) {
        // Handle tuple patterns (a, b)
    if (p->current.type == TOKEN_LPAREN) {
        consume(p, TOKEN_LPAREN);
        ASTNode **args = malloc(sizeof(ASTNode*) * 10);
        int arg_count = 0;
        while (p->current.type != TOKEN_RPAREN && p->current.type != TOKEN_EOF) {
            args[arg_count++] = parse_pattern(p); // Recursive call
            if (p->current.type == TOKEN_COMMA) {
                consume(p, TOKEN_COMMA);
            }
        }
        consume(p, TOKEN_RPAREN);
        ASTNode *node = ast_new(AST_TUPLE);
        node->data.tuple.elements = args;
        node->data.tuple.count = arg_count;
        return node;
    }
    
    if (p->current.type == TOKEN_UNDERSCORE) {
        ASTNode *node = ast_new(AST_IDENT);
        node->data.ident.name = strdup("_");
        consume(p, TOKEN_UNDERSCORE);
        return node;
    }
    
    if (p->current.type == TOKEN_INT) {
        ASTNode *node = ast_new(AST_LITERAL);
        node->data.literal.value = strdup(p->current.text);
        consume(p, TOKEN_INT);
        
        // Check for range pattern (e.g., 1..10 or 1..=10)
        if (p->current.type == TOKEN_DOT_DOT || p->current.type == TOKEN_DOT_DOT_EQ) {
            TokenType range_type = p->current.type;
            consume(p, range_type);
            ASTNode *end = ast_new(AST_LITERAL);
            if (p->current.type == TOKEN_INT) {
                end->data.literal.value = strdup(p->current.text);
                consume(p, TOKEN_INT);
            } else {
                return NULL; // Invalid range end
            }
            // For now, store range info in the pattern node itself
            node->data.literal.value2 = end->data.literal.value; // Store end as secondary value
            node->data.literal.is_range = (range_type == TOKEN_DOT_DOT_EQ) ? 2 : 1; // 1 = inclusive, 2 = exclusive
            free(end);
        }
        return node;
    }

    if (p->current.type == TOKEN_STRING) {
        ASTNode *node = ast_new(AST_STRING_LITERAL);
        node->data.string_literal.value = strdup(p->current.text);
        consume(p, TOKEN_STRING);
        return node;
    }

    if (p->current.type == TOKEN_AMP) {
        // Reference pattern '&pat' (or '&mut pat') binds the value behind a reference.
        consume(p, TOKEN_AMP);
        if (p->current.type == TOKEN_MUT) consume(p, TOKEN_MUT);
        ASTNode *inner = parse_single_pattern_internal(p);
        if (!inner) return NULL;
        ASTNode *node = ast_new(AST_UNOP);
        node->data.unop.op = strdup("&");
        node->data.unop.expr = inner;
        return node;
    }

    if (p->current.type != TOKEN_IDENT) {
        return NULL;
    }
    
    char *name = strdup(p->current.text);
    consume(p, TOKEN_IDENT);
    
    while (p->current.type == TOKEN_COLON_COLON) {
        consume(p, TOKEN_COLON_COLON);
        if (p->current.type == TOKEN_IDENT) {
            char *member = strdup(p->current.text);
            consume(p, TOKEN_IDENT);
            char *fullname = malloc(strlen(name) + 2 + strlen(member) + 1);
            sprintf(fullname, "%s_%s", name, member);
            free(name);
            free(member);
            name = fullname;
        } else {
            break;
        }
    }
    
    if (p->current.type == TOKEN_LPAREN) {
        consume(p, TOKEN_LPAREN);
        int capacity = 10;
        ASTNode **args = malloc(sizeof(ASTNode*) * capacity);
        int arg_count = 0;
        while (p->current.type != TOKEN_RPAREN && p->current.type != TOKEN_EOF) {
            if (arg_count >= capacity) {
                capacity *= 2;
                args = realloc(args, sizeof(ASTNode*) * capacity);
            }
            ASTNode *arg_pattern = parse_pattern(p);
            if (!arg_pattern) {
                parser_error_count++;
                fprintf(stderr, "Unsupported pattern '%s' in argument list of '%s' at line %d\n", p->current.text ? p->current.text : "NULL", name, p->current.line);
                fflush(stderr);
                consume(p, p->current.type);
                continue;
            }
            args[arg_count++] = arg_pattern;
            if (p->current.type == TOKEN_COMMA) {
                consume(p, TOKEN_COMMA);
            }
        }
        consume(p, TOKEN_RPAREN);
        ASTNode *node = ast_new(AST_CALL);
        node->data.call.name = name;
        node->data.call.args = args;
        node->data.call.arg_count = arg_count;
        return node;
    } else if (p->current.type == TOKEN_LBRACE) {
        consume(p, TOKEN_LBRACE);
        int capacity = 10;
        ASTNode **fields = malloc(sizeof(ASTNode*) * capacity);
        int field_count = 0;
        while (p->current.type != TOKEN_RBRACE && p->current.type != TOKEN_EOF) {
            if (field_count >= capacity) {
                capacity *= 2;
                fields = realloc(fields, sizeof(ASTNode*) * capacity);
            }
            char *fname = strdup(p->current.text);
            consume(p, TOKEN_IDENT);
            ASTNode *value = NULL;
            if (p->current.type == TOKEN_COLON) {
                consume(p, TOKEN_COLON);
                value = parse_pattern(p);
            } else {
                // Shorthand: field name is also the binder
                value = ast_new(AST_IDENT);
                value->data.ident.name = strdup(fname);
            }
            ASTNode *field_init = ast_new(AST_FIELD_INIT);
            field_init->data.field_init.name = fname;
            field_init->data.field_init.value = value;
            fields[field_count++] = field_init;
            if (p->current.type == TOKEN_COMMA) {
                consume(p, TOKEN_COMMA);
            }
        }
        consume(p, TOKEN_RBRACE);
        ASTNode *node = ast_new(AST_STRUCT_INIT);
        node->data.struct_init.struct_name = name;
        node->data.struct_init.fields = fields;
        node->data.struct_init.field_count = field_count;
        return node;
    }
    
    ASTNode *node = ast_new(AST_IDENT);
    node->data.ident.name = name;
    return node;
}

ASTNode *parse_expression(Parser *p);

static ASTNode *parse_primary(Parser *p, int allow_struct_init) {
    if (p->current.type == TOKEN_UNSAFE) {
        consume(p, TOKEN_UNSAFE);
        return parse_primary(p, allow_struct_init); // Skip unsafe in expressions too
    }

    if (p->current.type == TOKEN_INT) {
        ASTNode *node = ast_new(AST_LITERAL);
        node->data.literal.value = strdup(p->current.text);
        consume(p, TOKEN_INT);
        return node;
    } else if (p->current.type == TOKEN_STRING) {
        ASTNode *node = ast_new(AST_STRING_LITERAL);
        node->data.string_literal.value = strdup(p->current.text);
        consume(p, TOKEN_STRING);
        return node;
    } else if (p->current.type == TOKEN_IDENT || p->current.type == TOKEN_UNDERSCORE || p->current.type == TOKEN_SELF_UPPER) {
        char *name = NULL;
        if (p->current.type == TOKEN_UNDERSCORE) {
            name = strdup("_");
            consume(p, TOKEN_UNDERSCORE);
        } else if (p->current.type == TOKEN_SELF_UPPER) {
            name = strdup("Self");
            consume(p, TOKEN_SELF_UPPER);
        } else {
            name = strdup(p->current.text);
            consume(p, TOKEN_IDENT);
        }
        
        while (p->current.type == TOKEN_COLON_COLON) {
            consume(p, TOKEN_COLON_COLON);
            if (p->current.type == TOKEN_IDENT) {
                char *member = strdup(p->current.text);
                consume(p, TOKEN_IDENT);
                char *fullname = malloc(strlen(name) + 2 + strlen(member) + 1);
                sprintf(fullname, "%s_%s", name, member);
                free(name);
                free(member);
                name = fullname;
            } else {
                break;
            }
        }
        
        if (p->current.type == TOKEN_LT) {
            char *type_params = parse_type(p);
            // Just skip for now to satisfy grammar
            free(type_params);
            goto after_ident_label;
        }
        
        after_ident_label:
        if (p->current.type == TOKEN_BANG) {
            consume(p, TOKEN_BANG);
            int capacity = 10;
            ASTNode **args = malloc(sizeof(ASTNode*) * capacity);
            int arg_count = 0;
            if (p->current.type == TOKEN_LPAREN || p->current.type == TOKEN_LBRACKET || p->current.type == TOKEN_LBRACE) {
                TokenType open = p->current.type;
                TokenType close = (open == TOKEN_LPAREN) ? TOKEN_RPAREN : (open == TOKEN_LBRACKET ? TOKEN_RBRACKET : TOKEN_RBRACE);
                consume(p, open);
                while (p->current.type != close && p->current.type != TOKEN_EOF) {
                    if (arg_count >= capacity) {
                        capacity *= 2;
                        args = realloc(args, sizeof(ASTNode*) * capacity);
                    }
                    args[arg_count++] = parse_expression(p);
                    if (p->current.type == TOKEN_COMMA) {
                        consume(p, TOKEN_COMMA);
                    }
                }
                consume(p, close);
            }
            ASTNode *node = ast_new(AST_MACRO_CALL);
            node->data.macro_call.name = name;
            node->data.macro_call.args = args;
            node->data.macro_call.arg_count = arg_count;
            return node;
        }
        
        if (p->current.type == TOKEN_LPAREN) {
            consume(p, TOKEN_LPAREN);
            int capacity = 10;
            ASTNode **args = malloc(sizeof(ASTNode*) * capacity);
            int arg_count = 0;
            while (p->current.type != TOKEN_RPAREN && p->current.type != TOKEN_EOF) {
                if (arg_count >= capacity) {
                    capacity *= 2;
                    args = realloc(args, sizeof(ASTNode*) * capacity);
                }
                args[arg_count++] = parse_expression(p);
                if (p->current.type == TOKEN_COMMA) {
                    consume(p, TOKEN_COMMA);
                }
            }
            consume(p, TOKEN_RPAREN);
            ASTNode *node = ast_new(AST_CALL);
            node->data.call.name = name;
            node->data.call.args = args;
            node->data.call.arg_count = arg_count;
            return node;
        } else if (p->current.type == TOKEN_LBRACE && p->next.type == TOKEN_IDENT) {
            if (!allow_struct_init) {
                ASTNode *node = ast_new(AST_IDENT);
                node->data.ident.name = name;
                return node;
            }
            consume(p, TOKEN_LBRACE);
            int capacity = 20;
            ASTNode **fields = malloc(sizeof(ASTNode*) * capacity);
            int field_count = 0;
            while (p->current.type != TOKEN_RBRACE && p->current.type != TOKEN_EOF) {
                if (field_count >= capacity) {
                    capacity *= 2;
                    fields = realloc(fields, sizeof(ASTNode*) * capacity);
                }
                char *fname = strdup(p->current.text);
                consume(p, TOKEN_IDENT);
                ASTNode *value = NULL;
                if (p->current.type == TOKEN_COLON) {
                    consume(p, TOKEN_COLON);
                    value = parse_expression(p);
                } else {
                    // Shorthand Point { x } -> x: x
                    value = ast_new(AST_IDENT);
                    value->data.ident.name = strdup(fname);
                }
                ASTNode *field = ast_new(AST_FIELD_INIT);
                field->data.field_init.name = fname;
                field->data.field_init.value = value;
                fields[field_count++] = field;
                if (p->current.type == TOKEN_COMMA) consume(p, TOKEN_COMMA);
            }
            consume(p, TOKEN_RBRACE);
            ASTNode *node = ast_new(AST_STRUCT_INIT);
            node->data.struct_init.struct_name = name;
            node->data.struct_init.fields = fields;
            node->data.struct_init.field_count = field_count;
            return node;
        } else if (p->current.type == TOKEN_COLON_COLON) {
            consume(p, TOKEN_COLON_COLON);
            if (p->current.type == TOKEN_LT) {
                // Turbo-fish x::<i32>
                consume(p, TOKEN_LT);
                char *type_params = parse_type(p);
                consume(p, TOKEN_GT);
                while (p->current.type == TOKEN_COLON_COLON) {
                    consume(p, TOKEN_COLON_COLON);
                    if (p->current.type == TOKEN_IDENT) {
                        char *member = strdup(p->current.text);
                        consume(p, TOKEN_IDENT);
                        char *fullname = malloc(strlen(name) + 2 + strlen(member) + 1);
                        sprintf(fullname, "%s_%s", name, member);
                        free(name);
                        free(member);
                        name = fullname;
                    } else {
                        break;
                    }
                }
                // Re-check for call after turbofish
                if (p->current.type == TOKEN_LPAREN) {
                    consume(p, TOKEN_LPAREN);
                    ASTNode **args = malloc(sizeof(ASTNode*) * 10);
                    int arg_count = 0;
                    while (p->current.type != TOKEN_RPAREN && p->current.type != TOKEN_EOF) {
                        args[arg_count++] = parse_expression(p);
                        if (p->current.type == TOKEN_COMMA) consume(p, TOKEN_COMMA);
                    }
                    consume(p, TOKEN_RPAREN);
                    ASTNode *node = ast_new(AST_CALL);
                    node->data.call.name = name;
                    node->data.call.args = args;
                    node->data.call.arg_count = arg_count;
                    return node;
                }
            } else if (p->current.type == TOKEN_IDENT) {
                char *member = strdup(p->current.text);
                consume(p, TOKEN_IDENT);
                char *fullname = malloc(strlen(name) + 2 + strlen(member) + 1);
                sprintf(fullname, "%s_%s", name, member);
                free(name);
                free(member);
                name = fullname;
                goto after_ident_label;
            }
            ASTNode *node = ast_new(AST_IDENT);
            node->data.ident.name = name;
            return node;
        } else if (p->current.type == TOKEN_LBRACE && allow_struct_init) {
            consume(p, TOKEN_LBRACE);
            ASTNode **fields = malloc(sizeof(ASTNode*) * 20);
            int field_count = 0;
            while (p->current.type != TOKEN_RBRACE && p->current.type != TOKEN_EOF) {
                char *fname = strdup(p->current.text);
                consume(p, TOKEN_IDENT);
                ASTNode *value = NULL;
                if (p->current.type == TOKEN_COLON) {
                    consume(p, TOKEN_COLON);
                    value = parse_expression(p);
                } else {
                    // Shorthand Point { x } -> x: x
                    value = ast_new(AST_IDENT);
                    value->data.ident.name = strdup(fname);
                }
                ASTNode *field = ast_new(AST_FIELD_INIT);
                field->data.field_init.name = fname;
                field->data.field_init.value = value;
                fields[field_count++] = field;
                if (p->current.type == TOKEN_COMMA) consume(p, TOKEN_COMMA);
            }
            consume(p, TOKEN_RBRACE);
            ASTNode *node = ast_new(AST_STRUCT_INIT);
            node->data.struct_init.struct_name = name;
            node->data.struct_init.fields = fields;
            node->data.struct_init.field_count = field_count;
            return node;
        } else if (p->current.type == TOKEN_BANG) {
            consume(p, TOKEN_BANG);
            consume(p, TOKEN_LPAREN);
            ASTNode **args = malloc(sizeof(ASTNode*) * 10);
            int arg_count = 0;
            while (p->current.type != TOKEN_RPAREN && p->current.type != TOKEN_EOF) {
                args[arg_count++] = parse_expression(p);
                if (p->current.type == TOKEN_COMMA) {
                    consume(p, TOKEN_COMMA);
                }
            }
            consume(p, TOKEN_RPAREN);
            ASTNode *node = ast_new(AST_MACRO_CALL);
            node->data.macro_call.name = name;
            node->data.macro_call.args = args;
            node->data.macro_call.arg_count = arg_count;
            return node;
        } else {
            ASTNode *node = ast_new(AST_IDENT);
            node->data.ident.name = name;
            return node;
        }
    } else if (p->current.type == TOKEN_STRING) {
        ASTNode *node = ast_new(AST_STRING_LITERAL);
        node->data.string_literal.value = strdup(p->current.text);
        consume(p, TOKEN_STRING);
        return node;
    } else if (p->current.type == TOKEN_SELF_LOWER) {
        ASTNode *node = ast_new(AST_IDENT);
        node->data.ident.name = strdup("self");
        consume(p, TOKEN_SELF_LOWER);
        return node;
    } else if (p->current.type == TOKEN_TRUE) {
        ASTNode *node = ast_new(AST_BOOL_LITERAL);
        node->data.bool_literal.value = 1;
        consume(p, TOKEN_TRUE);
        return node;
    } else if (p->current.type == TOKEN_FALSE) {
        ASTNode *node = ast_new(AST_BOOL_LITERAL);
        node->data.bool_literal.value = 0;
        consume(p, TOKEN_FALSE);
        return node;
    } else if (p->current.type == TOKEN_LBRACE) {
        return parse_block(p);
    } else if (p->current.type == TOKEN_LPAREN) {
        consume(p, TOKEN_LPAREN);
        if (p->current.type == TOKEN_RPAREN) {
            // The unit value '()'.
            consume(p, TOKEN_RPAREN);
            ASTNode *unit = ast_new(AST_TUPLE);
            unit->data.tuple.elements = NULL;
            unit->data.tuple.count = 0;
            return unit;
        }
        ASTNode *expr = parse_expression(p);
        consume(p, TOKEN_RPAREN);
        return expr;
    } else if (p->current.type == TOKEN_IF) {
        // Handled below but let's ensure it can be an expression
        goto if_match_expr;
    } else if (p->current.type == TOKEN_MATCH) {
        goto if_match_expr;
    } else if (p->current.type == TOKEN_INT) {
        ASTNode *node = ast_new(AST_LITERAL);
        node->data.literal.value = strdup(p->current.text);
        consume(p, TOKEN_INT);
        return node;
    } else if (p->current.type == TOKEN_CHAR) {
        ASTNode *node = ast_new(AST_CHAR_LITERAL);
        const char *t = p->current.text;
        int value = (unsigned char)t[0];
        if (t[0] == '\\') {
            switch (t[1]) {
                case 'n': value = '\n'; break;
                case 't': value = '\t'; break;
                case 'r': value = '\r'; break;
                case '0': value = 0; break;
                case '\\': value = '\\'; break;
                case '\'': value = '\''; break;
                case '"': value = '"'; break;
                case 'x': value = (int)strtol(t + 2, NULL, 16); break;
                default: value = (unsigned char)t[1]; break;
            }
        }
        node->data.char_literal.value = value;
        consume(p, TOKEN_CHAR);
        return node;
    } else if (p->current.type == TOKEN_LBRACKET) {
        consume(p, TOKEN_LBRACKET);
        int capacity = 8;
        ASTNode **elements = malloc(sizeof(ASTNode*) * capacity);
        int count = 0;
        while (p->current.type != TOKEN_RBRACKET && p->current.type != TOKEN_EOF) {
            if (count >= capacity) {
                capacity *= 2;
                elements = realloc(elements, sizeof(ASTNode*) * capacity);
            }
            elements[count++] = parse_expression(p);
            if (p->current.type == TOKEN_COMMA) consume(p, TOKEN_COMMA);
            else break;
        }
        consume(p, TOKEN_RBRACKET);
        ASTNode *node = ast_new(AST_ARRAY_LITERAL);
        node->data.array_literal.elements = elements;
        node->data.array_literal.count = count;
        return node;
    } else if (p->current.type == TOKEN_PIPE || p->current.type == TOKEN_BAR || p->current.type == TOKEN_BAR_BAR) {
        int capacity = 4;
        ASTNode **cparams = malloc(sizeof(ASTNode*) * capacity);
        int *crefs = malloc(sizeof(int) * capacity);
        int ccount = 0;
        if (p->current.type == TOKEN_BAR_BAR) {
            consume(p, TOKEN_BAR_BAR);
        } else {
            consume(p, p->current.type);
            while (p->current.type != TOKEN_PIPE && p->current.type != TOKEN_BAR && p->current.type != TOKEN_EOF) {
                if (ccount >= capacity) {
                    capacity *= 2;
                    cparams = realloc(cparams, sizeof(ASTNode*) * capacity);
                    crefs = realloc(crefs, sizeof(int) * capacity);
                }
                int by_ref = 0;
                if (p->current.type == TOKEN_AMP) {
                    consume(p, TOKEN_AMP);
                    by_ref = 1;
                }
                ASTNode *param = ast_new(AST_PARAM);
                param->data.param.name = strdup(p->current.text);
                param->data.param.type_name = NULL;
                consume(p, TOKEN_IDENT);
                if (p->current.type == TOKEN_COLON) {
                    consume(p, TOKEN_COLON);
                    param->data.param.type_name = parse_type(p);
                }
                cparams[ccount] = param;
                crefs[ccount] = by_ref;
                ccount++;
                if (p->current.type == TOKEN_COMMA) consume(p, TOKEN_COMMA);
                else break;
            }
            consume(p, p->current.type == TOKEN_BAR ? TOKEN_BAR : TOKEN_PIPE);
        }
        ASTNode *body = parse_expression(p);
        ASTNode *node = ast_new(AST_CLOSURE);
        node->data.closure.params = cparams;
        node->data.closure.pattern_ref = crefs;
        node->data.closure.param_count = ccount;
        node->data.closure.body = body;
        return node;
    } else if (p->current.type == TOKEN_RETURN) {
        consume(p, TOKEN_RETURN);
        ASTNode *value = NULL;
        if (p->current.type != TOKEN_COMMA && p->current.type != TOKEN_SEMICOLON && p->current.type != TOKEN_RBRACE && p->current.type != TOKEN_RPAREN) {
            value = parse_expression(p);
        }
        ASTNode *node = ast_new(AST_RETURN);
        node->data.ret_stmt.value = value;
        return node;
    } else if (p->current.type == TOKEN_LOOP) {
        goto if_match_expr;
    } else {
        // Fallthrough or error
    }

if_match_expr:
    if (p->current.type == TOKEN_LOOP) {
        // 'loop { ... }' is lowered to 'while true { ... }'
        consume(p, TOKEN_LOOP);
        ASTNode *body = parse_block(p);
        ASTNode *cond = ast_new(AST_BOOL_LITERAL);
        cond->data.bool_literal.value = 1;
        ASTNode *node = ast_new(AST_WHILE);
        node->data.while_loop.condition = cond;
        node->data.while_loop.body = body;
        return node;
    }
    if (p->current.type == TOKEN_IF && p->next.type == TOKEN_LET) {
        // 'if let PAT = EXPR { A } else { B }' is lowered to 'match EXPR { PAT => { A }, _ => { B } }'
        consume(p, TOKEN_IF);
        consume(p, TOKEN_LET);
        ASTNode *pattern = parse_pattern(p);
        consume(p, TOKEN_EQUAL);
        ASTNode *scrutinee = parse_expression_no_struct(p);
        ASTNode *then_branch = parse_block(p);
        ASTNode *else_branch = NULL;
        if (p->current.type == TOKEN_ELSE) {
            consume(p, TOKEN_ELSE);
            if (p->current.type == TOKEN_IF) else_branch = parse_statement(p);
            else else_branch = parse_block(p);
        }
        if (!else_branch) else_branch = ast_new(AST_BLOCK);
        ASTNode **arms = malloc(sizeof(ASTNode*) * 2);
        ASTNode *arm1 = ast_new(AST_MATCH_ARM);
        arm1->data.match_arm.pattern = pattern;
        arm1->data.match_arm.body = then_branch;
        ASTNode *wild = ast_new(AST_IDENT);
        wild->data.ident.name = strdup("_");
        ASTNode *arm2 = ast_new(AST_MATCH_ARM);
        arm2->data.match_arm.pattern = wild;
        arm2->data.match_arm.body = else_branch;
        arms[0] = arm1;
        arms[1] = arm2;
        ASTNode *node = ast_new(AST_MATCH);
        node->data.match_stmt.expr = scrutinee;
        node->data.match_stmt.arms = arms;
        node->data.match_stmt.arm_count = 2;
        return node;
    }
    if (p->current.type == TOKEN_IF) {
        consume(p, TOKEN_IF);
        ASTNode *condition = parse_expression_no_struct(p);
        ASTNode *then_branch = parse_block(p);
        ASTNode *else_branch = NULL;
        if (p->current.type == TOKEN_ELSE) {
            consume(p, TOKEN_ELSE);
            if (p->current.type == TOKEN_IF) {
                else_branch = parse_statement(p);
            } else {
                else_branch = parse_block(p);
            }
        }
        ASTNode *node = ast_new(AST_IF);
        node->data.if_stmt.condition = condition;
        node->data.if_stmt.then_branch = then_branch;
        node->data.if_stmt.else_branch = else_branch;
        return node;
    } else if (p->current.type == TOKEN_WHILE) {
        consume(p, TOKEN_WHILE);
        ASTNode *condition = parse_expression_no_struct(p);
        ASTNode *body = parse_block(p);
        ASTNode *node = ast_new(AST_WHILE);
        node->data.while_loop.condition = condition;
        node->data.while_loop.body = body;
        return node;
    } else if (p->current.type == TOKEN_FOR) {
        consume(p, TOKEN_FOR);
        char *var_name = strdup(p->current.text);
        consume(p, TOKEN_IDENT);
        consume(p, TOKEN_IN);
        ASTNode *iterable = parse_expression_no_struct(p);
        ASTNode *body = parse_block(p);
        
        ASTNode *for_node = ast_new(AST_FOR_STMT);
        for_node->data.for_loop.var_name = var_name;
        for_node->data.for_loop.iterable = iterable;
        for_node->data.for_loop.body = body;
        return for_node;
    } else if (p->current.type == TOKEN_MATCH) {
        consume(p, TOKEN_MATCH);
        ASTNode *expr = parse_expression_no_struct(p);
        consume(p, TOKEN_LBRACE);
        ASTNode **arms = malloc(sizeof(ASTNode*) * 20);
        int arm_count = 0;
        while (p->current.type != TOKEN_RBRACE && p->current.type != TOKEN_EOF) {
            // Parse the first pattern of the arm
            ASTNode *pattern = parse_pattern(p);
            
            // Handle or-patterns (e.g., 1 | 2 | 3)
            ASTNode **or_patterns = NULL;
            int or_pattern_count = 0;
            while (p->current.type == TOKEN_BAR) {
                consume(p, TOKEN_BAR);
                if (or_patterns == NULL) {
                    or_patterns = malloc(sizeof(ASTNode*) * 10);
                    or_patterns[or_pattern_count++] = pattern;
                }
                ASTNode *next_pattern = parse_pattern(p);
                or_patterns[or_pattern_count++] = next_pattern;
            }
            
            // Guard expression sits between the pattern and '=>' (pattern if cond => body)
            ASTNode *guard_expr = NULL;
            if (p->current.type == TOKEN_IF) {
                consume(p, TOKEN_IF);
                guard_expr = parse_expression(p);
            }

            if (p->current.type == TOKEN_FAT_ARROW) consume(p, TOKEN_FAT_ARROW);
            else {
                 parser_error_count++;
                 fprintf(stderr, "Expected => at line %d, got %d ('%s')\n", p->current.line, p->current.type, p->current.text);
                 lexer_next_token(p->lexer);
                 p->current = p->next;
                 p->next = lexer_next_token(p->lexer);
                 continue;
            }

            ASTNode *body;
            if (p->current.type == TOKEN_LBRACE) {
                body = parse_block(p);
            } else {
                body = parse_expression(p);
                if (p->current.type == TOKEN_COMMA) consume(p, TOKEN_COMMA);
            }

            ASTNode *arm = ast_new(AST_MATCH_ARM);
            arm->data.match_arm.pattern = pattern;
            arm->data.match_arm.body = body;
            arm->data.match_arm.guard_expr = guard_expr;
            arm->data.match_arm.or_patterns = or_patterns;
            arm->data.match_arm.or_pattern_count = or_pattern_count;
            arms[arm_count++] = arm;
            if (p->current.type == TOKEN_COMMA) consume(p, TOKEN_COMMA);
            if (arm_count >= 20) {
                arms = realloc(arms, sizeof(ASTNode*) * (arm_count + 20));
            }
        }
        consume(p, TOKEN_RBRACE);
        ASTNode *node = ast_new(AST_MATCH);
        node->data.match_stmt.expr = expr;
        node->data.match_stmt.arms = arms;
        node->data.match_stmt.arm_count = arm_count;
        return node;
    }
    
    parser_error_count++;
    fprintf(stderr, "Unexpected token in parse_primary: type %d ('%s') at line %d\n", p->current.type, p->current.text ? p->current.text : "NULL", p->current.line);
    fflush(stderr);
    Token t = p->current;
    p->current = p->next;
    p->next = lexer_next_token(p->lexer);
    ASTNode *err = ast_new(AST_IDENT);
    err->data.ident.name = strdup(t.text ? t.text : "error");
    token_free(t);
    return err;
}

static int get_precedence(TokenType type) {
    switch (type) {
        case TOKEN_DOT: return 10;
        case TOKEN_AMP: return 9;
        case TOKEN_EQUAL: return 1;
        case TOKEN_DOT_DOT:
        case TOKEN_DOT_DOT_EQ: return 2;
        case TOKEN_BAR_BAR: return 3;
        case TOKEN_AMP_AMP: return 4;
        case TOKEN_EQ_EQ:
        case TOKEN_BANG_EQ: return 5;
        case TOKEN_LT:
        case TOKEN_LT_EQ:
        case TOKEN_GT:
        case TOKEN_GT_EQ: return 6;
        case TOKEN_PLUS:
        case TOKEN_MINUS: return 8;
        case TOKEN_STAR:
        case TOKEN_SLASH:
        case TOKEN_MOD_OP: return 9;
        default: return 0;
    }
}

static ASTNode *parse_postfix_as(Parser *p, int allow_struct_init, int allow_as) {
    ASTNode *left = parse_primary(p, allow_struct_init);

    while (1) {
        if (allow_as && p->current.type == TOKEN_AS) {
            consume(p, TOKEN_AS);
            char *type_name = parse_type(p);
            ASTNode *node = ast_new(AST_CAST);
            node->data.cast.expr = left;
            node->data.cast.type_name = type_name;
            left = node;
            continue;
        }

        if (p->current.type == TOKEN_LBRACKET) {
            consume(p, TOKEN_LBRACKET);
            ASTNode *index = parse_expression(p);
            consume(p, TOKEN_RBRACKET);
            ASTNode *node = ast_new(AST_INDEX);
            node->data.index.base = left;
            node->data.index.index = index;
            left = node;
            continue;
        }

        if (p->current.type == TOKEN_DOT) {
            consume(p, TOKEN_DOT);
            char *field_name = strdup(p->current.text);
            consume(p, TOKEN_IDENT);
            if (p->current.type == TOKEN_LPAREN) {
                consume(p, TOKEN_LPAREN);
                ASTNode **args = malloc(sizeof(ASTNode*) * 10);
                int arg_count = 0;
                while (p->current.type != TOKEN_RPAREN && p->current.type != TOKEN_EOF) {
                    args[arg_count++] = parse_expression(p);
                    if (p->current.type == TOKEN_COMMA) {
                        consume(p, TOKEN_COMMA);
                    }
                }
                consume(p, TOKEN_RPAREN);
                ASTNode *node = ast_new(AST_METHOD_CALL);
                node->data.method_call.receiver = left;
                node->data.method_call.method_name = field_name;
                node->data.method_call.args = args;
                node->data.method_call.arg_count = arg_count;
                left = node;
            } else {
                ASTNode *node = ast_new(AST_FIELD_ACCESS);
                node->data.field_access.receiver = left;
                node->data.field_access.field_name = field_name;
                left = node;
            }
            continue;
        }
        break;
    }
    return left;
}

static ASTNode *parse_postfix(Parser *p, int allow_struct_init) {
    return parse_postfix_as(p, allow_struct_init, 1);
}

static ASTNode *parse_unary_as(Parser *p, int allow_struct_init, int allow_as) {
    if (p->current.type == TOKEN_BANG || p->current.type == TOKEN_MINUS || p->current.type == TOKEN_STAR || p->current.type == TOKEN_AMP) {
        TokenType type = p->current.type;
        char *op = strdup(p->current.text);
        consume(p, type);
        
        char buf[32] = {0};
        strcpy(buf, op);
        if (type == TOKEN_AMP && p->current.type == TOKEN_MUT) {
            strcat(buf, "mut ");
            consume(p, TOKEN_MUT);
            free(op);
            op = strdup(buf);
        }
        
        ASTNode *expr = parse_unary_as(p, allow_struct_init, 0);
        ASTNode *node = ast_new(AST_UNOP);
        node->data.unop.op = op;
        node->data.unop.expr = expr;
        while (allow_as && p->current.type == TOKEN_AS) {
            consume(p, TOKEN_AS);
            char *type_name = parse_type(p);
            ASTNode *cast = ast_new(AST_CAST);
            cast->data.cast.expr = node;
            cast->data.cast.type_name = type_name;
            node = cast;
        }
        return node;
    }
    return parse_postfix_as(p, allow_struct_init, allow_as);
}

static ASTNode *parse_unary(Parser *p, int allow_struct_init) {
    return parse_unary_as(p, allow_struct_init, 1);
}

// True when the next token starts exactly where the current one ends, on the same line.
static int tokens_adjacent(Parser *p) {
    return p->next.line == p->current.line && p->next.col == p->current.col + (int)strlen(p->current.text);
}

static ASTNode *parse_expression_precedence(Parser *p, int min_precedence, int allow_struct_init) {
    ASTNode *left = parse_unary(p, allow_struct_init);

    while (1) {
        int precedence = get_precedence(p->current.type);
        char *op = NULL;
        int extra_token = 0;
        if ((p->current.type == TOKEN_PLUS || p->current.type == TOKEN_MINUS || p->current.type == TOKEN_STAR ||
             p->current.type == TOKEN_SLASH || p->current.type == TOKEN_MOD_OP) &&
            p->next.type == TOKEN_EQUAL && tokens_adjacent(p)) {
            // Compound assignment: +=, -=, *=, /=, %=
            precedence = 1;
            op = malloc(3);
            snprintf(op, 3, "%s=", p->current.text);
            extra_token = 1;
        } else if (p->current.type == TOKEN_GT && p->next.type == TOKEN_GT && tokens_adjacent(p)) {
            precedence = 7;
            op = strdup(">>");
            extra_token = 1;
        } else if (p->current.type == TOKEN_LT && p->next.type == TOKEN_LT && tokens_adjacent(p)) {
            precedence = 7;
            op = strdup("<<");
            extra_token = 1;
        }
        if (precedence == 0 || precedence < min_precedence || p->current.type == TOKEN_DOT) {
            free(op);
            break;
        }

        TokenType type = p->current.type;
        if (!op) op = strdup(p->current.text);
        consume(p, type);
        if (extra_token) consume(p, p->current.type);

        ASTNode *right = parse_expression_precedence(p, precedence + 1, allow_struct_init);

        ASTNode *node = ast_new(AST_BINOP);
        node->data.binop.op = op;
        node->data.binop.left = left;
        node->data.binop.right = right;
        left = node;
    }

    return left;
}

ASTNode *parse_expression(Parser *p) {
    return parse_expression_precedence(p, 1, 1);
}

static ASTNode *parse_expression_no_struct(Parser *p) {
    return parse_expression_precedence(p, 1, 0);
}

static ASTNode *parse_primary(Parser *p, int allow_struct_init);

ASTNode *parse_statement(Parser *p) {
    while (p->current.type == TOKEN_PUB) consume(p, TOKEN_PUB);

    if (p->current.type == TOKEN_UNSAFE) {
        consume(p, TOKEN_UNSAFE);
        ASTNode *stmt = parse_statement(p);
        // Maybe wrap in a special UNSAFE node if needed, 
        // but for now let's just mark the block or statement if we had a flag.
        if (stmt && stmt->type == AST_BLOCK && p->current.type == TOKEN_SEMICOLON) {
            consume(p, TOKEN_SEMICOLON);
        }
        return stmt;
    }
    
    if (p->current.type == TOKEN_IF || p->current.type == TOKEN_WHILE || p->current.type == TOKEN_LOOP || p->current.type == TOKEN_MATCH || p->current.type == TOKEN_LBRACE || p->current.type == TOKEN_FOR) {
        return parse_primary(p, 1);
    }

    if (p->current.type == TOKEN_FN) return parse_function(p);
    if (p->current.type == TOKEN_STRUCT) return parse_struct(p);
    if (p->current.type == TOKEN_IMPL) return parse_impl(p);
    if (p->current.type == TOKEN_TRAIT) return parse_trait(p);
    if (p->current.type == TOKEN_MOD) return parse_mod(p);
    if (p->current.type == TOKEN_ENUM) return parse_enum(p);
    if (p->current.type == TOKEN_USE) return parse_use(p);
    if (p->current.type == TOKEN_MACRO_RULES) return parse_macro_rules(p);

    if (p->current.type == TOKEN_LET) {
        consume(p, TOKEN_LET);
        if (p->current.type == TOKEN_MUT) {
            consume(p, TOKEN_MUT);
        }
        
        ASTNode *pattern = parse_pattern(p);
        char *type_name = NULL;
        if (p->current.type == TOKEN_COLON) {
            consume(p, TOKEN_COLON);
            type_name = parse_type(p);
        }
        ASTNode *init = NULL;
        if (p->current.type == TOKEN_EQUAL) {
            consume(p, TOKEN_EQUAL);
            init = parse_expression(p);
        }
        consume(p, TOKEN_SEMICOLON);
        
        if (pattern->type == AST_IDENT) {
            ASTNode *node = ast_new(AST_VAR_DECL);
            node->data.var_decl.name = pattern->data.ident.name;
            node->data.var_decl.type_name = type_name;
            node->data.var_decl.init = init;
            // Note: pattern->data.ident.name is now owned by var_decl
            free(pattern);
            return node;
        } else {
            // General pattern in let: let (x, y) = ... or let Message::Write(text) = ...
            // This requires more complex codegen (like a match with one arm)
            // For now, let's just wrap it in a special node or reuse AST_VAR_DECL with a pattern
            ASTNode *node = ast_new(AST_VAR_DECL);
            node->data.var_decl.name = strdup("_pat"); // Dummy name
            node->data.var_decl.type_name = type_name;
            node->data.var_decl.init = init;
            // We'd need to extend AST_VAR_DECL to store the pattern
            return node;
        }
    } else if (p->current.type == TOKEN_TYPE) {
        return parse_type_alias(p);
    } else if (p->current.type == TOKEN_CONST) {
        return parse_const(p);
    } else if (p->current.type == TOKEN_RETURN) {
        consume(p, TOKEN_RETURN);
        ASTNode *value = NULL;
        if (p->current.type != TOKEN_SEMICOLON) {
            value = parse_expression(p);
        }
        consume(p, TOKEN_SEMICOLON);
        ASTNode *node = ast_new(AST_RETURN);
        node->data.ret_stmt.value = value;
        return node;
    } else {
        ASTNode *expr = parse_expression(p);
        if (p->current.type == TOKEN_SEMICOLON) {
            consume(p, TOKEN_SEMICOLON);
        }
        return expr;
    }
}

ASTNode *parse_type_alias(Parser *p) {
    consume(p, TOKEN_TYPE);
    char *name = strdup(p->current.text);
    consume(p, TOKEN_IDENT);
    
    // Support generic parameters for type alias
    if (p->current.type == TOKEN_LT) {
        consume(p, TOKEN_LT);
        while (p->current.type != TOKEN_GT && p->current.type != TOKEN_EOF) {
            consume(p, p->current.type); // Just skip for now to match other generic parsing
        }
        consume(p, TOKEN_GT);
    }

    if (p->current.type == TOKEN_COLON) {
        // Type bounds on alias? Unlikely but let's be safe
        consume(p, TOKEN_COLON);
        int depth = 0;
        while (p->current.type != TOKEN_EOF) {
            if (p->current.type == TOKEN_LT) depth++;
            if (p->current.type == TOKEN_GT) depth--;
            
            if (depth == 0 && (p->current.type == TOKEN_EQUAL || p->current.type == TOKEN_SEMICOLON || p->current.type == TOKEN_LBRACE)) {
                break;
            }
            consume(p, p->current.type);
        }
    }

    if (p->current.type == TOKEN_EQUAL) {
        consume(p, TOKEN_EQUAL);
        char *type_name = parse_type(p);
        consume(p, TOKEN_SEMICOLON);
        
        ASTNode *node = ast_new(AST_TYPE_ALIAS);
        node->data.type_alias.name = name;
        node->data.type_alias.type_name = type_name;
        return node;
    } else if (p->current.type == TOKEN_SEMICOLON) {
        // Associated type in trait: type Item;
        consume(p, TOKEN_SEMICOLON);
        ASTNode *node = ast_new(AST_TYPE_ALIAS);
        node->data.type_alias.name = name;
        node->data.type_alias.type_name = strdup("void*"); // Stub
        return node;
    } else {
        // Just skip unexpected tokens until semicolon
        while (p->current.type != TOKEN_SEMICOLON && p->current.type != TOKEN_EOF) {
            lexer_next_token(p->lexer);
            p->current = p->next;
            p->next = lexer_next_token(p->lexer);
        }
        if (p->current.type == TOKEN_SEMICOLON) consume(p, TOKEN_SEMICOLON);
        ASTNode *node = ast_new(AST_TYPE_ALIAS);
        node->data.type_alias.name = name;
        node->data.type_alias.type_name = strdup("void*"); // Stub
        return node;
    }
}

ASTNode *parse_const(Parser *p) {
    consume(p, TOKEN_CONST);
    char *name = strdup(p->current.text);
    consume(p, TOKEN_IDENT);
    consume(p, TOKEN_COLON);
    char *type_name = parse_type(p);
    
    ASTNode *value = NULL;
    if (p->current.type == TOKEN_EQUAL) {
        consume(p, TOKEN_EQUAL);
        value = parse_expression(p);
    }
    consume(p, TOKEN_SEMICOLON);
    
    ASTNode *node = ast_new(AST_CONST);
    node->data.const_decl.name = name;
    node->data.const_decl.type_name = type_name;
    node->data.const_decl.value = value;
    return node;
}

ASTNode *parse_trait(Parser *p) {
    consume(p, TOKEN_TRAIT);
    char *name = strdup(p->current.text);
    consume(p, TOKEN_IDENT);
    consume(p, TOKEN_LBRACE);
    
    int capacity = 20;
    ASTNode **items = malloc(sizeof(ASTNode*) * capacity);
    int item_count = 0;
    while (p->current.type != TOKEN_RBRACE && p->current.type != TOKEN_EOF) {
        if (item_count >= capacity) {
            capacity *= 2;
            items = realloc(items, sizeof(ASTNode*) * capacity);
        }
        if (p->current.type == TOKEN_FN) {
            items[item_count++] = parse_function(p);
        } else if (p->current.type == TOKEN_TYPE) {
            items[item_count++] = parse_type_alias(p);
        } else if (p->current.type == TOKEN_CONST) {
            items[item_count++] = parse_const(p);
        } else if (p->current.type == TOKEN_SEMICOLON) {
            consume(p, TOKEN_SEMICOLON);
        } else {
             // Skip unexpected
             token_free(p->current);
             p->current = p->next;
             p->next = lexer_next_token(p->lexer);
        }
    }
    consume(p, TOKEN_RBRACE);
    
    ASTNode *node = ast_new(AST_TRAIT);
    node->data.trait_decl.name = name;
    node->data.trait_decl.methods = items;
    node->data.trait_decl.method_count = item_count;
    return node;
}

ASTNode *parse_mod(Parser *p) {
    consume(p, TOKEN_MOD);
    char *name = strdup(p->current.text ? p->current.text : "NULL");
    consume(p, TOKEN_IDENT);
    
    ASTNode *body = NULL;
    if (p->current.type == TOKEN_LBRACE) {
        consume(p, TOKEN_LBRACE);
        body = ast_new(AST_BLOCK);
        int capacity = 100;
        body->data.block.statements = malloc(sizeof(ASTNode*) * capacity);
        body->data.block.count = 0;
        while (p->current.type != TOKEN_RBRACE && p->current.type != TOKEN_EOF) {
            if (body->data.block.count >= capacity) {
                capacity *= 2;
                body->data.block.statements = realloc(body->data.block.statements, sizeof(ASTNode*) * capacity);
            }
            body->data.block.statements[body->data.block.count++] = parse_statement(p);
        }
        consume(p, TOKEN_RBRACE);
    } else {
        consume(p, TOKEN_SEMICOLON);
    }
    
    ASTNode *node = ast_new(AST_MOD);
    node->data.module.name = name;
    node->data.module.body = body;
    return node;
}

ASTNode *parse_use(Parser *p) {
    consume(p, TOKEN_USE);
    int capacity = 512;
    char *path = malloc(capacity);
    path[0] = '\0';
    int brace_depth = 0;
    while (p->current.type == TOKEN_IDENT || p->current.type == TOKEN_COLON_COLON || p->current.type == TOKEN_STAR ||
           p->current.type == TOKEN_SELF_LOWER || p->current.type == TOKEN_SELF_UPPER || p->current.type == TOKEN_CRATE ||
           p->current.type == TOKEN_LBRACE || (brace_depth > 0 && (p->current.type == TOKEN_RBRACE || p->current.type == TOKEN_COMMA || p->current.type == TOKEN_AS))) {
        if (strlen(path) + strlen(p->current.text) + 2 >= capacity) {
            capacity *= 2;
            path = realloc(path, capacity);
        }
        if (p->current.type == TOKEN_LBRACE) brace_depth++;
        if (p->current.type == TOKEN_RBRACE) brace_depth--;
        strcat(path, p->current.text);
        if (p->current.type == TOKEN_COMMA || p->current.type == TOKEN_AS) strcat(path, " ");
        consume(p, p->current.type);
        if (brace_depth == 0 && p->current.type == TOKEN_SEMICOLON) break;
    }
    consume(p, TOKEN_SEMICOLON);
    
    ASTNode *node = ast_new(AST_USE);
    node->data.use_stmt.path = path;
    return node;
}

ASTNode *parse_macro_rules(Parser *p) {
    consume(p, TOKEN_MACRO_RULES);
    consume(p, TOKEN_BANG);
    char *name = strdup(p->current.text);
    consume(p, TOKEN_IDENT);
    
    // We need to capture the raw body for expansion.
    // For now, let's capture the tokens between { and } as a string or a list of tokens.
    // Since we only have body_text, let's try to reconstruct it.
    char *body = malloc(16384);
    body[0] = '\0';
    
    if (p->current.type == TOKEN_LBRACE || p->current.type == TOKEN_LPAREN || p->current.type == TOKEN_LBRACKET) {
        TokenType open = p->current.type;
        TokenType close = (open == TOKEN_LBRACE) ? TOKEN_RBRACE : (open == TOKEN_LPAREN ? TOKEN_RPAREN : TOKEN_RBRACKET);
        
        strcat(body, p->current.text);
        consume(p, open);
        int nest_count = 1;
        while (nest_count > 0 && p->current.type != TOKEN_EOF) {
            if (strlen(body) + strlen(p->current.text) + 2 >= 16384) {
                // Buffer overflow protection
                break;
            }
            strcat(body, " ");
            strcat(body, p->current.text);
            if (p->current.type == open) nest_count++;
            else if (p->current.type == close) nest_count--;
            consume(p, p->current.type);
        }
    }
    
    ASTNode *node = ast_new(AST_MACRO_RULES);
    node->data.macro_rules.name = name;
    node->data.macro_rules.body_text = body;
    return node;
}

ASTNode *parse_block(Parser *p) {
    if (p->current.type != TOKEN_LBRACE) return NULL;
    consume(p, TOKEN_LBRACE);
    ASTNode *node = ast_new(AST_BLOCK);
    int capacity = 100;
    node->data.block.statements = malloc(sizeof(ASTNode*) * capacity);
    node->data.block.count = 0;
    while (p->current.type != TOKEN_RBRACE && p->current.type != TOKEN_EOF) {
        if (node->data.block.count >= capacity) {
            capacity *= 2;
            node->data.block.statements = realloc(node->data.block.statements, sizeof(ASTNode*) * capacity);
        }
        node->data.block.statements[node->data.block.count++] = parse_statement(p);
    }
    consume(p, TOKEN_RBRACE);
    return node;
}

ASTNode *parse_struct(Parser *p) {
    consume(p, TOKEN_STRUCT);
    char *name = strdup(p->current.text);
    consume(p, TOKEN_IDENT);
    
    ASTNode *node = ast_new(AST_STRUCT_DECL);
    node->data.struct_decl.name = name;
    node->data.struct_decl.is_generic = 0;
    node->data.struct_decl.is_specialized = 0;

    parse_generic_params_with_bounds(p, &node->data.struct_decl.generic_params, &node->data.struct_decl.generic_bounds, &node->data.struct_decl.generic_bounds_counts, &node->data.struct_decl.generic_param_count);
    if (node->data.struct_decl.generic_param_count > 0) node->data.struct_decl.is_generic = 1;

    parse_where_clause(p, &node->data.struct_decl.where_clauses, &node->data.struct_decl.where_clause_count);

    if (p->current.type == TOKEN_SEMICOLON) {
        // Unit struct: struct Foo;
        consume(p, TOKEN_SEMICOLON);
        node->data.struct_decl.fields = NULL;
        node->data.struct_decl.field_count = 0;
        return node;
    }
    
    if (p->current.type == TOKEN_LPAREN) {
        // Tuple struct: struct Foo(i32, i32);
        consume(p, TOKEN_LPAREN);
        int capacity = 10;
        ASTNode **fields = malloc(sizeof(ASTNode*) * capacity);
        int field_count = 0;
        while (p->current.type != TOKEN_RPAREN && p->current.type != TOKEN_EOF) {
            if (field_count >= capacity) {
                capacity *= 2;
                fields = realloc(fields, sizeof(ASTNode*) * capacity);
            }
            ASTNode *field = ast_new(AST_PARAM);
            field->data.param.name = malloc(16);
            sprintf(field->data.param.name, "_%d", field_count);
            field->data.param.type_name = parse_type(p);
            fields[field_count++] = field;
            if (p->current.type == TOKEN_COMMA) consume(p, TOKEN_COMMA);
        }
        consume(p, TOKEN_RPAREN);
        consume(p, TOKEN_SEMICOLON);
        node->data.struct_decl.fields = fields;
        node->data.struct_decl.field_count = field_count;
        return node;
    }

    consume(p, TOKEN_LBRACE);
    
    int capacity = 20;
    ASTNode **fields = malloc(sizeof(ASTNode*) * capacity);
    int field_count = 0;
    while (p->current.type != TOKEN_RBRACE && p->current.type != TOKEN_EOF) {
        if (field_count >= capacity) {
            capacity *= 2;
            fields = realloc(fields, sizeof(ASTNode*) * capacity);
        }
        char *fname = strdup(p->current.text);
        consume(p, TOKEN_IDENT);
        consume(p, TOKEN_COLON);
        char *ftype = parse_type(p);
        
        ASTNode *field = ast_new(AST_PARAM); // Reuse AST_PARAM for struct fields
        field->data.param.name = fname;
        field->data.param.type_name = ftype;
        fields[field_count++] = field;
        
        if (p->current.type == TOKEN_COMMA) {
            consume(p, TOKEN_COMMA);
        }
    }
    consume(p, TOKEN_RBRACE);
    
    node->data.struct_decl.fields = fields;
    node->data.struct_decl.field_count = field_count;
    return node;
}

ASTNode *parse_impl(Parser *p) {
    consume(p, TOKEN_IMPL);
    
    char **generic_params = NULL;
    ASTNode ***generic_bounds = NULL;
    int *generic_bounds_counts = NULL;
    int generic_param_count = 0;
    parse_generic_params_with_bounds(p, &generic_params, &generic_bounds, &generic_bounds_counts, &generic_param_count);
    
    char *trait_name = NULL;
    char *struct_name = NULL;
    
    // Check for impl Trait for Type
    // or impl Type
    
    while (p->current.type != TOKEN_LBRACE && p->current.type != TOKEN_WHERE && p->current.type != TOKEN_EOF) {
        if (p->current.type == TOKEN_IDENT) {
            if (struct_name) {
                if (trait_name) free(trait_name);
                trait_name = struct_name;
            }
            struct_name = strdup(p->current.text);
            consume(p, TOKEN_IDENT);
        } else if (p->current.type == TOKEN_LT) {
            // Skip generic args properly
            int depth = 0;
            while (p->current.type != TOKEN_EOF) {
                if (p->current.type == TOKEN_LT) depth++;
                else if (p->current.type == TOKEN_GT) depth--;
                consume(p, p->current.type);
                if (depth == 0) break;
            }
        } else if (p->current.type == TOKEN_FOR) {
            consume(p, TOKEN_FOR);
        } else {
             // Unexpected token, just consume it to avoid infinite loop
             consume(p, p->current.type);
        }
    }
    
    // If we have both, and the last thing before { wasn't 'for', then it's impl Type
    // but our simple logic above needs to be careful.
    // Let's just use the last ident as struct_name for now.

    ASTNode **where_clauses = NULL;
    int where_clause_count = 0;
    parse_where_clause(p, &where_clauses, &where_clause_count);
    
    if (p->current.type != TOKEN_LBRACE && p->current.type != TOKEN_WHERE) {
        fprintf(stderr, "Error: Expected '{' or 'where' for impl block at line %d, got token type %d ('%s')\n", p->current.line, p->current.type, p->current.text ? p->current.text : "NULL");
        // Try to skip until { or where
        while (p->current.type != TOKEN_LBRACE && p->current.type != TOKEN_WHERE && p->current.type != TOKEN_EOF) {
            lexer_next_token(p->lexer);
            p->current = p->next;
            p->next = lexer_next_token(p->lexer);
        }
    }
    
    if (p->current.type == TOKEN_WHERE) {
        parse_where_clause(p, &where_clauses, &where_clause_count);
    }
    
    consume(p, TOKEN_LBRACE);
    
    int capacity = 50;
    ASTNode **items = malloc(sizeof(ASTNode*) * capacity);
    int item_count = 0;
    while (p->current.type != TOKEN_RBRACE && p->current.type != TOKEN_EOF) {
        if (item_count >= capacity) {
            capacity *= 2;
            items = realloc(items, sizeof(ASTNode*) * capacity);
        }
        while (p->current.type == TOKEN_PUB || p->current.type == TOKEN_UNSAFE) {
            consume(p, p->current.type);
        }
        if (p->current.type == TOKEN_RBRACE) break;
        
        // fprintf(stderr, "Impl block item starting with token type %d ('%s') at line %d\n", p->current.type, p->current.text ? p->current.text : "NULL", p->current.line);
        // fflush(stderr);

        if (p->current.type == TOKEN_FN) {
            items[item_count++] = parse_function(p);
        } else if (p->current.type == TOKEN_TYPE) {
            items[item_count++] = parse_type_alias(p);
        } else if (p->current.type == TOKEN_CONST) {
            items[item_count++] = parse_const(p);
        } else if (p->current.type == TOKEN_SEMICOLON) {
            consume(p, TOKEN_SEMICOLON);
        } else {
             fprintf(stderr, "Skipping unexpected token %d ('%s') in impl block at line %d\n", p->current.type, p->current.text ? p->current.text : "NULL", p->current.line);
             fflush(stderr);
             token_free(p->current);
             p->current = p->next;
             p->next = lexer_next_token(p->lexer);
        }
    }
    consume(p, TOKEN_RBRACE);
    
    if (trait_name) {
        ASTNode *node = ast_new(AST_TRAIT_IMPL);
        node->data.trait_impl.trait_name = trait_name;
        node->data.trait_impl.struct_name = struct_name;
        node->data.trait_impl.is_generic = (generic_param_count > 0);
        node->data.trait_impl.is_specialized = 0;
        node->data.trait_impl.methods = items;
        node->data.trait_impl.method_count = item_count;
        node->data.trait_impl.generic_params = generic_params;
        node->data.trait_impl.generic_bounds = generic_bounds;
        node->data.trait_impl.generic_bounds_counts = generic_bounds_counts;
        node->data.trait_impl.generic_param_count = generic_param_count;
        node->data.trait_impl.where_clauses = where_clauses;
        node->data.trait_impl.where_clause_count = where_clause_count;
        return node;
    } else {
        ASTNode *node = ast_new(AST_IMPL);
        node->data.impl_block.struct_name = struct_name;
        node->data.impl_block.methods = items;
        node->data.impl_block.method_count = item_count;
        node->data.impl_block.generic_params = generic_params;
        node->data.impl_block.generic_param_count = generic_param_count;
        return node;
    }
}

ASTNode *parse_enum(Parser *p) {
    consume(p, TOKEN_ENUM);
    char *name = strdup(p->current.text);
    consume(p, TOKEN_IDENT);
    
    ASTNode *node = ast_new(AST_ENUM_DECL);
    node->data.enum_decl.name = name;
    node->data.enum_decl.is_generic = 0;
    node->data.enum_decl.is_specialized = 0;

    parse_generic_params_with_bounds(p, &node->data.enum_decl.generic_params, &node->data.enum_decl.generic_bounds, &node->data.enum_decl.generic_bounds_counts, &node->data.enum_decl.generic_param_count);
    if (node->data.enum_decl.generic_param_count > 0) node->data.enum_decl.is_generic = 1;

    parse_where_clause(p, &node->data.enum_decl.where_clauses, &node->data.enum_decl.where_clause_count);
    
    consume(p, TOKEN_LBRACE);
    
    int capacity = 50;
    ASTNode **variants = malloc(sizeof(ASTNode*) * capacity);
    int variant_count = 0;
    while (p->current.type != TOKEN_RBRACE && p->current.type != TOKEN_EOF) {
        if (variant_count >= capacity) {
            capacity *= 2;
            variants = realloc(variants, sizeof(ASTNode*) * capacity);
        }
        char *vname = strdup(p->current.text);
        consume(p, TOKEN_IDENT);
        
        ASTNode *variant = ast_new(AST_ENUM_VARIANT);
        variant->data.enum_variant.name = vname;
        
        if (p->current.type == TOKEN_LPAREN) {
            // Tuple variant
            consume(p, TOKEN_LPAREN);
            variant->data.enum_variant.variant_type = AST_CALL;
            ASTNode **fields = malloc(sizeof(ASTNode*) * 10);
            int field_count = 0;
            while (p->current.type != TOKEN_RPAREN && p->current.type != TOKEN_EOF) {
                ASTNode *field = ast_new(AST_PARAM);
                field->data.param.type_name = parse_type(p);
                fields[field_count++] = field;
                if (p->current.type == TOKEN_COMMA) consume(p, TOKEN_COMMA);
            }
            consume(p, TOKEN_RPAREN);
            variant->data.enum_variant.fields = fields;
            variant->data.enum_variant.field_count = field_count;
        } else if (p->current.type == TOKEN_LBRACE) {
            // Struct variant
            consume(p, TOKEN_LBRACE);
            variant->data.enum_variant.variant_type = AST_STRUCT_DECL;
            ASTNode **fields = malloc(sizeof(ASTNode*) * 20);
            int field_count = 0;
            while (p->current.type != TOKEN_RBRACE && p->current.type != TOKEN_EOF) {
                char *fname = strdup(p->current.text);
                consume(p, TOKEN_IDENT);
                consume(p, TOKEN_COLON);
                char *ftype = parse_type(p);
                ASTNode *field = ast_new(AST_PARAM);
                field->data.param.name = fname;
                field->data.param.type_name = ftype;
                fields[field_count++] = field;
                if (p->current.type == TOKEN_COMMA) consume(p, TOKEN_COMMA);
            }
            consume(p, TOKEN_RBRACE);
            variant->data.enum_variant.fields = fields;
            variant->data.enum_variant.field_count = field_count;
        } else {
            // Unit variant
            variant->data.enum_variant.variant_type = AST_PARAM;
            variant->data.enum_variant.fields = NULL;
            variant->data.enum_variant.field_count = 0;
        }
        
        variants[variant_count++] = variant;
        if (p->current.type == TOKEN_COMMA) consume(p, TOKEN_COMMA);
    }
    consume(p, TOKEN_RBRACE);
    
    node->data.enum_decl.variants = variants;
    node->data.enum_decl.variant_count = variant_count;
    return node;
}

ASTNode *parse_extern_block(Parser *p) {
    consume(p, TOKEN_EXTERN);
    char *abi = NULL;
    if (p->current.type == TOKEN_STRING) {
        abi = strdup(p->current.text);
        consume(p, TOKEN_STRING);
    }
    consume(p, TOKEN_LBRACE);
    
    ASTNode **items = malloc(sizeof(ASTNode*) * 50);
    int count = 0;
    while (p->current.type != TOKEN_RBRACE && p->current.type != TOKEN_EOF) {
        if (p->current.type == TOKEN_FN) {
            items[count++] = parse_function(p);
        } else if (p->current.type == TOKEN_SEMICOLON) {
            consume(p, TOKEN_SEMICOLON);
        } else {
            // Skip other unexpected tokens for now
            token_free(p->current);
            p->current = p->next;
            p->next = lexer_next_token(p->lexer);
        }
    }
    consume(p, TOKEN_RBRACE);
    
    ASTNode *node = ast_new(AST_EXTERN_BLOCK);
    node->data.extern_block.abi = abi;
    node->data.extern_block.items = items;
    node->data.extern_block.count = count;
    return node;
}

ASTNode *parse_extern_crate(Parser *p) {
    consume(p, TOKEN_EXTERN);
    consume(p, TOKEN_CRATE);
    char *name = strdup(p->current.text);
    consume(p, TOKEN_IDENT);
    consume(p, TOKEN_SEMICOLON);
    
    ASTNode *node = ast_new(AST_EXTERN_CRATE);
    node->data.extern_crate.name = name;
    return node;
}

ASTNode *parse_function(Parser *p) {
    consume(p, TOKEN_FN);
    char *name = strdup(p->current.text);
    consume(p, TOKEN_IDENT);
    
    ASTNode *node = ast_new(AST_FUNC);
    node->data.func.name = name;
    node->data.func.is_generic = 0;
    node->data.func.is_specialized = 0;
    
    parse_generic_params_with_bounds(p, &node->data.func.generic_params, &node->data.func.generic_bounds, &node->data.func.generic_bounds_counts, &node->data.func.generic_param_count);
    if (node->data.func.generic_param_count > 0) node->data.func.is_generic = 1;

    consume(p, TOKEN_LPAREN);
    
    ASTNode **params = malloc(sizeof(ASTNode*) * 10);
    int param_count = 0;
    while (p->current.type != TOKEN_RPAREN && p->current.type != TOKEN_EOF) {
        if (p->current.type == TOKEN_AMP || p->current.type == TOKEN_SELF_LOWER || p->current.type == TOKEN_MUT) {
            // Simplified &self or self or &mut self or mut self
            int is_ref = 0;
            int is_mut = 0;
            if (p->current.type == TOKEN_AMP) {
                 consume(p, TOKEN_AMP);
                 is_ref = 1;
            }
            if (p->current.type == TOKEN_MUT) {
                 consume(p, TOKEN_MUT);
                 is_mut = 1;
            }
            if (p->current.type == TOKEN_SELF_LOWER) {
                consume(p, TOKEN_SELF_LOWER);
                ASTNode *param = ast_new(AST_PARAM);
                param->data.param.name = strdup("self");
                // Simplified type name representation
                if (is_ref && is_mut) param->data.param.type_name = strdup("&mut Self");
                else if (is_ref) param->data.param.type_name = strdup("&Self");
                else if (is_mut) param->data.param.type_name = strdup("mut Self");
                else param->data.param.type_name = strdup("Self");
                params[param_count++] = param;
            } else {
                // Was not self, must be a normal parameter with mut
                char *pname = strdup(p->current.text);
                consume(p, TOKEN_IDENT);
                consume(p, TOKEN_COLON);
                char *ptype = parse_type(p);
                ASTNode *param = ast_new(AST_PARAM);
                param->data.param.name = pname;
                param->data.param.type_name = ptype;
                params[param_count++] = param;
            }
        } else {
            char *pname = strdup(p->current.text);
            consume(p, TOKEN_IDENT);
            consume(p, TOKEN_COLON);
            char *ptype = parse_type(p);
            
            ASTNode *param = ast_new(AST_PARAM);
            param->data.param.name = pname;
            param->data.param.type_name = ptype;
            params[param_count++] = param;
        }
        
        if (p->current.type == TOKEN_COMMA) {
            consume(p, TOKEN_COMMA);
        }
    }
    consume(p, TOKEN_RPAREN);
    
    char *return_type = NULL;
    if (p->current.type == TOKEN_ARROW) {
        consume(p, TOKEN_ARROW);
        return_type = parse_type(p);
    }
    
    node->data.func.params = params;
    node->data.func.param_count = param_count;
    node->data.func.return_type = return_type;
    
    parse_where_clause(p, &node->data.func.where_clauses, &node->data.func.where_clause_count);

    if (p->current.type == TOKEN_LBRACE) {
        ASTNode *body = parse_block(p);
        node->data.func.body = body;
    } else if (p->current.type == TOKEN_SEMICOLON) {
        consume(p, TOKEN_SEMICOLON);
        node->data.func.body = NULL;
    }
    return node;
}
