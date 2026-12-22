#ifndef MRT_BYTECODE_H
#define MRT_BYTECODE_H

#include "common.h"
#include "value.h"

typedef enum {
    OP_CONST,        /* u16 const_idx */
    OP_NONE,
    OP_TRUE,
    OP_FALSE,
    OP_POP,
    OP_DUP,

    OP_DEFINE_VAR,   /* u16 name_const */
    OP_GET_VAR,      /* u16 name_const */
    OP_SET_VAR,      /* u16 name_const */

    OP_ADD,
    OP_SUB,
    OP_MUL,
    OP_DIV,
    OP_MOD,
    OP_NEG,
    OP_NOT,
    OP_EQ,
    OP_NEQ,
    OP_LT,
    OP_LTE,
    OP_GT,
    OP_GTE,

    OP_BUILD_ARRAY,  /* u16 count */
    OP_BUILD_MAP,    /* u16 pair_count */
    OP_INDEX_GET,
    OP_INDEX_SET,

    OP_JUMP,         /* u16 offset */
    OP_JUMP_IF_FALSE,/* u16 offset */
    OP_LOOP,         /* u16 offset */

    OP_PUSH_SCOPE,
    OP_POP_SCOPE,

    OP_MAKE_FN,      /* u16 fn_idx */
    OP_CALL,         /* u16 arg_count */
    OP_RETURN,

    OP_SAY,
    OP_USE,          /* u16 path_const */
    OP_HALT
} OpCode;

typedef struct BytecodeChunk {
    uint8_t *code;
    int *lines;
    size_t count;
    size_t capacity;

    Value *constants;
    size_t const_count;
    size_t const_capacity;
} BytecodeChunk;

typedef struct VmCompiledFn {
    char *name;
    char **params;
    size_t param_count;
    BytecodeChunk chunk;
} VmCompiledFn;

typedef struct VmModule {
    VmCompiledFn *main_fn;
    VmCompiledFn **functions;
    size_t fn_count;
    size_t fn_capacity;
} VmModule;

void bytecode_chunk_init(BytecodeChunk *chunk);
void bytecode_chunk_free(BytecodeChunk *chunk);
void bytecode_chunk_write_byte(BytecodeChunk *chunk, uint8_t byte, int line);
void bytecode_chunk_write_u16(BytecodeChunk *chunk, uint16_t val, int line);
void bytecode_chunk_patch_u16(BytecodeChunk *chunk, size_t offset, uint16_t val);
uint16_t bytecode_chunk_add_const(BytecodeChunk *chunk, Value val);

VmCompiledFn *vm_compiled_fn_new(const char *name, char **params, size_t param_count);
void vm_compiled_fn_free(VmCompiledFn *fn);

VmModule *vm_module_new(void);
void vm_module_free(VmModule *mod);
uint16_t vm_module_add_fn(VmModule *mod, VmCompiledFn *fn);

const char *bytecode_opcode_name(OpCode op);
void bytecode_disassemble_module(const VmModule *mod, FILE *out);
void bytecode_disassemble_chunk(const BytecodeChunk *chunk, const char *name, FILE *out);

#endif /* MRT_BYTECODE_H */
