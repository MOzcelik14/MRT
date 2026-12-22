#include "compiler.h"
#include "error.h"

typedef struct LoopContext {
    size_t continue_target;
    size_t *break_jumps;
    size_t break_count;
    size_t break_cap;
    size_t *continue_jumps;
    size_t continue_count;
    size_t continue_cap;
    bool patch_continue_later;
    int scope_depth;
} LoopContext;

typedef struct Compiler {
    VmModule *module;
    VmCompiledFn *current;
    const char *filename;
    const char *source;
    bool had_error;
    LoopContext *loops;
    size_t loop_count;
    size_t loop_cap;
    int scope_depth;
    int loop_uid;
} Compiler;

static BytecodeChunk *cur_chunk(Compiler *c) {
    return &c->current->chunk;
}

static void emit_byte(Compiler *c, uint8_t b, int line) {
    bytecode_chunk_write_byte(cur_chunk(c), b, line);
}

static void emit_u16(Compiler *c, uint16_t v, int line) {
    bytecode_chunk_write_u16(cur_chunk(c), v, line);
}

static size_t emit_jump(Compiler *c, OpCode op, int line) {
    emit_byte(c, (uint8_t)op, line);
    size_t pos = cur_chunk(c)->count;
    emit_u16(c, 0xffff, line);
    return pos;
}

static void patch_jump(Compiler *c, size_t pos) {
    size_t dist = cur_chunk(c)->count - pos - 2;
    if (dist > 65535) {
        c->had_error = true;
        mrt_report_error(c->filename, c->source, 0, 0, ERR_RUNTIME, "jump offset too large in bytecode");
        return;
    }
    bytecode_chunk_patch_u16(cur_chunk(c), pos, (uint16_t)dist);
}

static void emit_loop(Compiler *c, size_t loop_start, int line) {
    emit_byte(c, OP_LOOP, line);
    size_t offset = cur_chunk(c)->count - loop_start + 2;
    if (offset > 65535) {
        c->had_error = true;
        mrt_report_error(c->filename, c->source, line, 0, ERR_RUNTIME, "loop body too large in bytecode");
        return;
    }
    emit_u16(c, (uint16_t)offset, line);
}

static uint16_t make_string_const(Compiler *c, const char *s) {
    return bytecode_chunk_add_const(cur_chunk(c), value_string_from_cstr(s));
}

static void push_loop(Compiler *c, size_t continue_target, bool patch_continue_later) {
    if (c->loop_count + 1 > c->loop_cap) {
        size_t new_cap = c->loop_cap < 4 ? 4 : c->loop_cap * 2;
        c->loops = (LoopContext *)mrt_realloc(c->loops, new_cap * sizeof(LoopContext));
        c->loop_cap = new_cap;
    }
    LoopContext *ctx = &c->loops[c->loop_count++];
    ctx->continue_target = continue_target;
    ctx->break_jumps = NULL;
    ctx->break_count = 0;
    ctx->break_cap = 0;
    ctx->continue_jumps = NULL;
    ctx->continue_count = 0;
    ctx->continue_cap = 0;
    ctx->patch_continue_later = patch_continue_later;
    ctx->scope_depth = c->scope_depth;
}

static void add_break_jump(Compiler *c, size_t pos) {
    LoopContext *ctx = &c->loops[c->loop_count - 1];
    if (ctx->break_count + 1 > ctx->break_cap) {
        size_t new_cap = ctx->break_cap < 4 ? 4 : ctx->break_cap * 2;
        ctx->break_jumps = (size_t *)mrt_realloc(ctx->break_jumps, new_cap * sizeof(size_t));
        ctx->break_cap = new_cap;
    }
    ctx->break_jumps[ctx->break_count++] = pos;
}

static void add_continue_jump(Compiler *c, size_t pos) {
    LoopContext *ctx = &c->loops[c->loop_count - 1];
    if (ctx->continue_count + 1 > ctx->continue_cap) {
        size_t new_cap = ctx->continue_cap < 4 ? 4 : ctx->continue_cap * 2;
        ctx->continue_jumps = (size_t *)mrt_realloc(ctx->continue_jumps, new_cap * sizeof(size_t));
        ctx->continue_cap = new_cap;
    }
    ctx->continue_jumps[ctx->continue_count++] = pos;
}

