#include "efi.h"
#include "bootinfo.h"

void kmain(BootInfo *info) __attribute__((noreturn));

static BootInfo g_boot;
static uint8_t kernel_stack[256 * 1024] __attribute__((aligned(16)));
static uint8_t map_buf[64 * 1024] __attribute__((aligned(16)));

static const EFI_GUID GOP_GUID = { 0x9042a9de, 0x23dc, 0x4a38, { 0x96, 0xfb, 0x7a, 0xde, 0xd0, 0x80, 0x51, 0x6a } };
static const EFI_GUID ACPI2_GUID = { 0x8868e871, 0xe4f1, 0x11d3, { 0xbc, 0x22, 0x00, 0x80, 0xc7, 0x3c, 0x88, 0x81 } };

static const EFI_GUID LOADED_IMAGE_GUID = { 0x5b1b31a1, 0x9562, 0x11d2, { 0x8e, 0x3f, 0x00, 0xa0, 0xc9, 0x69, 0x72, 0x3b } };
static const EFI_GUID SFS_GUID = { 0x964e5b22, 0x6459, 0x11d2, { 0x8e, 0x39, 0x00, 0xa0, 0xc9, 0x69, 0x72, 0x3b } };

#define FILE_LIMIT (256ull << 20)
static uint64_t loaded_bytes;

static void load_tree(EFI_BOOT_SERVICES *bs, EFI_FILE_PROTOCOL *dir, char *prefix, int plen, int depth)
{
    static uint8_t info_buf[1024] __attribute__((aligned(8)));
    for (;;) {
        UINTN size = sizeof info_buf;
        if (dir->Read(dir, &size, info_buf) != EFI_SUCCESS || size == 0) break;
        EFI_FILE_INFO *fi = (EFI_FILE_INFO *)info_buf;
        char name[64];
        int n = 0;
        for (CHAR16 *c = fi->FileName; *c && n < 63; c++) name[n++] = *c < 128 ? (char)*c : '_';
        name[n] = 0;
        if (name[0] == '.' || plen + n + 2 >= 96) continue;
        EFI_FILE_PROTOCOL *f;
        if (dir->Open(dir, &f, fi->FileName, EFI_FILE_MODE_READ, 0) != EFI_SUCCESS) continue;
        char path[96];
        for (int i = 0; i < plen; i++) path[i] = prefix[i];
        path[plen] = '/';
        for (int i = 0; i <= n; i++) path[plen + 1 + i] = name[i];
        if (fi->Attribute & EFI_FILE_DIRECTORY) {
            if (depth < 4) load_tree(bs, f, path, plen + 1 + n, depth + 1);
        } else if (g_boot.nfiles < MAX_BOOT_FILES && fi->FileSize && loaded_bytes + fi->FileSize <= FILE_LIMIT) {
            void *buf;
            UINTN len = fi->FileSize;
            if (bs->AllocatePool(EfiLoaderData, len, &buf) == EFI_SUCCESS) {
                if (f->Read(f, &len, buf) == EFI_SUCCESS) {
                    BootFile *bf = &g_boot.files[g_boot.nfiles++];
                    for (int i = 0; i < 96; i++) bf->path[i] = path[i];
                    bf->data = buf;
                    bf->size = len;
                    loaded_bytes += len;
                }
            }
        }
        f->Close(f);
    }
}

static void load_user_files(EFI_HANDLE image, EFI_BOOT_SERVICES *bs)
{
    EFI_LOADED_IMAGE_PROTOCOL *li;
    EFI_SIMPLE_FILE_SYSTEM_PROTOCOL *fs;
    EFI_FILE_PROTOCOL *root, *dir;
    if (bs->HandleProtocol(image, &LOADED_IMAGE_GUID, (void **)&li) != EFI_SUCCESS) return;
    if (bs->HandleProtocol(li->DeviceHandle, &SFS_GUID, (void **)&fs) != EFI_SUCCESS) return;
    if (fs->OpenVolume(fs, &root) != EFI_SUCCESS) return;
    static CHAR16 kdir[] = { 'k', 'i', 'n', 'g', 'o', 'l', 'o', 0 };
    if (root->Open(root, &dir, kdir, EFI_FILE_MODE_READ, 0) == EFI_SUCCESS) {
        char prefix[96];
        load_tree(bs, dir, prefix, 0, 0);
        dir->Close(dir);
    }
    root->Close(root);
}

static const EFI_GUID KINGOLO_VAR_GUID = { 0x6b1e4a52, 0x8f0c, 0x4d3a, { 0x9e, 0x51, 0x2c, 0x7d, 0x18, 0x4f, 0xa3, 0x60 } };
static void load_saved_settings(EFI_SYSTEM_TABLE *st)
{
    static CHAR16 name[] = { 'K', 'i', 'n', 'g', 'o', 'l', 'o', 'S', 'e', 't', 't', 'i', 'n', 'g', 's', 0 };
    UINTN size = 0;
    uint32_t attr;
    EFI_STATUS s = st->RuntimeServices->GetVariable(name, &KINGOLO_VAR_GUID, &attr, &size, 0);
    if (!size || size > 65536 || g_boot.nfiles >= MAX_BOOT_FILES) return;
    (void)s;
    void *buf;
    if (st->BootServices->AllocatePool(EfiLoaderData, size, &buf) != EFI_SUCCESS) return;
    if (st->RuntimeServices->GetVariable(name, &KINGOLO_VAR_GUID, &attr, &size, buf) != EFI_SUCCESS) return;
    BootFile *bf = &g_boot.files[g_boot.nfiles++];
    const char *p = "config/saved.rk";
    for (int i = 0; p[i] || (bf->path[i] = 0); i++) bf->path[i] = p[i];
    bf->data = buf;
    bf->size = size;
}

