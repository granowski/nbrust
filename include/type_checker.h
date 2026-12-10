#ifndef TYPE_CHECKER_H
#define TYPE_CHECKER_H

#include "ast.h"
#include "symbol_table.h"

void type_checker_run(ASTNode *root);
void type_checker_reset();
void type_checker_declare(ASTNode *node);
void type_checker_declare_function(ASTNode *node);
void type_checker_add_module_alias(const char *name);

#endif
