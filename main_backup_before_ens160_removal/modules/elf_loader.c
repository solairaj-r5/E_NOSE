#include "elf_loader.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "esp_log.h"
#include "esp_heap_caps.h"
#include "esp32s3/rom/cache.h"

static const char *TAG = "ELF_LOADER";

#define EI_NIDENT       16
#define ELFMAG0         0x7F
#define ELFMAG1         'E'
#define ELFMAG2         'L'
#define ELFMAG3         'F'
#define ELFCLASS32      1
#define ELFDATA2LSB     1
#define ET_REL          1
#define EM_XTENSA       94

#define SHT_NULL        0
#define SHT_PROGBITS    1
#define SHT_SYMTAB      2
#define SHT_STRTAB      3
#define SHT_RELA        4
#define SHT_NOBITS      8
#define SHT_REL         9

#define SHF_WRITE       0x1
#define SHF_ALLOC       0x2
#define SHF_EXECINSTR   0x4

#define SHN_UNDEF       0
#define SHN_ABS         0xFFF1
#define SHN_COMMON      0xFFF2

#define ELF32_R_SYM(i)  ((i) >> 8)
#define ELF32_R_TYPE(i) ((uint8_t)(i))

/* Xtensa relocation types */
#define R_XTENSA_NONE           0
#define R_XTENSA_32             1
#define R_XTENSA_RTLD           2
#define R_XTENSA_GLOB_DAT       3
#define R_XTENSA_JMP_SLOT       4
#define R_XTENSA_RELATIVE       5
#define R_XTENSA_PLT            6
#define R_XTENSA_ASM_EXPAND     11
#define R_XTENSA_ASM_SIMPLIFY   12
#define R_XTENSA_32_PCREL       14
#define R_XTENSA_SLOT0_OP       20

typedef struct
{
    unsigned char e_ident[EI_NIDENT];
    uint16_t e_type;
    uint16_t e_machine;
    uint32_t e_version;
    uint32_t e_entry;
    uint32_t e_phoff;
    uint32_t e_shoff;
    uint32_t e_flags;
    uint16_t e_ehsize;
    uint16_t e_phentsize;
    uint16_t e_phnum;
    uint16_t e_shentsize;
    uint16_t e_shnum;
    uint16_t e_shstrndx;
} Elf32_Ehdr;

typedef struct
{
    uint32_t sh_name;
    uint32_t sh_type;
    uint32_t sh_flags;
    uint32_t sh_addr;
    uint32_t sh_offset;
    uint32_t sh_size;
    uint32_t sh_link;
    uint32_t sh_info;
    uint32_t sh_addralign;
    uint32_t sh_entsize;
} Elf32_Shdr;

typedef struct
{
    uint32_t st_name;
    uint32_t st_value;
    uint32_t st_size;
    unsigned char st_info;
    unsigned char st_other;
    uint16_t st_shndx;
} Elf32_Sym;

typedef struct
{
    uint32_t r_offset;
    uint32_t r_info;
    int32_t  r_addend;
} Elf32_Rela;

static size_t align_up(size_t val, size_t align)
{
    if (align <= 1U)
    {
        return val;
    }
    return (val + align - 1U) & ~(align - 1U);
}

static bool is_exec_section(const Elf32_Shdr *sh, const char *name)
{
    if ((sh->sh_flags & SHF_EXECINSTR) != 0)
    {
        return true;
    }
    if (name != NULL && strstr(name, ".literal") != NULL)
    {
        return true;
    }
    return false;
}

static inline uint8_t iram_read_u8(const uint8_t *addr)
{
    uintptr_t p = (uintptr_t)addr;
    uint32_t word = *(const volatile uint32_t *)(p & ~(uintptr_t)3U);
    return (uint8_t)((word >> ((p & 3U) * 8U)) & 0xFFU);
}

