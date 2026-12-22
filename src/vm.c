#include "vm.h"
#include "array.h"
#include "map.h"
#include "lexer.h"
#include "parser.h"
#include "compiler.h"
#include "error.h"
#include <math.h>

static void vm_push(VM *vm, Value v) {
    if (vm->stack_top >= vm->stack_capacity) {
        size_t new_cap = vm->stack_capacity < 64 ? 64 : vm->stack_capacity * 2;
        vm->stack = (Value *)mrt_realloc(vm->stack, new_cap * sizeof(Value));
        vm->stack_capacity = new_cap;
    }
    vm->stack[vm->stack_top++] = v;
}

static Value vm_pop(VM *vm) {
    if (vm->stack_top == 0) return value_none();
    return vm->stack[--vm->stack_top];
}

static Value vm_peek(VM *vm, size_t distance) {
    if (distance >= vm->stack_top) return value_none();
    return vm->stack[vm->stack_top - 1 - distance];
}

static uint16_t read_u16(const uint8_t *code, size_t *ip) {
    uint16_t hi = code[(*ip)++];
    uint16_t lo = code[(*ip)++];
    return (uint16_t)((hi << 8) | lo);
}

static void vm_error(VM *vm, int line, ErrorType type, const char *fmt, ...) {
    vm->had_error = true;
    char msg[512];
    va_list args;
    va_start(args, fmt);
    vsnprintf(msg, sizeof(msg), fmt, args);
    va_end(args);
    mrt_report_error(vm->current_file, vm->current_source, line, 0, type, "%s", msg);
}

void vm_init(VM *vm) {
    memset(vm, 0, sizeof(*vm));
    vm->runtime = (Interpreter *)mrt_malloc(sizeof(Interpreter));
    interpreter_init(vm->runtime, "", "<vm>");
    vm->stack_capacity = 256;
    vm->stack = (Value *)mrt_malloc(vm->stack_capacity * sizeof(Value));
}

void vm_free(VM *vm) {
    if (!vm) return;
    for (size_t i = 0; i < vm->stack_top; i++) {
        value_release(vm->stack[i]);
    }
    mrt_free(vm->stack);
    for (size_t i = 0; i < vm->loaded_mod_count; i++) {
        vm_module_free(vm->loaded_modules[i]);
    }
    mrt_free(vm->loaded_modules);
    if (vm->runtime) {
        interpreter_free(vm->runtime);
        mrt_free(vm->runtime);
        vm->runtime = NULL;
    }
    mrt_free(vm->current_file);
    mrt_free(vm->current_source);
}

static char *vm_resolve_path(const char *base_file, const char *rel_path) {
    if (!rel_path || rel_path[0] == '/' || !base_file) {
        return mrt_strdup(rel_path ? rel_path : "");
    }
    const char *slash = strrchr(base_file, '/');
    if (!slash) {
        return mrt_strdup(rel_path);
    }
    size_t dir_len = (size_t)(slash - base_file + 1);
    size_t rel_len = strlen(rel_path);
    char *full = (char *)mrt_malloc(dir_len + rel_len + 1);
    memcpy(full, base_file, dir_len);
    memcpy(full + dir_len, rel_path, rel_len + 1);
    return full;
}

static char *vm_read_file_text(const char *path) {
    FILE *f = fopen(path, "rb");
    if (!f) return NULL;
    fseek(f, 0, SEEK_END);
    long sz = ftell(f);
    rewind(f);
    if (sz < 0) {
        fclose(f);
        return NULL;
    }
    char *buf = (char *)mrt_malloc((size_t)sz + 1);
    size_t n = fread(buf, 1, (size_t)sz, f);
    buf[n] = '\0';
    fclose(f);
    return buf;
}

