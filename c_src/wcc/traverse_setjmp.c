// setjmp.  A function that calls it uses the dispatch loop of gen_wasm.c
// (`gen_dispatch') with a `try' around its segments.
//
// `modify_ast_for_setjmp' changes a statement with a call of setjmp:
//
//   if (setjmp(env) != 0) ..   =>   value = setjmp(env);  // Returns 0.
//                                   label: if (value != 0) ..
//
// setjmp writes the function (the address of a variable in its stack
// frame), the number of the label, and the stack pointer into env. longjmp
// writes the value and throws the address of env. The `catch' of the
// function takes back the stack pointer and jumps to the label.

#include "../config.h"
#include "wcc.h"

#include <assert.h>

#include "ast.h"
#include "fe_misc.h"  // curscope
#include "table.h"
#include "type.h"
#include "util.h"
#include "var.h"

static bool is_setjmp(const Expr *expr) {
  return expr->kind == EX_FUNCALL && expr->funcall.func->kind == EX_VAR &&
         equal_name(expr->funcall.func->var.name, alloc_cname("__builtin_setjmp"));
}

// The call of setjmp in an expression, but not in a statement expression.
static Expr **find_setjmp(Expr **pexpr) {
  Expr *expr = *pexpr;
  if (expr == NULL)
    return NULL;
  if (is_setjmp(expr))
    return pexpr;

  switch (expr->kind) {
  case EX_ADD: case EX_SUB: case EX_MUL: case EX_DIV: case EX_MOD:
  case EX_BITAND: case EX_BITOR: case EX_BITXOR: case EX_LSHIFT: case EX_RSHIFT:
  case EX_EQ: case EX_NE: case EX_LT: case EX_LE: case EX_GE: case EX_GT:
  case EX_LOGAND: case EX_LOGIOR: case EX_ASSIGN: case EX_COMMA: case EX_EXPECT:
    {
      Expr **p = find_setjmp(&expr->bop.lhs);
      return p != NULL ? p : find_setjmp(&expr->bop.rhs);
    }
  case EX_POS: case EX_NEG: case EX_BITNOT: case EX_CAST:
    return find_setjmp(&expr->unary.sub);
  case EX_TERNARY:
    return find_setjmp(&expr->ternary.cond);
  default:
    return NULL;
  }
}

static Expr *local_var(VarInfo *varinfo) {
  return new_expr_variable(varinfo->ident->ident, varinfo->type, NULL, curfunc->scopes->data[0]);
}

// Changes the statement *pstmt, whose expression *pexpr can call setjmp.
static void modify_stmt(Stmt **pstmt, Expr **pexpr) {
  Expr **pcall = find_setjmp(pexpr);
  if (pcall == NULL)
    return;

  FuncExtra *extra = curfunc->extra;
  Scope *top = curfunc->scopes->data[0];
  if (extra->setjmps == NULL) {
    extra->setjmps = new_vector();
    extra->jmp_value = scope_add(top, alloc_dummy_ident(), &tyInt, VS_USED);
    extra->jmp_env = scope_add(top, alloc_dummy_ident(), &tySize, VS_USED);
    extra->jmp_frame = scope_add(top, alloc_dummy_ident(), arrayof(&tyChar, 16), VS_USED);
  }

  Stmt *stmt = *pstmt;
  Expr *call = *pcall;
  *pcall = local_var(extra->jmp_value);

  Token *ident = alloc_dummy_ident();
  Stmt *label = new_stmt_label(ident, stmt);
  GotoLabel *goto_label = calloc_or_die(sizeof(*goto_label));
  goto_label->label_stmt = label;
  goto_label->gotos = new_vector();
  if (curfunc->label_table == NULL)
    curfunc->label_table = alloc_table();
  table_put(curfunc->label_table, ident->ident, goto_label);

  SetjmpInfo *info = calloc_or_die(sizeof(*info));
  info->call = call;
  info->label = goto_label;
  vec_push(extra->setjmps, info);

  Stmt *block = new_stmt_block(call->token, NULL);
  Stmt *save = new_stmt_expr(new_expr_bop(EX_ASSIGN, &tyVoid, call->token,
                                          local_var(extra->jmp_value), call));
  vec_push(block->block.stmts, save);
  vec_push(block->block.stmts, label);
  block->parent = stmt->parent;
  block->reach = stmt->reach;
  save->parent = label->parent = block;
  stmt->parent = label;
  *pstmt = block;
}

void modify_ast_for_setjmp(Stmt **pstmt) {
  Stmt *stmt = *pstmt;
  if (stmt == NULL)
    return;
  switch (stmt->kind) {
  case ST_BLOCK:
    for (int i = 0; i < stmt->block.stmts->len; ++i)
      modify_ast_for_setjmp((Stmt**)&stmt->block.stmts->data[i]);
    break;
  case ST_IF:
    modify_ast_for_setjmp(&stmt->if_.tblock);
    modify_ast_for_setjmp(&stmt->if_.fblock);
    modify_stmt(pstmt, &stmt->if_.cond);
    break;
  case ST_SWITCH:
    modify_ast_for_setjmp(&stmt->switch_.body);
    modify_stmt(pstmt, &stmt->switch_.value);
    break;
  case ST_WHILE: case ST_DO_WHILE:
    modify_ast_for_setjmp(&stmt->while_.body);
    break;
  case ST_FOR:  modify_ast_for_setjmp(&stmt->for_.body); break;
  case ST_CASE:  modify_ast_for_setjmp(&stmt->case_.stmt); break;
  case ST_LABEL:  modify_ast_for_setjmp(&stmt->label.stmt); break;
  case ST_EXPR:  modify_stmt(pstmt, &stmt->expr); break;
  case ST_RETURN:  modify_stmt(pstmt, &stmt->return_.val); break;
  case ST_VARDECL:
    {
      // int value = setjmp(env);
      Stmt *init = stmt->vardecl->init_stmt;
      if (init != NULL && init->kind == ST_BLOCK && init->block.stmts->len > 0)
        init = init->block.stmts->data[0];
      if (init != NULL && init->kind == ST_EXPR)
        modify_stmt(pstmt, &init->expr);
    }
    break;
  default:  break;
  }
}