static void say(EFI_SYSTEM_TABLE *st, const char *s)
{
    CHAR16 buf[128];
    int i = 0;
    while (*s && i < 126) buf[i++] = (CHAR16)*s++;
    buf[i] = 0;
    st->ConOut->OutputString(st->ConOut, buf);
}

static int guid_eq(const EFI_GUID *a, const EFI_GUID *b)
{
    const uint8_t *x = (const uint8_t *)a, *y = (const uint8_t *)b;
    for (int i = 0; i < 16; i++)
        if (x[i] != y[i]) return 0;
    return 1;
}

static void pick_mode(EFI_GRAPHICS_OUTPUT_PROTOCOL *gop)
{
    uint32_t best = gop->Mode->Mode;
    uint64_t best_score = 0;
    for (uint32_t m = 0; m < gop->Mode->MaxMode; m++) {
        EFI_GRAPHICS_OUTPUT_MODE_INFORMATION *info;
        UINTN size;
        if (gop->QueryMode(gop, m, &size, &info) != EFI_SUCCESS) continue;
        if (info->PixelFormat != PixelBlueGreenRedReserved8BitPerColor &&
            info->PixelFormat != PixelRedGreenBlueReserved8BitPerColor)
            continue;
        uint64_t w = info->HorizontalResolution, h = info->VerticalResolution;
        uint64_t score = (w <= 2560) ? w * h : 1;
        if (w == 1920 && h == 1080) score = ~0ULL;
        if (score > best_score) {
            best_score = score;
            best = m;
        }
    }
    if (best != gop->Mode->Mode) gop->SetMode(gop, best);
}

EFI_STATUS efi_main(EFI_HANDLE image, EFI_SYSTEM_TABLE *st)
{
    EFI_BOOT_SERVICES *bs = st->BootServices;
    bs->SetWatchdogTimer(0, 0, 0, 0);
    say(st, "Kingolo: starting\r\n");

    EFI_GRAPHICS_OUTPUT_PROTOCOL *gop = 0;
    if (bs->LocateProtocol(&GOP_GUID, 0, (void **)&gop) != EFI_SUCCESS || !gop) {
        say(st, "Kingolo: no graphics output, cannot continue\r\n");
        for (;;) __asm__ volatile("hlt");
    }
    pick_mode(gop);
    EFI_GRAPHICS_OUTPUT_MODE_INFORMATION *mi = gop->Mode->Info;
    g_boot.fb = (uint32_t *)(uintptr_t)gop->Mode->FrameBufferBase;
    g_boot.width = mi->HorizontalResolution;
    g_boot.height = mi->VerticalResolution;
    g_boot.pitch = mi->PixelsPerScanLine;
    g_boot.bgr = mi->PixelFormat == PixelBlueGreenRedReserved8BitPerColor;

    for (UINTN i = 0; i < st->NumberOfTableEntries; i++)
        if (guid_eq(&st->ConfigurationTable[i].VendorGuid, &ACPI2_GUID))
            g_boot.acpi_rsdp = st->ConfigurationTable[i].VendorTable;

    load_user_files(image, bs);
    load_saved_settings(st);
    g_boot.runtime = st->RuntimeServices;

    UINTN map_size, key, desc_size;
    uint32_t desc_ver;
    for (int tries = 0;; tries++) {
        map_size = sizeof map_buf;
        if (bs->GetMemoryMap(&map_size, (EFI_MEMORY_DESCRIPTOR *)map_buf, &key, &desc_size, &desc_ver) != EFI_SUCCESS) {
            say(st, "Kingolo: GetMemoryMap failed\r\n");
            for (;;) __asm__ volatile("hlt");
        }
        if (bs->ExitBootServices(image, key) == EFI_SUCCESS) break;
        if (tries > 8) for (;;) __asm__ volatile("hlt");
    }

    for (UINTN off = 0; off + desc_size <= map_size; off += desc_size) {
        EFI_MEMORY_DESCRIPTOR *d = (EFI_MEMORY_DESCRIPTOR *)(map_buf + off);
        int usable = d->Type == EfiConventionalMemory || d->Type == EfiBootServicesCode ||
                     d->Type == EfiBootServicesData || d->Type == EfiLoaderCode || d->Type == EfiLoaderData;
        if (usable) g_boot.total_bytes += d->NumberOfPages * 4096;
        if (d->Type != EfiConventionalMemory || d->PhysicalStart < 0x100000) continue;
        if (g_boot.nfree < MAX_REGIONS) {
            g_boot.free[g_boot.nfree].base = d->PhysicalStart;
            g_boot.free[g_boot.nfree].pages = d->NumberOfPages;
            g_boot.nfree++;
        }
    }

    uintptr_t top = ((uintptr_t)(kernel_stack + sizeof kernel_stack) & ~(uintptr_t)15) - 32;
    __asm__ volatile("mov %0, %%rsp\n\t"
                     "xor %%ebp, %%ebp\n\t"
                     "call kmain\n\t"
                     :
                     : "r"(top), "c"(&g_boot)
                     : "memory");
    __builtin_unreachable();
}
