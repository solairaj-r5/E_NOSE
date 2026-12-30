#ifndef ELF_LOADER_H
#define ELF_LOADER_H

#include <stddef.h>
#include <stdint.h>
#include "esp_err.h"
#include "module_abi.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef struct
{
    void *exec_mem;
    size_t exec_size;
    void *data_mem;
    size_t data_size;
    const enose_module_desc_t *descriptor;
} enose_loaded_elf_t;

esp_err_t enose_elf_load_from_file(const char *path, enose_loaded_elf_t *out_elf);
void enose_elf_unload(enose_loaded_elf_t *elf);

#ifdef __cplusplus
}
#endif

#endif /* ELF_LOADER_H */