static void patch_loop_continues(Compiler *c) {
    LoopContext *ctx = &c->loops[c->loop_count - 1];
    for (size_t i = 0; i < ctx->continue_count; i++) {
        patch_jump(c, ctx->continue_jumps[i]);
    }
    ctx->continue_count = 0;
}

static void pop_loop(Compiler *c) {
    LoopContext *ctx = &c->loops[--c->loop_count];
    for (size_t i = 0; i < ctx->break_count; i++) {
        patch_jump(c, ctx->break_jumps[i]);
    }
    mrt_free(ctx->break_jumps);
    mrt_free(ctx->continue_jumps);
}

static void compile_node(Compiler *c, const ASTNode *node);

static void compile_expr(Compiler *c, const ASTNode *node) {
    if (!node || c->had_error) return;
    int line = node->line;

    switch (node->type) {
        case AST_LITERAL:
            switch (node->as.literal.lit_type) {
                case LITERAL_INT: {
                    uint16_t idx = bytecode_chunk_add_const(cur_chunk(c), value_int(node->as.literal.as.int_val));
                    emit_byte(c, OP_CONST, line);
                    emit_u16(c, idx, line);
                    break;
                }
                case LITERAL_FLOAT: {
                    uint16_t idx = bytecode_chunk_add_const(cur_chunk(c), value_float(node->as.literal.as.float_val));
                    emit_byte(c, OP_CONST, line);
                    emit_u16(c, idx, line);
                    break;
                }
                case LITERAL_STRING: {
                    uint16_t idx = make_string_const(c, node->as.literal.as.string_val);
                    emit_byte(c, OP_CONST, line);
                    emit_u16(c, idx, line);
                    break;
                }
                case LITERAL_BOOL:
                    emit_byte(c, node->as.literal.as.bool_val ? OP_TRUE : OP_FALSE, line);
                    break;
                case LITERAL_NONE:
                    emit_byte(c, OP_NONE, line);
                    break;
            }
            break;

        case AST_IDENTIFIER: {
            uint16_t name_idx = make_string_const(c, node->as.identifier.name);
            emit_byte(c, OP_GET_VAR, line);
            emit_u16(c, name_idx, line);
            break;
        }

        case AST_ASSIGN: {
            compile_expr(c, node->as.assign.value);
            uint16_t name_idx = make_string_const(c, node->as.assign.name);
            emit_byte(c, OP_SET_VAR, line);
            emit_u16(c, name_idx, line);
            break;
        }

        case AST_ARRAY_LITERAL:
            for (size_t i = 0; i < node->as.array_literal.count; i++) {
                compile_expr(c, node->as.array_literal.elements[i]);
            }
            emit_byte(c, OP_BUILD_ARRAY, line);
            emit_u16(c, (uint16_t)node->as.array_literal.count, line);
            break;

        case AST_MAP_LITERAL:
            for (size_t i = 0; i < node->as.map_literal.count; i++) {
                uint16_t k = make_string_const(c, node->as.map_literal.keys[i]);
                emit_byte(c, OP_CONST, line);
                emit_u16(c, k, line);
                compile_expr(c, node->as.map_literal.values[i]);
            }
            emit_byte(c, OP_BUILD_MAP, line);
            emit_u16(c, (uint16_t)node->as.map_literal.count, line);
            break;

        case AST_INDEX_GET:
            compile_expr(c, node->as.index_get.target);
            compile_expr(c, node->as.index_get.index);
            emit_byte(c, OP_INDEX_GET, line);
            break;

        case AST_INDEX_SET:
            compile_expr(c, node->as.index_set.target);
            compile_expr(c, node->as.index_set.index);
            compile_expr(c, node->as.index_set.value);
            emit_byte(c, OP_INDEX_SET, line);
            break;

        case AST_UNARY:
            compile_expr(c, node->as.unary.operand);
            if (node->as.unary.op == TOKEN_MINUS) {
                emit_byte(c, OP_NEG, line);
            } else if (node->as.unary.op == TOKEN_NOT) {
                emit_byte(c, OP_NOT, line);
            }
            break;

        case AST_BINARY:
            if (node->as.binary.op == TOKEN_AND) {
                compile_expr(c, node->as.binary.left);
                emit_byte(c, OP_DUP, line);
                size_t end_jump = emit_jump(c, OP_JUMP_IF_FALSE, line);
                emit_byte(c, OP_POP, line);
                compile_expr(c, node->as.binary.right);
                patch_jump(c, end_jump);
                break;
            }
            if (node->as.binary.op == TOKEN_OR) {
                compile_expr(c, node->as.binary.left);
                emit_byte(c, OP_DUP, line);
                size_t right_jump = emit_jump(c, OP_JUMP_IF_FALSE, line);
                size_t end_jump = emit_jump(c, OP_JUMP, line);
                patch_jump(c, right_jump);
                emit_byte(c, OP_POP, line);
                compile_expr(c, node->as.binary.right);
                patch_jump(c, end_jump);
                break;
            }

            compile_expr(c, node->as.binary.left);
            compile_expr(c, node->as.binary.right);
            switch (node->as.binary.op) {
                case TOKEN_PLUS: emit_byte(c, OP_ADD, line); break;
                case TOKEN_MINUS: emit_byte(c, OP_SUB, line); break;
                case TOKEN_STAR: emit_byte(c, OP_MUL, line); break;
                case TOKEN_SLASH: emit_byte(c, OP_DIV, line); break;
                case TOKEN_PERCENT: emit_byte(c, OP_MOD, line); break;
                case TOKEN_EQUAL_EQUAL: emit_byte(c, OP_EQ, line); break;
                case TOKEN_BANG_EQUAL: emit_byte(c, OP_NEQ, line); break;
                case TOKEN_LESS: emit_byte(c, OP_LT, line); break;
                case TOKEN_LESS_EQUAL: emit_byte(c, OP_LTE, line); break;
                case TOKEN_GREATER: emit_byte(c, OP_GT, line); break;
                case TOKEN_GREATER_EQUAL: emit_byte(c, OP_GTE, line); break;
                default:
                    c->had_error = true;
                    mrt_report_error(c->filename, c->source, line, node->column,
                                     ERR_RUNTIME, "unsupported binary operator in bytecode compiler");
                    break;
            }
            break;

        case AST_FUNCTION_CALL:
            compile_expr(c, node->as.func_call.callee);
            for (size_t i = 0; i < node->as.func_call.arg_count; i++) {
                compile_expr(c, node->as.func_call.args[i]);
            }
            emit_byte(c, OP_CALL, line);
            emit_u16(c, (uint16_t)node->as.func_call.arg_count, line);
            break;

        default:
            compile_node(c, node);
            emit_byte(c, OP_NONE, line);
            break;
    }
}