static inline void iram_write_u8(uint8_t *addr, uint8_t val)
{
    uintptr_t p = (uintptr_t)addr;
    volatile uint32_t *wp = (volatile uint32_t *)(p & ~(uintptr_t)3U);
    uint32_t shift = (p & 3U) * 8U;
    uint32_t word = *wp;
    word = (word & ~(0xFFU << shift)) | ((uint32_t)val << shift);
    *wp = word;
}

static void iram_memcpy(void *dst, const void *src, size_t len)
{
    uint8_t *d = (uint8_t *)dst;
    const uint8_t *s = (const uint8_t *)src;
    for (size_t i = 0; i < len; i++)
    {
        iram_write_u8(d + i, s[i]);
    }
}
static esp_err_t apply_xtensa_reloc(
    uint8_t *target_addr,
    uint32_t reloc_type,
    uint32_t sym_val,
    int32_t addend)
{
    uint32_t target_val = sym_val + (uint32_t)addend;
    uint32_t pc = (uint32_t)(uintptr_t)target_addr;

    switch (reloc_type)
    {
        case R_XTENSA_NONE:
        case R_XTENSA_RTLD:
        case R_XTENSA_ASM_SIMPLIFY:
        case R_XTENSA_ASM_EXPAND:
            return ESP_OK;

        case R_XTENSA_32:
        case R_XTENSA_GLOB_DAT:
        case R_XTENSA_JMP_SLOT:
        {
            uint32_t existing = 0;
            memcpy(&existing, target_addr, sizeof(uint32_t));
            existing += target_val;
            memcpy(target_addr, &existing, sizeof(uint32_t));
            return ESP_OK;
        }

        case R_XTENSA_32_PCREL:
        {
            uint32_t rel = target_val - pc;
            iram_memcpy(target_addr, &rel, sizeof(uint32_t));
            return ESP_OK;
        }

        case R_XTENSA_SLOT0_OP:
        {
            uint8_t op0 = (uint8_t)(iram_read_u8(target_addr) & 0x0FU);

            if (op0 == 0x0CU && ((iram_read_u8(target_addr) & 0xC0U) >= 0x80U)) /* BEQZ.N / BNEZ.N (16-bit) */
            {
                int32_t diff = (int32_t)target_val - (int32_t)(pc + 4U);
                if (diff < 0 || diff > 63)
                {
                    ESP_LOGE(TAG, "BEQZ.N/BNEZ.N out of range: diff=%ld", (long)diff);
                    return ESP_ERR_INVALID_SIZE;
                }
                uint16_t insn16 = (uint16_t)iram_read_u8(target_addr) | ((uint16_t)iram_read_u8(target_addr + 1) << 8);
                insn16 = (uint16_t)((insn16 & 0x0FCFU) |
                                    (((uint16_t)(diff & 0x0F)) << 12) |
                                    (((uint16_t)((diff >> 4) & 0x03)) << 4));
                iram_write_u8(target_addr, (uint8_t)(insn16 & 0xFFU));
                iram_write_u8(target_addr + 1, (uint8_t)((insn16 >> 8) & 0xFFU));
                return ESP_OK;
            }

            uint32_t insn = (uint32_t)iram_read_u8(target_addr) |
                            ((uint32_t)iram_read_u8(target_addr + 1) << 8) |
                            ((uint32_t)iram_read_u8(target_addr + 2) << 16);

            if (op0 == 0x01U) /* L32R */
            {
                uint32_t base = (pc + 3U) & ~3U;
                int32_t diff = (int32_t)target_val - (int32_t)base;
                if ((diff & 3) != 0 || diff >= 0 || diff < -262144)
                {
                    ESP_LOGE(TAG, "L32R out of range: diff=%ld", (long)diff);
                    return ESP_ERR_INVALID_SIZE;
                }
                uint16_t imm16 = (uint16_t)((diff >> 2) & 0xFFFF);
                insn = (insn & 0x0000FFU) | ((uint32_t)imm16 << 8);
            }
            else if (op0 == 0x05U) /* CALL0/4/8/12 */
            {
                uint32_t base = (pc + 4U) & ~3U;
                int32_t diff = (int32_t)target_val - (int32_t)base;
                if ((diff & 3) != 0 || diff < -524288 || diff > 524284)
                {
                    ESP_LOGE(TAG, "CALLx out of range: diff=%ld", (long)diff);
                    return ESP_ERR_INVALID_SIZE;
                }
                uint32_t imm18 = ((uint32_t)(diff >> 2)) & 0x3FFFFU;
                insn = (insn & 0x00003FU) | (imm18 << 6);
            }
            else if (op0 == 0x06U) /* J, BZ, BI0, BI1 */
            {
                uint8_t n = (uint8_t)((insn >> 4) & 0x03U);
                int32_t diff = (int32_t)target_val - (int32_t)(pc + 4U);
                if (n == 0x00U) /* J (18-bit signed) */
                {
                    if (diff < -131072 || diff > 131071)
                    {
                        ESP_LOGE(TAG, "J out of range: diff=%ld", (long)diff);
                        return ESP_ERR_INVALID_SIZE;
                    }
                    uint32_t imm18 = ((uint32_t)diff) & 0x3FFFFU;
                    insn = (insn & 0x00003FU) | (imm18 << 6);
                }
                else if (n == 0x01U) /* BEQZ/BNEZ/BLTZ/BGEZ (12-bit signed) */
                {
                    if (diff < -2048 || diff > 2047)
                    {
                        ESP_LOGE(TAG, "BZ out of range: diff=%ld", (long)diff);
                        return ESP_ERR_INVALID_SIZE;
                    }
                    uint32_t imm12 = ((uint32_t)diff) & 0xFFFU;
                    insn = (insn & 0x000FFFU) | (imm12 << 12);
                }
                else /* BI0 / BI1: BEQI/BNEI/BLTI/BGEI/BLTUI/BGEUI/BF/BT/LOOP* (8-bit) */
                {
                    if (diff < -128 || diff > 255)
                    {
                        ESP_LOGE(TAG, "BIx out of range: diff=%ld", (long)diff);
                        return ESP_ERR_INVALID_SIZE;
                    }
                    uint32_t imm8 = ((uint32_t)diff) & 0xFFU;
                    insn = (insn & 0x00FFFFU) | (imm8 << 16);
                }
            }
            else if (op0 == 0x07U) /* BEQ/BNE/BLT/BGE/BLTU/BGEU/BANY/BNONE/BALL/BNALL/BBC/BBS (8-bit) */
            {
                int32_t diff = (int32_t)target_val - (int32_t)(pc + 4U);
                if (diff < -128 || diff > 127)
                {
                    ESP_LOGE(TAG, "Bcc out of range: diff=%ld", (long)diff);
                    return ESP_ERR_INVALID_SIZE;
                }
                uint32_t imm8 = ((uint32_t)diff) & 0xFFU;
                insn = (insn & 0x00FFFFU) | (imm8 << 16);
            }
            else
            {
                ESP_LOGE(TAG, "Unsupported SLOT0_OP opcode 0x%02X", op0);
                return ESP_ERR_NOT_SUPPORTED;
            }

            iram_write_u8(target_addr, (uint8_t)(insn & 0xFFU));
            iram_write_u8(target_addr + 1, (uint8_t)((insn >> 8) & 0xFFU));
            iram_write_u8(target_addr + 2, (uint8_t)((insn >> 16) & 0xFFU));
            return ESP_OK;
        }

        default:
            ESP_LOGE(TAG, "Unsupported Xtensa relocation type %lu", (unsigned long)reloc_type);
            return ESP_ERR_NOT_SUPPORTED;
    }
}

