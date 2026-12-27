/* Checks that a file read or a plugin loaded through the add-on is the same, byte for byte, as the file we changed.
 *
 *     test_changes.exe <list file>
 *
 * The list has the lines that make_changes.py reads. We load a plugin without running any of its code. */
#define MOD_PATCHES_TEST
#include "mod_patches.c"

static int g_failed;

static void check(int ok, const char *what, const char *name) {
    printf("%s  %s: %s\n", ok ? "ok    " : "FAILED", name, what);
    g_failed += !ok;
}

/* This calls CreateFileW through our import table, which the add-on changes as it does for CLEO.asi. */
static uint8_t *read_file(const char *path, long *size) {
    wchar_t wide[1000];
    DWORD read = 0;
    *size = -1;
    MultiByteToWideChar(CP_ACP, 0, path, -1, wide, 1000);
    HANDLE f = CreateFileW(wide, GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE, NULL, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, NULL);
    if (f == INVALID_HANDLE_VALUE) return NULL;
    long length = SetFilePointer(f, 0, NULL, FILE_END);
    SetFilePointer(f, 0, NULL, FILE_BEGIN);
    uint8_t *data = malloc(length + 1);
    if (ReadFile(f, data, length, &read, NULL) && read == (DWORD)length) *size = length;
    CloseHandle(f);
    return data;
}

static uint8_t *read_directly(const char *path, long *size) {
    HANDLE f = CreateFileA(path, GENERIC_READ, FILE_SHARE_READ, NULL, OPEN_EXISTING, 0, NULL);
    DWORD read = 0;
    *size = GetFileSize(f, NULL);
    uint8_t *data = malloc(*size + 1);
    ReadFile(f, data, *size, &read, NULL);
    CloseHandle(f);
    return data;
}

/* Subtract the load address from every place that contains an address, so two copies can be compared. */
static uint32_t copy_image(HMODULE module, uint8_t **out) {
    uint8_t *base = (uint8_t *)module;
    const IMAGE_NT_HEADERS32 *nt = (const IMAGE_NT_HEADERS32 *)(base + ((const IMAGE_DOS_HEADER *)base)->e_lfanew);
    uint32_t size = nt->OptionalHeader.SizeOfImage;
    uint8_t *data = calloc(1, size);
    const IMAGE_SECTION_HEADER *s = IMAGE_FIRST_SECTION(nt);
    for (int i = 0; i < nt->FileHeader.NumberOfSections; i++) {
        uint32_t length = s[i].Misc.VirtualSize;
        memcpy(data + s[i].VirtualAddress, base + s[i].VirtualAddress, length);
    }
    const IMAGE_DATA_DIRECTORY *dir = &nt->OptionalHeader.DataDirectory[IMAGE_DIRECTORY_ENTRY_BASERELOC];
    for (uint32_t o = 0; o < dir->Size;) {
        const IMAGE_BASE_RELOCATION *block = (const IMAGE_BASE_RELOCATION *)(base + dir->VirtualAddress + o);
        const WORD *entry = (const WORD *)(block + 1);
        for (uint32_t i = 0; i < (block->SizeOfBlock - sizeof *block) / 2; i++)
            if (entry[i] >> 12 == IMAGE_REL_BASED_HIGHLOW) *(uint32_t *)(data + block->VirtualAddress + (entry[i] & 0xFFF)) -= (uint32_t)base;
        o += block->SizeOfBlock;
    }
    /* Windows writes a random number, the security cookie, in each copy it loads. */
    dir = &nt->OptionalHeader.DataDirectory[IMAGE_DIRECTORY_ENTRY_LOAD_CONFIG];
    if (dir->VirtualAddress) {
        uint32_t cookie = ((const IMAGE_LOAD_CONFIG_DIRECTORY32 *)(base + dir->VirtualAddress))->SecurityCookie;
        if (cookie) memset(data + (cookie - (uint32_t)base), 0, 4);
    }
    *out = data;
    return size;
}

static void **import_slot(HMODULE module) {
    uint8_t *base = (uint8_t *)module;
    const IMAGE_NT_HEADERS32 *nt = (const IMAGE_NT_HEADERS32 *)(base + ((const IMAGE_DOS_HEADER *)base)->e_lfanew);
    const IMAGE_IMPORT_DESCRIPTOR *d = (const IMAGE_IMPORT_DESCRIPTOR *)(base + nt->OptionalHeader.DataDirectory[IMAGE_DIRECTORY_ENTRY_IMPORT].VirtualAddress);
    for (; d->Name; d++) {
        const IMAGE_THUNK_DATA32 *names = (const IMAGE_THUNK_DATA32 *)(base + d->OriginalFirstThunk);
        for (int i = 0; d->OriginalFirstThunk && names[i].u1.AddressOfData; i++)
            if (!(names[i].u1.Ordinal & IMAGE_ORDINAL_FLAG32) &&
                !strcmp((const char *)((const IMAGE_IMPORT_BY_NAME *)(base + names[i].u1.AddressOfData))->Name, "CreateFileW"))
                return (void **)(base + d->FirstThunk) + i;
    }
    return NULL;
}

/* This has the place of the function with which the game loads a streamed script. */
static char __thiscall script_is_loaded(LoadedScript *scripts, void *stream, int index) {
    (void)scripts, (void)stream, (void)index;
    return 1;
}