static bool vm_eval_binary(VM *vm, OpCode op, Value a, Value b, int line, Value *out) {
    if (op == OP_EQ) {
        *out = value_bool(value_equal(a, b));
        return true;
    }
    if (op == OP_NEQ) {
        *out = value_bool(!value_equal(a, b));
        return true;
    }

    if (op == OP_ADD) {
        if (a.type == VAL_INT && b.type == VAL_INT) {
            *out = value_int(a.as.int_val + b.as.int_val);
            return true;
        }
        if ((a.type == VAL_INT || a.type == VAL_FLOAT) && (b.type == VAL_INT || b.type == VAL_FLOAT)) {
            double da = a.type == VAL_INT ? (double)a.as.int_val : a.as.float_val;
            double db = b.type == VAL_INT ? (double)b.as.int_val : b.as.float_val;
            *out = value_float(da + db);
            return true;
        }
        if (a.type == VAL_STRING || b.type == VAL_STRING) {
            char *sa = value_to_string(a);
            char *sb = value_to_string(b);
            size_t la = strlen(sa);
            size_t lb = strlen(sb);
            char *res = (char *)mrt_malloc(la + lb + 1);
            memcpy(res, sa, la);
            memcpy(res + la, sb, lb + 1);
            mrt_free(sa);
            mrt_free(sb);
            *out = value_string_from_buffer(res, la + lb);
            return true;
        }
        if (a.type == VAL_ARRAY && b.type == VAL_ARRAY) {
            MrtArray *res = mrt_array_new();
            for (size_t i = 0; i < a.as.array_val->count; i++) {
                mrt_array_push(res, a.as.array_val->elements[i]);
            }
            for (size_t i = 0; i < b.as.array_val->count; i++) {
                mrt_array_push(res, b.as.array_val->elements[i]);
            }
            *out = value_array(res);
            return true;
        }
        vm_error(vm, line, ERR_TYPE, "cannot add %s and %s", value_type_name(a), value_type_name(b));
        return false;
    }

    if ((a.type == VAL_INT || a.type == VAL_FLOAT) && (b.type == VAL_INT || b.type == VAL_FLOAT)) {
        bool both_int = (a.type == VAL_INT && b.type == VAL_INT);
        double da = a.type == VAL_INT ? (double)a.as.int_val : a.as.float_val;
        double db = b.type == VAL_INT ? (double)b.as.int_val : b.as.float_val;

        switch (op) {
            case OP_SUB:
                *out = both_int ? value_int(a.as.int_val - b.as.int_val) : value_float(da - db);
                return true;
            case OP_MUL:
                *out = both_int ? value_int(a.as.int_val * b.as.int_val) : value_float(da * db);
                return true;
            case OP_DIV:
                if (db == 0.0) {
                    vm_error(vm, line, ERR_RUNTIME, "division by zero");
                    return false;
                }
                if (both_int && (a.as.int_val % b.as.int_val == 0)) {
                    *out = value_int(a.as.int_val / b.as.int_val);
                } else {
                    *out = value_float(da / db);
                }
                return true;
            case OP_MOD:
                if (db == 0.0) {
                    vm_error(vm, line, ERR_RUNTIME, "division by zero");
                    return false;
                }
                *out = both_int ? value_int(a.as.int_val % b.as.int_val) : value_float(fmod(da, db));
                return true;
            case OP_LT: *out = value_bool(da < db); return true;
            case OP_LTE: *out = value_bool(da <= db); return true;
            case OP_GT: *out = value_bool(da > db); return true;
            case OP_GTE: *out = value_bool(da >= db); return true;
            default: break;
        }
    }

    if (a.type == VAL_STRING && b.type == VAL_STRING) {
        int cmp = strcmp(a.as.string_val->chars, b.as.string_val->chars);
        switch (op) {
            case OP_LT: *out = value_bool(cmp < 0); return true;
            case OP_LTE: *out = value_bool(cmp <= 0); return true;
            case OP_GT: *out = value_bool(cmp > 0); return true;
            case OP_GTE: *out = value_bool(cmp >= 0); return true;
            default: break;
        }
    }

    vm_error(vm, line, ERR_TYPE, "invalid operand types %s and %s for %s",
             value_type_name(a), value_type_name(b), bytecode_opcode_name(op));
    return false;
}

