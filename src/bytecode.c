#include "bytecode.h"

void bytecode_chunk_init(BytecodeChunk *chunk) {
    chunk->code = NULL;
    chunk->lines = NULL;
    chunk->count = 0;
    chunk->capacity = 0;
    chunk->constants = NULL;
    chunk->const_count = 0;
    chunk->const_capacity = 0;
}

void bytecode_chunk_free(BytecodeChunk *chunk) {
    if (!chunk) return;
    mrt_free(chunk->code);
    mrt_free(chunk->lines);
    for (size_t i = 0; i < chunk->const_count; i++) {
        value_release(chunk->constants[i]);
    }
    mrt_free(chunk->constants);
    bytecode_chunk_init(chunk);
}

void bytecode_chunk_write_byte(BytecodeChunk *chunk, uint8_t byte, int line) {
    if (chunk->count + 1 > chunk->capacity) {
        size_t new_cap = chunk->capacity < 64 ? 64 : chunk->capacity * 2;
        chunk->code = (uint8_t *)mrt_realloc(chunk->code, new_cap);
        chunk->lines = (int *)mrt_realloc(chunk->lines, new_cap * sizeof(int));
        chunk->capacity = new_cap;
    }
    chunk->code[chunk->count] = byte;
    chunk->lines[chunk->count] = line;
    chunk->count++;
}

void bytecode_chunk_write_u16(BytecodeChunk *chunk, uint16_t val, int line) {
    bytecode_chunk_write_byte(chunk, (uint8_t)((val >> 8) & 0xff), line);
    bytecode_chunk_write_byte(chunk, (uint8_t)(val & 0xff), line);
}

void bytecode_chunk_patch_u16(BytecodeChunk *chunk, size_t offset, uint16_t val) {
    chunk->code[offset] = (uint8_t)((val >> 8) & 0xff);
    chunk->code[offset + 1] = (uint8_t)(val & 0xff);
}

uint16_t bytecode_chunk_add_const(BytecodeChunk *chunk, Value val) {
    if (chunk->const_count >= 65535) {
        fprintf(stderr, "Fatal error: too many constants in bytecode chunk\n");
        exit(EXIT_FAILURE);
    }
    if (chunk->const_count + 1 > chunk->const_capacity) {
        size_t new_cap = chunk->const_capacity < 16 ? 16 : chunk->const_capacity * 2;
        chunk->constants = (Value *)mrt_realloc(chunk->constants, new_cap * sizeof(Value));
        chunk->const_capacity = new_cap;
    }
    uint16_t idx = (uint16_t)chunk->const_count;
    chunk->constants[chunk->const_count++] = val;
    return idx;
}

VmCompiledFn *vm_compiled_fn_new(const char *name, char **params, size_t param_count) {
    VmCompiledFn *fn = (VmCompiledFn *)mrt_malloc(sizeof(VmCompiledFn));
    fn->name = name ? mrt_strdup(name) : mrt_strdup("<script>");
    fn->param_count = param_count;
    fn->params = (param_count > 0) ? (char **)mrt_malloc(param_count * sizeof(char *)) : NULL;
    for (size_t i = 0; i < param_count; i++) {
        fn->params[i] = mrt_strdup(params[i]);
    }
    bytecode_chunk_init(&fn->chunk);
    return fn;
}

void vm_compiled_fn_free(VmCompiledFn *fn) {
    if (!fn) return;
    mrt_free(fn->name);
    for (size_t i = 0; i < fn->param_count; i++) {
        mrt_free(fn->params[i]);
    }
    mrt_free(fn->params);
    bytecode_chunk_free(&fn->chunk);
    mrt_free(fn);
}

VmModule *vm_module_new(void) {
    VmModule *mod = (VmModule *)mrt_malloc(sizeof(VmModule));
    mod->main_fn = vm_compiled_fn_new("<main>", NULL, 0);
    mod->functions = NULL;
    mod->fn_count = 0;
    mod->fn_capacity = 0;
    return mod;
}

void vm_module_free(VmModule *mod) {
    if (!mod) return;
    vm_compiled_fn_free(mod->main_fn);
    for (size_t i = 0; i < mod->fn_count; i++) {
        vm_compiled_fn_free(mod->functions[i]);
    }
    mrt_free(mod->functions);
    mrt_free(mod);
}