static void compile_node(Compiler *c, const ASTNode *node) {
    if (!node || c->had_error) return;
    int line = node->line;

    switch (node->type) {
        case AST_PROGRAM:
            for (size_t i = 0; i < node->as.block.count; i++) {
                compile_node(c, node->as.block.statements[i]);
            }
            break;

        case AST_BLOCK:
            emit_byte(c, OP_PUSH_SCOPE, line);
            c->scope_depth++;
            for (size_t i = 0; i < node->as.block.count; i++) {
                compile_node(c, node->as.block.statements[i]);
            }
            c->scope_depth--;
            emit_byte(c, OP_POP_SCOPE, line);
            break;

        case AST_VAR_DECL: {
            if (node->as.var_decl.init) {
                compile_expr(c, node->as.var_decl.init);
            } else {
                emit_byte(c, OP_NONE, line);
            }
            uint16_t name_idx = make_string_const(c, node->as.var_decl.name);
            emit_byte(c, OP_DEFINE_VAR, line);
            emit_u16(c, name_idx, line);
            break;
        }

        case AST_EXPR_STMT:
            compile_expr(c, node->as.expr_stmt.expression);
            emit_byte(c, OP_POP, line);
            break;

        case AST_SAY:
            compile_expr(c, node->as.say_stmt.value);
            emit_byte(c, OP_SAY, line);
            break;

        case AST_RETURN:
            if (node->as.return_stmt.value) {
                compile_expr(c, node->as.return_stmt.value);
            } else {
                emit_byte(c, OP_NONE, line);
            }
            emit_byte(c, OP_RETURN, line);
            break;

        case AST_IF: {
            compile_expr(c, node->as.if_stmt.condition);
            size_t else_jump = emit_jump(c, OP_JUMP_IF_FALSE, line);
            compile_node(c, node->as.if_stmt.then_branch);
            if (node->as.if_stmt.else_branch) {
                size_t end_jump = emit_jump(c, OP_JUMP, line);
                patch_jump(c, else_jump);
                compile_node(c, node->as.if_stmt.else_branch);
                patch_jump(c, end_jump);
            } else {
                patch_jump(c, else_jump);
            }
            break;
        }

        case AST_WHILE: {
            size_t loop_start = cur_chunk(c)->count;
            push_loop(c, loop_start, false);
            compile_expr(c, node->as.while_stmt.condition);
            size_t exit_jump = emit_jump(c, OP_JUMP_IF_FALSE, line);
            compile_node(c, node->as.while_stmt.body);
            emit_loop(c, loop_start, line);
            patch_jump(c, exit_jump);
            pop_loop(c);
            break;
        }

        case AST_EACH: {
            char col_name[64];
            char idx_name[64];
            int uid = c->loop_uid++;
            snprintf(col_name, sizeof(col_name), "__mrt_col_%d", uid);
            snprintf(idx_name, sizeof(idx_name), "__mrt_idx_%d", uid);

            emit_byte(c, OP_PUSH_SCOPE, line);
            c->scope_depth++;

            /* var __col = collection */
            compile_expr(c, node->as.each_stmt.collection);
            uint16_t col_c = make_string_const(c, col_name);
            emit_byte(c, OP_DEFINE_VAR, line);
            emit_u16(c, col_c, line);

            /* if typeOf(__col) == "map", replace __col = keys(__col) */
            emit_byte(c, OP_GET_VAR, line);
            emit_u16(c, make_string_const(c, "typeOf"), line);
            emit_byte(c, OP_GET_VAR, line);
            emit_u16(c, col_c, line);
            emit_byte(c, OP_CALL, line);
            emit_u16(c, 1, line);
            emit_byte(c, OP_CONST, line);
            emit_u16(c, make_string_const(c, "map"), line);
            emit_byte(c, OP_EQ, line);
            size_t not_map_jmp = emit_jump(c, OP_JUMP_IF_FALSE, line);
            emit_byte(c, OP_GET_VAR, line);
            emit_u16(c, make_string_const(c, "keys"), line);
            emit_byte(c, OP_GET_VAR, line);
            emit_u16(c, col_c, line);
            emit_byte(c, OP_CALL, line);
            emit_u16(c, 1, line);
            emit_byte(c, OP_SET_VAR, line);
            emit_u16(c, col_c, line);
            emit_byte(c, OP_POP, line);
            patch_jump(c, not_map_jmp);

            /* var __idx = 0 */
            uint16_t zero_c = bytecode_chunk_add_const(cur_chunk(c), value_int(0));
            uint16_t one_c = bytecode_chunk_add_const(cur_chunk(c), value_int(1));
            uint16_t idx_c = make_string_const(c, idx_name);
            emit_byte(c, OP_CONST, line);
            emit_u16(c, zero_c, line);
            emit_byte(c, OP_DEFINE_VAR, line);
            emit_u16(c, idx_c, line);

            size_t loop_start = cur_chunk(c)->count;
            push_loop(c, loop_start, true);

            /* condition: __idx < length(__col) */
            emit_byte(c, OP_GET_VAR, line);
            emit_u16(c, idx_c, line);
            emit_byte(c, OP_GET_VAR, line);
            emit_u16(c, make_string_const(c, "length"), line);
            emit_byte(c, OP_GET_VAR, line);
            emit_u16(c, col_c, line);
            emit_byte(c, OP_CALL, line);
            emit_u16(c, 1, line);
            emit_byte(c, OP_LT, line);
            size_t exit_jump = emit_jump(c, OP_JUMP_IF_FALSE, line);

            /* var item = __col[__idx] */
            emit_byte(c, OP_PUSH_SCOPE, line);
            c->scope_depth++;
            emit_byte(c, OP_GET_VAR, line);
            emit_u16(c, col_c, line);
            emit_byte(c, OP_GET_VAR, line);
            emit_u16(c, idx_c, line);
            emit_byte(c, OP_INDEX_GET, line);
            emit_byte(c, OP_DEFINE_VAR, line);
            emit_u16(c, make_string_const(c, node->as.each_stmt.var_name), line);

            compile_node(c, node->as.each_stmt.body);

            c->scope_depth--;
            emit_byte(c, OP_POP_SCOPE, line);

            /* continue target: __idx = __idx + 1 */
            patch_loop_continues(c);
            emit_byte(c, OP_GET_VAR, line);
            emit_u16(c, idx_c, line);
            emit_byte(c, OP_CONST, line);
            emit_u16(c, one_c, line);
            emit_byte(c, OP_ADD, line);
            emit_byte(c, OP_SET_VAR, line);
            emit_u16(c, idx_c, line);
            emit_byte(c, OP_POP, line);

            emit_loop(c, loop_start, line);
            patch_jump(c, exit_jump);
            pop_loop(c);

            c->scope_depth--;
            emit_byte(c, OP_POP_SCOPE, line);
            break;
        }

        case AST_BREAK:
            if (c->loop_count == 0) {
                c->had_error = true;
                mrt_report_error(c->filename, c->source, line, node->column,
                                 ERR_SYNTAX, "'break' used outside of loop");
                return;
            }
            {
                LoopContext *ctx = &c->loops[c->loop_count - 1];
                int pops = c->scope_depth - ctx->scope_depth;
                for (int i = 0; i < pops; i++) {
                    emit_byte(c, OP_POP_SCOPE, line);
                }
                add_break_jump(c, emit_jump(c, OP_JUMP, line));
            }
            break;

        case AST_CONTINUE:
            if (c->loop_count == 0) {
                c->had_error = true;
                mrt_report_error(c->filename, c->source, line, node->column,
                                 ERR_SYNTAX, "'continue' used outside of loop");
                return;
            }
            {
                LoopContext *ctx = &c->loops[c->loop_count - 1];
                int pops = c->scope_depth - ctx->scope_depth;
                for (int i = 0; i < pops; i++) {
                    emit_byte(c, OP_POP_SCOPE, line);
                }
                if (ctx->patch_continue_later) {
                    add_continue_jump(c, emit_jump(c, OP_JUMP, line));
                } else {
                    emit_loop(c, ctx->continue_target, line);
                }
            }
            break;

        case AST_FUNCTION_DECL: {
            VmCompiledFn *fn = vm_compiled_fn_new(node->as.func_decl.name,
                                                  node->as.func_decl.params,
                                                  node->as.func_decl.param_count);
            uint16_t fn_idx = vm_module_add_fn(c->module, fn);

            VmCompiledFn *prev_fn = c->current;
            LoopContext *prev_loops = c->loops;
            size_t prev_loop_count = c->loop_count;
            size_t prev_loop_cap = c->loop_cap;
            int prev_depth = c->scope_depth;

            c->current = fn;
            c->loops = NULL;
            c->loop_count = 0;
            c->loop_cap = 0;
            c->scope_depth = 0;

            compile_node(c, node->as.func_decl.body);
            emit_byte(c, OP_NONE, line);
            emit_byte(c, OP_RETURN, line);

            mrt_free(c->loops);
            c->current = prev_fn;
            c->loops = prev_loops;
            c->loop_count = prev_loop_count;
            c->loop_cap = prev_loop_cap;
            c->scope_depth = prev_depth;

            emit_byte(c, OP_MAKE_FN, line);
            emit_u16(c, fn_idx, line);
            uint16_t name_idx = make_string_const(c, node->as.func_decl.name);
            emit_byte(c, OP_DEFINE_VAR, line);
            emit_u16(c, name_idx, line);
            break;
        }

        case AST_USE: {
            uint16_t path_idx = make_string_const(c, node->as.use_stmt.path);
            emit_byte(c, OP_USE, line);
            emit_u16(c, path_idx, line);
            break;
        }

        default:
            compile_expr(c, node);
            emit_byte(c, OP_POP, line);
            break;
    }
}

VmModule *compiler_compile(const ASTNode *program, const char *filename, const char *source) {
    if (!program) return NULL;

    Compiler c;
    memset(&c, 0, sizeof(c));
    c.module = vm_module_new();
    c.current = c.module->main_fn;
    c.filename = filename;
    c.source = source;

    compile_node(&c, program);
    emit_byte(&c, OP_HALT, program->line);

    mrt_free(c.loops);
    if (c.had_error) {
        vm_module_free(c.module);
        return NULL;
    }
    return c.module;
}