static bool vm_exec_fn(VM *vm, VmModule *mod, VmCompiledFn *fn, Environment *env, Value *out_result) {
    BytecodeChunk *chunk = &fn->chunk;
    size_t ip = 0;
    size_t base_stack = vm->stack_top;
    int scope_pushes = 0;

    while (ip < chunk->count && !vm->had_error) {
        int line = chunk->lines[ip];
        OpCode op = (OpCode)chunk->code[ip++];

        switch (op) {
            case OP_CONST: {
                uint16_t idx = read_u16(chunk->code, &ip);
                vm_push(vm, value_copy(chunk->constants[idx]));
                break;
            }
            case OP_NONE: vm_push(vm, value_none()); break;
            case OP_TRUE: vm_push(vm, value_bool(true)); break;
            case OP_FALSE: vm_push(vm, value_bool(false)); break;
            case OP_POP: {
                Value v = vm_pop(vm);
                value_release(v);
                break;
            }
            case OP_DUP:
                vm_push(vm, value_copy(vm_peek(vm, 0)));
                break;

            case OP_PUSH_SCOPE:
                env = env_new(env);
                scope_pushes++;
                break;

            case OP_POP_SCOPE:
                if (scope_pushes > 0) {
                    Environment *parent = env->enclosing;
                    env_release(env);
                    env = parent;
                    scope_pushes--;
                }
                break;

            case OP_DEFINE_VAR: {
                uint16_t idx = read_u16(chunk->code, &ip);
                const char *name = chunk->constants[idx].as.string_val->chars;
                Value val = vm_pop(vm);
                env_define(env, name, val);
                value_release(val);
                break;
            }

            case OP_GET_VAR: {
                uint16_t idx = read_u16(chunk->code, &ip);
                const char *name = chunk->constants[idx].as.string_val->chars;
                Value val = value_none();
                if (!env_get(env, name, &val)) {
                    vm_error(vm, line, ERR_NAME, "undefined variable '%s'", name);
                    break;
                }
                vm_push(vm, val);
                break;
            }

            case OP_SET_VAR: {
                uint16_t idx = read_u16(chunk->code, &ip);
                const char *name = chunk->constants[idx].as.string_val->chars;
                Value val = vm_peek(vm, 0);
                if (!env_assign(env, name, val)) {
                    vm_error(vm, line, ERR_NAME, "undefined variable '%s'", name);
                    break;
                }
                break;
            }

            case OP_ADD: case OP_SUB: case OP_MUL: case OP_DIV: case OP_MOD:
            case OP_EQ: case OP_NEQ: case OP_LT: case OP_LTE: case OP_GT: case OP_GTE: {
                Value b = vm_pop(vm);
                Value a = vm_pop(vm);
                Value res = value_none();
                bool ok = vm_eval_binary(vm, op, a, b, line, &res);
                value_release(a);
                value_release(b);
                if (ok) vm_push(vm, res);
                break;
            }

            case OP_NEG: {
                Value a = vm_pop(vm);
                if (a.type == VAL_INT) {
                    vm_push(vm, value_int(-a.as.int_val));
                } else if (a.type == VAL_FLOAT) {
                    vm_push(vm, value_float(-a.as.float_val));
                } else {
                    vm_error(vm, line, ERR_TYPE, "operand must be a number");
                }
                value_release(a);
                break;
            }

            case OP_NOT: {
                Value a = vm_pop(vm);
                bool res = !value_is_truthy(a);
                value_release(a);
                vm_push(vm, value_bool(res));
                break;
            }

            case OP_BUILD_ARRAY: {
                uint16_t count = read_u16(chunk->code, &ip);
                MrtArray *arr = mrt_array_new();
                size_t start = vm->stack_top - count;
                for (uint16_t i = 0; i < count; i++) {
                    mrt_array_push(arr, vm->stack[start + i]);
                    value_release(vm->stack[start + i]);
                }
                vm->stack_top = start;
                vm_push(vm, value_array(arr));
                break;
            }

            case OP_BUILD_MAP: {
                uint16_t count = read_u16(chunk->code, &ip);
                MrtMap *map = mrt_map_new();
                size_t start = vm->stack_top - ((size_t)count * 2);
                for (uint16_t i = 0; i < count; i++) {
                    Value k = vm->stack[start + (size_t)i * 2];
                    Value v = vm->stack[start + (size_t)i * 2 + 1];
                    mrt_map_set(map, k.as.string_val->chars, v);
                    value_release(k);
                    value_release(v);
                }
                vm->stack_top = start;
                vm_push(vm, value_map(map));
                break;
            }

            case OP_INDEX_GET: {
                Value idx = vm_pop(vm);
                Value target = vm_pop(vm);
                if (target.type == VAL_ARRAY && idx.type == VAL_INT) {
                    int64_t i = idx.as.int_val;
                    if (i < 0) i += (int64_t)target.as.array_val->count;
                    if (i < 0 || (size_t)i >= target.as.array_val->count) {
                        vm_error(vm, line, ERR_RUNTIME, "array index out of bounds");
                    } else {
                        vm_push(vm, value_copy(target.as.array_val->elements[i]));
                    }
                } else if (target.type == VAL_MAP && idx.type == VAL_STRING) {
                    Value out = value_none();
                    mrt_map_get(target.as.map_val, idx.as.string_val->chars, &out);
                    vm_push(vm, out);
                } else if (target.type == VAL_STRING && idx.type == VAL_INT) {
                    int64_t i = idx.as.int_val;
                    if (i < 0) i += (int64_t)target.as.string_val->length;
                    if (i < 0 || (size_t)i >= target.as.string_val->length) {
                        vm_error(vm, line, ERR_RUNTIME, "string index out of bounds");
                    } else {
                        char ch[2] = {target.as.string_val->chars[i], '\0'};
                        vm_push(vm, value_string_from_cstr(ch));
                    }
                } else {
                    vm_error(vm, line, ERR_TYPE, "invalid index operation on %s with %s",
                             value_type_name(target), value_type_name(idx));
                }
                value_release(idx);
                value_release(target);
                break;
            }

            case OP_INDEX_SET: {
                Value val = vm_pop(vm);
                Value idx = vm_pop(vm);
                Value target = vm_pop(vm);
                if (target.type == VAL_ARRAY && idx.type == VAL_INT) {
                    int64_t i = idx.as.int_val;
                    if (i < 0) i += (int64_t)target.as.array_val->count;
                    if (i < 0 || (size_t)i >= target.as.array_val->count) {
                        vm_error(vm, line, ERR_RUNTIME, "array index out of bounds");
                        value_release(val);
                    } else {
                        value_release(target.as.array_val->elements[i]);
                        target.as.array_val->elements[i] = value_copy(val);
                        vm_push(vm, val);
                    }
                } else if (target.type == VAL_MAP && idx.type == VAL_STRING) {
                    mrt_map_set(target.as.map_val, idx.as.string_val->chars, val);
                    vm_push(vm, val);
                } else {
                    vm_error(vm, line, ERR_TYPE, "invalid index assignment on %s with %s",
                             value_type_name(target), value_type_name(idx));
                    value_release(val);
                }
                value_release(idx);
                value_release(target);
                break;
            }

            case OP_JUMP: {
                uint16_t offset = read_u16(chunk->code, &ip);
                ip += offset;
                break;
            }

            case OP_JUMP_IF_FALSE: {
                uint16_t offset = read_u16(chunk->code, &ip);
                Value cond = vm_pop(vm);
                bool truthy = value_is_truthy(cond);
                value_release(cond);
                if (!truthy) ip += offset;
                break;
            }

            case OP_LOOP: {
                uint16_t offset = read_u16(chunk->code, &ip);
                ip -= offset;
                break;
            }

            case OP_MAKE_FN: {
                uint16_t fn_idx = read_u16(chunk->code, &ip);
                VmCompiledFn *cfn = mod->functions[fn_idx];
                MrtFunction *mfn = mrt_function_new(cfn->name, cfn->params, cfn->param_count, NULL, env);
                mfn->bytecode_fn = cfn;
                vm_push(vm, value_function(mfn));
                break;
            }

            case OP_CALL: {
                uint16_t arg_count = read_u16(chunk->code, &ip);
                size_t callee_pos = vm->stack_top - arg_count - 1;
                Value callee = vm->stack[callee_pos];
                Value *args = &vm->stack[callee_pos + 1];

                Value result = value_none();
                if (callee.type == VAL_NATIVE_FN) {
                    vm->runtime->filename = vm->current_file;
                    vm->runtime->source = vm->current_source;
                    result = callee.as.native_val(arg_count, args, vm->runtime, &vm->had_error);
                } else if (callee.type == VAL_FUNCTION && callee.as.func_val->bytecode_fn) {
                    MrtFunction *mfn = callee.as.func_val;
                    VmCompiledFn *cfn = (VmCompiledFn *)mfn->bytecode_fn;
                    if (arg_count != mfn->param_count) {
                        vm_error(vm, line, ERR_TYPE, "task '%s' expects %zu arguments (%u given)",
                                 mfn->name, mfn->param_count, arg_count);
                    } else {
                        Environment *fn_env = env_new(mfn->closure ? mfn->closure : vm->runtime->globals);
                        for (size_t i = 0; i < mfn->param_count; i++) {
                            env_define(fn_env, mfn->params[i], args[i]);
                        }
                        vm_exec_fn(vm, mod, cfn, fn_env, &result);
                        env_release(fn_env);
                    }
                } else {
                    vm_error(vm, line, ERR_TYPE, "value of type %s is not callable", value_type_name(callee));
                }

                for (size_t i = 0; i <= arg_count; i++) {
                    value_release(vm->stack[callee_pos + i]);
                }
                vm->stack_top = callee_pos;
                if (!vm->had_error) {
                    vm_push(vm, result);
                } else {
                    value_release(result);
                }
                break;
            }

            case OP_SAY: {
                Value v = vm_pop(vm);
                char *s = value_to_string(v);
                printf("%s\n", s);
                mrt_free(s);
                value_release(v);
                break;
            }

            case OP_USE: {
                uint16_t path_idx = read_u16(chunk->code, &ip);
                const char *rel = chunk->constants[path_idx].as.string_val->chars;
                char *full_path = vm_resolve_path(vm->current_file, rel);
                char *mod_src = vm_read_file_text(full_path);
                if (!mod_src) {
                    vm_error(vm, line, ERR_RUNTIME, "could not load module '%s'", full_path);
                    mrt_free(full_path);
                    break;
                }

                Lexer lexer;
                lexer_init(&lexer, mod_src, full_path);
                TokenArray tokens = lexer_tokenize_all(&lexer);
                if (lexer.had_error) {
                    token_array_free(&tokens);
                    mrt_free(mod_src);
                    mrt_free(full_path);
                    vm->had_error = true;
                    break;
                }

                Parser parser;
                parser_init(&parser, tokens, mod_src, full_path);
                ASTNode *ast = parser_parse(&parser);
                if (!ast) {
                    parser_free(&parser);
                    mrt_free(mod_src);
                    mrt_free(full_path);
                    vm->had_error = true;
                    break;
                }

                VmModule *submod = compiler_compile(ast, full_path, mod_src);
                ast_free(ast);
                parser_free(&parser);
                if (!submod) {
                    mrt_free(mod_src);
                    mrt_free(full_path);
                    vm->had_error = true;
                    break;
                }

                if (vm->loaded_mod_count + 1 > vm->loaded_mod_capacity) {
                    size_t nc = vm->loaded_mod_capacity < 4 ? 4 : vm->loaded_mod_capacity * 2;
                    vm->loaded_modules = (VmModule **)mrt_realloc(vm->loaded_modules, nc * sizeof(VmModule *));
                    vm->loaded_mod_capacity = nc;
                }
                vm->loaded_modules[vm->loaded_mod_count++] = submod;

                char *saved_file = vm->current_file;
                char *saved_src = vm->current_source;
                vm->current_file = full_path;
                vm->current_source = mod_src;

                Value mod_res = value_none();
                vm_exec_fn(vm, submod, submod->main_fn, vm->runtime->globals, &mod_res);
                value_release(mod_res);

                vm->current_file = saved_file;
                vm->current_source = saved_src;
                mrt_free(mod_src);
                mrt_free(full_path);
                break;
            }

            case OP_RETURN: {
                Value ret = vm_pop(vm);
                while (scope_pushes > 0) {
                    Environment *parent = env->enclosing;
                    env_release(env);
                    env = parent;
                    scope_pushes--;
                }
                while (vm->stack_top > base_stack) {
                    Value leftover = vm_pop(vm);
                    value_release(leftover);
                }
                if (out_result) {
                    *out_result = ret;
                } else {
                    value_release(ret);
                }
                return !vm->had_error;
            }

            case OP_HALT:
                while (scope_pushes > 0) {
                    Environment *parent = env->enclosing;
                    env_release(env);
                    env = parent;
                    scope_pushes--;
                }
                if (out_result) *out_result = value_none();
                return !vm->had_error;
        }
    }

    while (scope_pushes > 0) {
        Environment *parent = env->enclosing;
        env_release(env);
        env = parent;
        scope_pushes--;
    }
    while (vm->stack_top > base_stack) {
        Value leftover = vm_pop(vm);
        value_release(leftover);
    }
    if (out_result) *out_result = value_none();
    return !vm->had_error;
}

VMResult vm_execute(VM *vm, VmModule *module, const char *filename, const char *source, Value *out_result) {
    mrt_free(vm->current_file);
    mrt_free(vm->current_source);
    vm->current_file = filename ? mrt_strdup(filename) : mrt_strdup("<script>");
    vm->current_source = source ? mrt_strdup(source) : mrt_strdup("");
    vm->had_error = false;
    vm->runtime->filename = vm->current_file;
    vm->runtime->source = vm->current_source;

    Value res = value_none();
    bool ok = vm_exec_fn(vm, module, module->main_fn, vm->runtime->globals, &res);

    /* Keep module alive if any functions may reference it later */
    (void)ok;
    if (out_result) {
        *out_result = res;
    } else {
        value_release(res);
    }
    return vm->had_error ? VM_RUNTIME_ERROR : VM_OK;
}