/* Return the place of the first change in the streamed script with this file name. */
static uint32_t known_place(const char *file) {
    for (int i = 0; i < COUNT(STREAMED_SCRIPTS); i++)
        if (!_strnicmp(file, STREAMED_SCRIPTS[i].name, strcspn(file, "."))) return STREAMED_SCRIPTS[i].changes[0].place;
    return 0;
}

int main(int argc, char **argv) {
    char line[2048];
    int scripts = 0, plugins = 0, streamed = 0;
    FILE *list = argc > 1 ? fopen(argv[1], "rb") : NULL;
    if (!list) return 2;
    strcpy(g_log_path, "test_changes.log");
    static struct { char kind[16], original[900], changed[900]; } items[64];
    int count = 0;
    while (count < 64 && fgets(line, sizeof line, list)) {
        line[strcspn(line, "\r\n")] = 0;
        if (sscanf(line, "%15[^|]|%899[^|]|%899[^|]", items[count].kind, items[count].original, items[count].changed) == 3) count++;
    }
    fclose(list);
    for (int i = 0; i < count; i++)
        if (!strcmp(items[i].kind, "plugin")) check(LoadLibraryExA(items[i].original, NULL, DONT_RESOLVE_DLL_REFERENCES) != NULL, "loaded", items[i].original);
    start();
    check(replace_import(GetModuleHandleA(NULL), "CreateFileW", open_file_0, &g_next[0]) != NULL, "CreateFileW replaced", "test");
    g_return[0] = find_return(GetModuleHandleA(NULL));
    if (argc > 2) {
        for (int i = 2; i < argc; i++) {
            CreateFileFn next = NULL;
            HMODULE host = LoadLibraryExA(argv[i], NULL, DONT_RESOLVE_DLL_REFERENCES);
            void **slot = host ? import_slot(host) : NULL;
            check(slot && !replace_import(host, "CreateFileW", open_file_3, &next) && !next, "a plugin that is still being loaded is left for later", argv[i]);
            DWORD old;
            if (!slot || !VirtualProtect(slot, sizeof *slot, PAGE_READWRITE, &old)) continue;
            *slot = (void *)g_create;
            check(replace_import(host, "CreateFileW", open_file_3, &next) == g_create && *slot == (void *)open_file_3, "and hooked when it is ready", argv[i]);
        }
    }
    for (int i = 0; i < count; i++) {
        const char *name = strrchr(items[i].changed, '\\') + 1;
        long size, wanted_size, untouched_size;
        if (!strcmp(items[i].kind, "script")) {
            uint8_t *before = read_directly(items[i].original, &untouched_size);
            uint8_t *data = read_file(items[i].original, &size), *wanted = read_directly(items[i].changed, &wanted_size);
            check(size == wanted_size && !memcmp(data, wanted, size), "the original read through the add-on equals our file", name);
            check(size != untouched_size || memcmp(data, before, size), "and differs from the original", name);
            data = read_file(items[i].original, &size);
            check(size == wanted_size && !memcmp(data, wanted, size), "the same when it is read again", name);
            data = read_file(items[i].changed, &size);
            check(size == wanted_size && !memcmp(data, wanted, size), "our own file is not changed again", name);
            /* A version we do not know: one byte differs. */
            char other[MAX_PATH];
            CreateDirectoryA("other", NULL);
            snprintf(other, sizeof other, "other\\%s", name);
            before[untouched_size - 1] ^= 1;
            HANDLE f = CreateFileA(other, GENERIC_WRITE, 0, NULL, CREATE_ALWAYS, 0, NULL);
            DWORD written;
            WriteFile(f, before, untouched_size, &written, NULL);
            CloseHandle(f);
            data = read_file(other, &size);
            check(size == untouched_size && !memcmp(data, before, size), "another version is left as it is", name);
            DeleteFileA(other);
            scripts++;
        } else if (!strcmp(items[i].kind, "streamed")) {
            uint8_t *data = read_directly(items[i].original, &size), *wanted = read_directly(items[i].changed, &wanted_size);
            LoadedScript script = {data, 0, "", size};
            strncpy(script.name, name, strcspn(name, "."));
            g_load_script = script_is_loaded;
            check(load_script(&script, NULL, 0) && size == wanted_size && !memcmp(data, wanted, size), "the loaded script equals our file", name);
            check(load_script(&script, NULL, 0) && !memcmp(data, wanted, size), "a changed script is not changed again", name);
            data[known_place(name)] ^= 1;
            uint8_t *other = malloc(size);
            memcpy(other, data, size);
            check(load_script(&script, NULL, 0) && !memcmp(data, other, size), "another version is left as it is", name);
            streamed++;
        } else {
            uint8_t *a, *b;
            HMODULE ours = GetModuleHandleA(name);
            HMODULE wanted = LoadLibraryExA(items[i].changed, NULL, DONT_RESOLVE_DLL_REFERENCES);
            check(ours && wanted && ours != wanted, "both copies are loaded", name);
            uint32_t sa = copy_image(ours, &a), sb = copy_image(wanted, &b);
            check(sa == sb && !memcmp(a, b, sa), "the original in memory equals our file in memory", name);
            for (uint32_t o = 0, shown = 0; sa == sb && o < sa && shown < 8; o++)
                if (a[o] != b[o]) printf("        %X: %02X, ours %02X\n", o, a[o], b[o]), shown++;
            plugins++;
        }
    }
    RemoveDirectoryA("other");
    check(scripts == COUNT(FILES) && plugins == COUNT(PLUGINS) && streamed == COUNT(STREAMED_SCRIPTS), "every change was tested", "all");
    printf("%d failed\n", g_failed);
    return g_failed != 0;
}