esp_err_t enose_elf_load_from_file(const char *path, enose_loaded_elf_t *out_elf)
{
    if (path == NULL || out_elf == NULL)
    {
        return ESP_ERR_INVALID_ARG;
    }
    memset(out_elf, 0, sizeof(*out_elf));

    FILE *f = fopen(path, "rb");
    if (f == NULL)
    {
        ESP_LOGE(TAG, "Cannot open module ELF: %s", path);
        return ESP_ERR_NOT_FOUND;
    }

    fseek(f, 0, SEEK_END);
    long file_len = ftell(f);
    fseek(f, 0, SEEK_SET);

    if (file_len <= (long)sizeof(Elf32_Ehdr) || file_len > (256 * 1024))
    {
        fclose(f);
        ESP_LOGE(TAG, "Invalid ELF size: %ld", file_len);
        return ESP_ERR_INVALID_SIZE;
    }

    uint8_t *buf = heap_caps_malloc((size_t)file_len, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    if (buf == NULL)
    {
        buf = malloc((size_t)file_len);
    }
    if (buf == NULL)
    {
        fclose(f);
        return ESP_ERR_NO_MEM;
    }

    if (fread(buf, 1, (size_t)file_len, f) != (size_t)file_len)
    {
        free(buf);
        fclose(f);
        return ESP_FAIL;
    }
    fclose(f);

    esp_err_t err = ESP_ERR_INVALID_RESPONSE;
    uint8_t **sec_addrs = NULL;

    const Elf32_Ehdr *eh = (const Elf32_Ehdr *)buf;
    if (eh->e_ident[0] != ELFMAG0 || eh->e_ident[1] != ELFMAG1 ||
        eh->e_ident[2] != ELFMAG2 || eh->e_ident[3] != ELFMAG3 ||
        eh->e_ident[4] != ELFCLASS32 || eh->e_ident[5] != ELFDATA2LSB ||
        eh->e_type != ET_REL || eh->e_machine != EM_XTENSA)
    {
        ESP_LOGE(TAG, "Invalid Xtensa ELF32 relocatable header");
        goto cleanup;
    }

    if (eh->e_shoff == 0 || eh->e_shnum == 0 ||
        (size_t)eh->e_shoff + ((size_t)eh->e_shnum * sizeof(Elf32_Shdr)) > (size_t)file_len)
    {
        ESP_LOGE(TAG, "Corrupt ELF section header table");
        goto cleanup;
    }

    const Elf32_Shdr *shdrs = (const Elf32_Shdr *)(buf + eh->e_shoff);
    const char *shstrtab = "";
    if (eh->e_shstrndx < eh->e_shnum &&
        shdrs[eh->e_shstrndx].sh_offset + shdrs[eh->e_shstrndx].sh_size <= (size_t)file_len)
    {
        shstrtab = (const char *)(buf + shdrs[eh->e_shstrndx].sh_offset);
    }

    sec_addrs = calloc(eh->e_shnum, sizeof(uint8_t *));
    if (sec_addrs == NULL)
    {
        err = ESP_ERR_NO_MEM;
        goto cleanup;
    }

    size_t exec_total = 0;
    size_t data_total = 0;

    for (uint16_t i = 0; i < eh->e_shnum; i++)
    {
        const Elf32_Shdr *sh = &shdrs[i];
        if ((sh->sh_flags & SHF_ALLOC) == 0 || sh->sh_size == 0)
        {
            continue;
        }
        const char *sname = shstrtab + sh->sh_name;
        size_t align = (sh->sh_addralign < 4) ? 4 : sh->sh_addralign;

        if (is_exec_section(sh, sname))
        {
            exec_total = align_up(exec_total, align) + sh->sh_size;
        }
        else
        {
            data_total = align_up(data_total, align) + sh->sh_size;
        }
    }

    exec_total = align_up(exec_total, 32);
    data_total = align_up(data_total, 32);

    if (exec_total > 0)
    {
        out_elf->exec_mem = heap_caps_aligned_alloc(32, exec_total, MALLOC_CAP_EXEC);
        if (out_elf->exec_mem == NULL)
        {
            ESP_LOGE(TAG, "Failed to allocate %u bytes IRAM", (unsigned int)exec_total);
            err = ESP_ERR_NO_MEM;
            goto cleanup;
        }
        memset(out_elf->exec_mem, 0, exec_total);
        out_elf->exec_size = exec_total;
    }

    if (data_total > 0)
    {
        out_elf->data_mem = heap_caps_aligned_alloc(32, data_total, MALLOC_CAP_8BIT | MALLOC_CAP_INTERNAL);
        if (out_elf->data_mem == NULL)
        {
            out_elf->data_mem = heap_caps_aligned_alloc(32, data_total, MALLOC_CAP_8BIT);
        }
        if (out_elf->data_mem == NULL)
        {
            ESP_LOGE(TAG, "Failed to allocate %u bytes DRAM", (unsigned int)data_total);
            err = ESP_ERR_NO_MEM;
            goto cleanup;
        }
        memset(out_elf->data_mem, 0, data_total);
        out_elf->data_size = data_total;
    }

    size_t exec_cursor = 0;
    size_t data_cursor = 0;

    for (uint16_t i = 0; i < eh->e_shnum; i++)
    {
        const Elf32_Shdr *sh = &shdrs[i];
        if ((sh->sh_flags & SHF_ALLOC) == 0 || sh->sh_size == 0)
        {
            continue;
        }
        const char *sname = shstrtab + sh->sh_name;
        size_t align = (sh->sh_addralign < 4) ? 4 : sh->sh_addralign;
        uint8_t *dst = NULL;

        if (is_exec_section(sh, sname))
        {
            exec_cursor = align_up(exec_cursor, align);
            dst = (uint8_t *)out_elf->exec_mem + exec_cursor;
            exec_cursor += sh->sh_size;
        }
        else
        {
            data_cursor = align_up(data_cursor, align);
            dst = (uint8_t *)out_elf->data_mem + data_cursor;
            data_cursor += sh->sh_size;
        }

        sec_addrs[i] = dst;

        if (sh->sh_type == SHT_PROGBITS)
        {
            if (sh->sh_offset + sh->sh_size > (size_t)file_len)
            {
                err = ESP_ERR_INVALID_SIZE;
                goto cleanup;
            }
            memcpy(dst, buf + sh->sh_offset, sh->sh_size);
        }
    }

    const Elf32_Sym *symtab = NULL;
    size_t sym_count = 0;
    const char *strtab = NULL;
    size_t strtab_size = 0;

    for (uint16_t i = 0; i < eh->e_shnum; i++)
    {
        if (shdrs[i].sh_type == SHT_SYMTAB)
        {
            symtab = (const Elf32_Sym *)(buf + shdrs[i].sh_offset);
            sym_count = shdrs[i].sh_size / sizeof(Elf32_Sym);
            uint32_t str_idx = shdrs[i].sh_link;
            if (str_idx < eh->e_shnum)
            {
                strtab = (const char *)(buf + shdrs[str_idx].sh_offset);
                strtab_size = shdrs[str_idx].sh_size;
            }
            break;
        }
    }

    if (symtab == NULL || strtab == NULL)
    {
        ESP_LOGE(TAG, "ELF missing symbol or string table");
        goto cleanup;
    }

    for (uint16_t i = 0; i < eh->e_shnum; i++)
    {
        const Elf32_Shdr *sh = &shdrs[i];
        if (sh->sh_type != SHT_RELA)
        {
            continue;
        }
        uint32_t target_sec = sh->sh_info;
        if (target_sec >= eh->e_shnum || sec_addrs[target_sec] == NULL)
        {
            continue;
        }

        const Elf32_Rela *relas = (const Elf32_Rela *)(buf + sh->sh_offset);
        size_t rela_count = sh->sh_size / sizeof(Elf32_Rela);

        for (size_t r = 0; r < rela_count; r++)
        {
            uint32_t sym_idx = ELF32_R_SYM(relas[r].r_info);
            uint8_t r_type = ELF32_R_TYPE(relas[r].r_info);

            if (sym_idx >= sym_count)
            {
                err = ESP_ERR_INVALID_RESPONSE;
                goto cleanup;
            }

            const Elf32_Sym *sym = &symtab[sym_idx];
            const char *sym_name = (sym->st_name < strtab_size) ? (strtab + sym->st_name) : "";

            if (sym->st_shndx == SHN_UNDEF)
            {
                ESP_LOGE(TAG, "Unresolved external symbol in module: '%s'", sym_name);
                err = ESP_ERR_NOT_SUPPORTED;
                goto cleanup;
            }

            uint32_t sym_addr = 0;
            if (sym->st_shndx == SHN_ABS)
            {
                sym_addr = sym->st_value;
            }
            else if (sym->st_shndx < eh->e_shnum && sec_addrs[sym->st_shndx] != NULL)
            {
                sym_addr = (uint32_t)(uintptr_t)(sec_addrs[sym->st_shndx] + sym->st_value);
            }
            else
            {
                err = ESP_ERR_INVALID_RESPONSE;
                goto cleanup;
            }

            if (relas[r].r_offset >= shdrs[target_sec].sh_size)
            {
                err = ESP_ERR_INVALID_SIZE;
                goto cleanup;
            }

            uint8_t *patch_loc = sec_addrs[target_sec] + relas[r].r_offset;
            err = apply_xtensa_reloc(patch_loc, r_type, sym_addr, relas[r].r_addend);
            if (err != ESP_OK)
            {
                goto cleanup;
            }
        }
    }

    if (out_elf->exec_mem != NULL && out_elf->exec_size > 0)
    {
        Cache_WriteBack_Addr((uint32_t)(uintptr_t)out_elf->exec_mem, (uint32_t)out_elf->exec_size);
        Cache_Invalidate_ICache_All();
    }
    if (out_elf->data_mem != NULL && out_elf->data_size > 0)
    {
        Cache_WriteBack_Addr((uint32_t)(uintptr_t)out_elf->data_mem, (uint32_t)out_elf->data_size);
    }

    enose_module_entry_fn_t entry_fn = NULL;
    for (size_t s = 0; s < sym_count; s++)
    {
        const Elf32_Sym *sym = &symtab[s];
        if (sym->st_name < strtab_size &&
            strcmp(strtab + sym->st_name, ENOSE_MODULE_ENTRY_SYMBOL) == 0 &&
            sym->st_shndx < eh->e_shnum && sec_addrs[sym->st_shndx] != NULL)
        {
            entry_fn = (enose_module_entry_fn_t)(uintptr_t)(sec_addrs[sym->st_shndx] + sym->st_value);
            break;
        }
    }

    if (entry_fn == NULL)
    {
        ESP_LOGE(TAG, "Entry symbol '%s' not found", ENOSE_MODULE_ENTRY_SYMBOL);
        err = ESP_ERR_NOT_FOUND;
        goto cleanup;
    }

    const enose_module_desc_t *desc = entry_fn();
    if (desc == NULL || desc->magic != ENOSE_MODULE_MAGIC ||
        desc->abi_version != ENOSE_MODULE_ABI_VERSION ||
        desc->init == NULL || desc->start == NULL ||
        desc->stop == NULL || desc->deinit == NULL)
    {
        ESP_LOGE(TAG, "Invalid module descriptor or ABI version mismatch");
        err = ESP_ERR_INVALID_VERSION;
        goto cleanup;
    }

    out_elf->descriptor = desc;
    ESP_LOGI(TAG, "Loaded ELF module '%s' v%s (IRAM=%u B, DRAM=%u B)",
             desc->id, desc->version,
             (unsigned int)out_elf->exec_size, (unsigned int)out_elf->data_size);
    err = ESP_OK;

cleanup:
    free(sec_addrs);
    free(buf);
    if (err != ESP_OK)
    {
        enose_elf_unload(out_elf);
    }
    return err;
}

void enose_elf_unload(enose_loaded_elf_t *elf)
{
    if (elf == NULL)
    {
        return;
    }
    if (elf->exec_mem != NULL)
    {
        heap_caps_free(elf->exec_mem);
    }
    if (elf->data_mem != NULL)
    {
        heap_caps_free(elf->data_mem);
    }
    memset(elf, 0, sizeof(*elf));
}