uint16_t vm_module_add_fn(VmModule *mod, VmCompiledFn *fn) {
    if (mod->fn_count + 1 > mod->fn_capacity) {
        size_t new_cap = mod->fn_capacity < 8 ? 8 : mod->fn_capacity * 2;
        mod->functions = (VmCompiledFn **)mrt_realloc(mod->functions, new_cap * sizeof(VmCompiledFn *));
        mod->fn_capacity = new_cap;
    }
    uint16_t idx = (uint16_t)mod->fn_count;
    mod->functions[mod->fn_count++] = fn;
    return idx;
}

const char *bytecode_opcode_name(OpCode op) {
    switch (op) {
        case OP_CONST: return "OP_CONST";
        case OP_NONE: return "OP_NONE";
        case OP_TRUE: return "OP_TRUE";
        case OP_FALSE: return "OP_FALSE";
        case OP_POP: return "OP_POP";
        case OP_DUP: return "OP_DUP";
        case OP_DEFINE_VAR: return "OP_DEFINE_VAR";
        case OP_GET_VAR: return "OP_GET_VAR";
        case OP_SET_VAR: return "OP_SET_VAR";
        case OP_ADD: return "OP_ADD";
        case OP_SUB: return "OP_SUB";
        case OP_MUL: return "OP_MUL";
        case OP_DIV: return "OP_DIV";
        case OP_MOD: return "OP_MOD";
        case OP_NEG: return "OP_NEG";
        case OP_NOT: return "OP_NOT";
        case OP_EQ: return "OP_EQ";
        case OP_NEQ: return "OP_NEQ";
        case OP_LT: return "OP_LT";
        case OP_LTE: return "OP_LTE";
        case OP_GT: return "OP_GT";
        case OP_GTE: return "OP_GTE";
        case OP_BUILD_ARRAY: return "OP_BUILD_ARRAY";
        case OP_BUILD_MAP: return "OP_BUILD_MAP";
        case OP_INDEX_GET: return "OP_INDEX_GET";
        case OP_INDEX_SET: return "OP_INDEX_SET";
        case OP_JUMP: return "OP_JUMP";
        case OP_JUMP_IF_FALSE: return "OP_JUMP_IF_FALSE";
        case OP_LOOP: return "OP_LOOP";
        case OP_PUSH_SCOPE: return "OP_PUSH_SCOPE";
        case OP_POP_SCOPE: return "OP_POP_SCOPE";
        case OP_MAKE_FN: return "OP_MAKE_FN";
        case OP_CALL: return "OP_CALL";
        case OP_RETURN: return "OP_RETURN";
        case OP_SAY: return "OP_SAY";
        case OP_USE: return "OP_USE";
        case OP_HALT: return "OP_HALT";
    }
    return "OP_UNKNOWN";
}

void bytecode_disassemble_chunk(const BytecodeChunk *chunk, const char *name, FILE *out) {
    fprintf(out, "== %s ==\n", name ? name : "<chunk>");
    size_t i = 0;
    while (i < chunk->count) {
        OpCode op = (OpCode)chunk->code[i];
        int line = chunk->lines[i];
        fprintf(out, "%04zu  %4d  %-18s", i, line, bytecode_opcode_name(op));
        i++;

        switch (op) {
            case OP_CONST:
            case OP_DEFINE_VAR:
            case OP_GET_VAR:
            case OP_SET_VAR:
            case OP_BUILD_ARRAY:
            case OP_BUILD_MAP:
            case OP_JUMP:
            case OP_JUMP_IF_FALSE:
            case OP_LOOP:
            case OP_MAKE_FN:
            case OP_CALL:
            case OP_USE: {
                if (i + 1 < chunk->count) {
                    uint16_t operand = (uint16_t)(((uint16_t)chunk->code[i] << 8) | chunk->code[i + 1]);
                    i += 2;
                    fprintf(out, " %u", operand);
                    if ((op == OP_CONST || op == OP_DEFINE_VAR || op == OP_GET_VAR ||
                         op == OP_SET_VAR || op == OP_USE) &&
                        operand < chunk->const_count) {
                        char *s = value_to_string(chunk->constants[operand]);
                        fprintf(out, " (%s)", s);
                        mrt_free(s);
                    }
                }
                break;
            }
            default:
                break;
        }
        fprintf(out, "\n");
    }
}

void bytecode_disassemble_module(const VmModule *mod, FILE *out) {
    if (!mod) return;
    bytecode_disassemble_chunk(&mod->main_fn->chunk, mod->main_fn->name, out);
    for (size_t i = 0; i < mod->fn_count; i++) {
        fprintf(out, "\n");
        bytecode_disassemble_chunk(&mod->functions[i]->chunk, mod->functions[i]->name, out);
    }
}
