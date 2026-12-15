#include <string.h>
#include "kernel.h"
#include "arch/io.h"
#include "efi.h"

static const EFI_GUID KINGOLO_VAR_GUID = { 0x6b1e4a52, 0x8f0c, 0x4d3a, { 0x9e, 0x51, 0x2c, 0x7d, 0x18, 0x4f, 0xa3, 0x60 } };
static CHAR16 var_name[] = { 'K', 'i', 'n', 'g', 'o', 'l', 'o', 'S', 'e', 't', 't', 'i', 'n', 'g', 's', 0 };

int nvram_save(const void *data, size_t len)
{
    EFI_RUNTIME_SERVICES *rt = g_boot->runtime;
    if (!rt) return -1;
    uint64_t f = irq_save();
    EFI_STATUS s = rt->SetVariable(var_name, &KINGOLO_VAR_GUID,
                                   EFI_VARIABLE_NON_VOLATILE | EFI_VARIABLE_BOOTSERVICE_ACCESS | EFI_VARIABLE_RUNTIME_ACCESS,
                                   len, data);
    irq_restore(f);
    if (s != EFI_SUCCESS) kprintf("nvram: SetVariable failed (%llx)\n", (unsigned long long)s);
    return s == EFI_SUCCESS ? 0 : -1;
}

int nvram_clear(void) { return nvram_save(NULL, 0); }
