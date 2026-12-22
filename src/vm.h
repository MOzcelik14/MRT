#ifndef MRT_VM_H
#define MRT_VM_H

#include "common.h"
#include "bytecode.h"
#include "interpreter.h"

typedef enum {
    VM_OK,
    VM_RUNTIME_ERROR
} VMResult;

typedef struct VM {
    Interpreter *runtime; /* Provides builtins, globals, filename/source, module cache */
    Value *stack;
    size_t stack_top;
    size_t stack_capacity;
    bool had_error;
    char *current_file;
    char *current_source;
    VmModule **loaded_modules;
    size_t loaded_mod_count;
    size_t loaded_mod_capacity;
} VM;

void vm_init(VM *vm);
void vm_free(VM *vm);
VMResult vm_execute(VM *vm, VmModule *module, const char *filename, const char *source, Value *out_result);

#endif /* MRT_VM_H */
