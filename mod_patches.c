/* AppRecipes.ModPatches.asi 1.4.0: applies our changes to files and plugins of other mods while the game loads them.
 * The files of those mods stay as their authors made them.
 *
 * Files: a mod opens its scripts, shaders and lists with CreateFileA or CreateFileW. We put our own function in its place in
 * the import table of the plugins in HOSTS. When the file is one of those in changes.h, we return a temporary file with our
 * changes.
 *
 * Plugins: we change the bytes in memory. For a plugin that is loaded after ours, Windows calls us when the file is in
 * memory and before any of its code runs. In the plugins that can be loaded before ours, the code we change runs later,
 * when a game starts.
 *
 * Streamed scripts: the game loads these from script.img when it needs them, for example the dance. We change the copy in
 * memory each time after the game loaded it.
 *
 * We change a file only when its checksum is that of the version we know, a plugin only when its build time and all the old
 * bytes match, and a streamed script only when all the old bytes match. A newer version of a mod is left as it is.
 *
 * AppRecipes.ModPatches.log, next to the .asi, has one line for each file, plugin and streamed script. */

#include <windows.h>
#include "plugin_log.h"
#include <stdint.h>
#include <stdlib.h>
#include <string.h>

/* The bytes `before` at a place become `after`. In a plugin and in a streamed script both have the same size. */
typedef struct { uint32_t place, size, new_size; const uint8_t *before, *after; } Change;
typedef struct {
    const char *name;
    uint32_t size, new_size, checksum, new_checksum; /* CRC-32 of the original file and of the changed one */
    const Change *changes;                           /* in the order of their places */
    uint32_t count;
} File;
typedef struct { const wchar_t *name; uint32_t build_time; const Change *changes; uint32_t count; } Plugin;
typedef struct { const char *name; const Change *changes; uint32_t count; } StreamedScript;

#include "changes.h"
#define COUNT(a) ((int)(sizeof(a) / sizeof *(a)))

/* CreateFileA or CreateFileW. `path` has the characters of the function in question. */
typedef HANDLE(WINAPI *CreateFileFn)(const void *path, DWORD access, DWORD share, LPSECURITY_ATTRIBUTES security, DWORD mode,
                                     DWORD flags, HANDLE like);

static CreateFileFn g_create; /* CreateFileW of kernel32 */
static const char *g_file_result[COUNT(FILES)], *g_streamed_result[COUNT(STREAMED_SCRIPTS)]; /* what the log says, or NULL */
static int g_plugin_state[COUNT(PLUGINS)];
enum { PLUGIN_WAITING, PLUGIN_CHANGED, PLUGIN_UNKNOWN, PLUGIN_LOGGED }; /* values of g_plugin_state */
static char g_log_path[MAX_PATH];

static void log_line(const char *format, ...) {
    va_list args;
    va_start(args, format);
    plugin_log_v(g_log_path, format, args);
    va_end(args);
}

/* Write the result to the log, but not when it is the same as the last time. */
static void log_result(const char **last, const char *name, const char *result) {
    if (*last && !strcmp(*last, result)) return;
    *last = result;
    log_line("%s: %s", name, result);
}

static uint32_t checksum(const uint8_t *data, uint32_t size) {
    uint32_t crc = ~0u;
    while (size--) {
        crc ^= *data++;
        for (int i = 0; i < 8; i++) crc = crc >> 1 ^ (0xEDB88320u & (0u - (crc & 1)));
    }
    return ~crc;
}

/* Change the bytes at `base` and return 1, or return 0 and change nothing when an old byte is different. */
static int apply(uint8_t *base, const Change *changes, uint32_t count) {
    for (uint32_t i = 0; i < count; i++)
        if (memcmp(base + changes[i].place, changes[i].before, changes[i].size)) return 0;
    for (uint32_t i = 0; i < count; i++) {
        DWORD old;
        uint8_t *place = base + changes[i].place;
        if (!VirtualProtect(place, changes[i].size, PAGE_EXECUTE_READWRITE, &old)) return 0;
        memcpy(place, changes[i].after, changes[i].size);
        VirtualProtect(place, changes[i].size, old, &old);
        FlushInstructionCache(GetCurrentProcess(), place, changes[i].size);
    }
    return 1;
}

static void change_plugin(int i, uint8_t *base) {
    if (g_plugin_state[i] != PLUGIN_WAITING) return;
    const IMAGE_NT_HEADERS32 *nt = (const IMAGE_NT_HEADERS32 *)(base + ((const IMAGE_DOS_HEADER *)base)->e_lfanew);
    int changed = nt->FileHeader.TimeDateStamp == PLUGINS[i].build_time && apply(base, PLUGINS[i].changes, PLUGINS[i].count);
    g_plugin_state[i] = changed ? PLUGIN_CHANGED : PLUGIN_UNKNOWN;
}

/* Change the plugins that are loaded, and write to the log what we did since the last call. */
static void change_loaded_plugins(void) {
    for (int i = 0; i < COUNT(PLUGINS); i++) {
        if (g_plugin_state[i] == PLUGIN_LOGGED) continue;
        uint8_t *base = (uint8_t *)GetModuleHandleW(PLUGINS[i].name);
        if (base) change_plugin(i, base);
        if (g_plugin_state[i] == PLUGIN_WAITING) continue;
        log_line("%ls: %s", PLUGINS[i].name,
                 g_plugin_state[i] == PLUGIN_CHANGED ? "changed." : "NOT CHANGED, it is another version or already has our changes.");
        g_plugin_state[i] = PLUGIN_LOGGED;
    }
}

/* The parameters of LdrRegisterDllNotification, which has no declaration in the Windows headers. */
typedef struct { USHORT length, maximum; const wchar_t *text; } NtString;
typedef struct { ULONG flags; const NtString *path, *name; void *base; ULONG size; } DllLoaded;
typedef VOID(CALLBACK *DllNotification)(ULONG reason, const DllLoaded *data, void *context);
typedef LONG(NTAPI *RegisterFn)(ULONG flags, DllNotification function, void *context, void **cookie);
enum { DLL_LOADED = 1 };

/* We do not write to the log here, because Windows calls this while it is loading a module. */
static void find_hosts(void);
static VOID CALLBACK on_dll(ULONG reason, const DllLoaded *data, void *context) {
    (void)context;
    if (reason != DLL_LOADED) return;
    for (int i = 0; i < COUNT(PLUGINS); i++) {
        size_t length = wcslen(PLUGINS[i].name);
        if (data->name->length == length * sizeof(wchar_t) && !_wcsnicmp(data->name->text, PLUGINS[i].name, length))
            change_plugin(i, data->base);
    }
    find_hosts();
}

/* Return a temporary file with the content, open at its start, or INVALID_HANDLE_VALUE. Windows deletes it on close. */
static HANDLE temporary_file(const uint8_t *data, uint32_t size) {
    wchar_t folder[MAX_PATH], path[MAX_PATH];
    DWORD written = 0;
    if (!GetTempPathW(MAX_PATH, folder) || !GetTempFileNameW(folder, L"arp", 0, path)) return INVALID_HANDLE_VALUE;
    HANDLE file = g_create(path, GENERIC_READ | GENERIC_WRITE | DELETE, FILE_SHARE_READ | FILE_SHARE_DELETE, NULL, CREATE_ALWAYS,
                           FILE_ATTRIBUTE_TEMPORARY | FILE_FLAG_DELETE_ON_CLOSE, NULL);
    if (file == INVALID_HANDLE_VALUE) return file;
    if (WriteFile(file, data, size, &written, NULL) && written == size && SetFilePointer(file, 0, NULL, FILE_BEGIN) == 0) return file;
    CloseHandle(file);
    return INVALID_HANDLE_VALUE;
}

/* Return a new file from the original one, or NULL when an old byte is different. */
static uint8_t *changed_content(const File *file, const uint8_t *data) {
    uint8_t *out = malloc(file->new_size ? file->new_size : 1), *to = out;
    uint32_t from = 0;
    if (!out) return NULL;
    for (uint32_t i = 0; i <= file->count; i++) {
        const Change *c = &file->changes[i];
        uint32_t end = i < file->count ? c->place : file->size;
        if (end < from || end > file->size || (uint32_t)(to - out) + end - from > file->new_size) goto different;
        memcpy(to, data + from, end - from);
        to += end - from;
        from = end;
        if (i == file->count) break;
        if (from + c->size > file->size || memcmp(data + from, c->before, c->size) || (uint32_t)(to - out) + c->new_size > file->new_size) goto different;
        memcpy(to, c->after, c->new_size);
        to += c->new_size;
        from += c->size;
    }
    if ((uint32_t)(to - out) == file->new_size && checksum(out, file->new_size) == file->new_checksum) return out;
different:
    free(out);
    return NULL;
}

/* Return a changed copy of an open file, or INVALID_HANDLE_VALUE when the file is not the version we know. */
static HANDLE changed_file(int index, HANDLE file) {
    const File *known = &FILES[index];
    const char *result = "NOT CHANGED, it is another version.";
    HANDLE temporary = INVALID_HANDLE_VALUE;
    uint32_t most = known->size > known->new_size ? known->size : known->new_size;
    LARGE_INTEGER size;
    DWORD read = 0;
    uint8_t *data = malloc(most);
    if (data && GetFileSizeEx(file, &size) && size.QuadPart <= most && ReadFile(file, data, (DWORD)size.QuadPart, &read, NULL) &&
        read == size.QuadPart) {
        uint32_t sum = checksum(data, read);
        if (read == known->new_size && sum == known->new_checksum) {
            result = "the file already has our changes.";
        } else if (read == known->size && sum == known->checksum) {
            uint8_t *changed = changed_content(known, data);
            if (changed) temporary = temporary_file(changed, known->new_size);
            free(changed);
            result = temporary != INVALID_HANDLE_VALUE ? "changed." : "NOT CHANGED, the changed copy could not be made.";
        }
    }
    SetFilePointer(file, 0, NULL, FILE_BEGIN);
    free(data);
    log_result(&g_file_result[index], known->name, result);
    return temporary;
}

/* A plugin that opens files of mods, and the function it uses. */
typedef struct { const wchar_t *plugin; const char *function; CreateFileFn open; } Host;
enum { HOST_COUNT = 4 };
static const Host HOSTS[HOST_COUNT];
static CreateFileFn g_next[HOST_COUNT]; /* what the host called before, which can be a function of Mod Loader */
static void *g_return[HOST_COUNT];      /* a `ret` instruction in the code of the host */

/* Return the address of a `ret` instruction in the code of the module, or NULL. */
static void *find_return(HMODULE module) {
    uint8_t *base = (uint8_t *)module;
    const IMAGE_NT_HEADERS32 *nt = (const IMAGE_NT_HEADERS32 *)(base + ((const IMAGE_DOS_HEADER *)base)->e_lfanew);
    const IMAGE_SECTION_HEADER *section = IMAGE_FIRST_SECTION(nt);
    for (int i = 0; i < nt->FileHeader.NumberOfSections; i++) {
        if (!(section[i].Characteristics & IMAGE_SCN_MEM_EXECUTE)) continue;
        void *found = memchr(base + section[i].VirtualAddress, 0xC3, section[i].Misc.VirtualSize);
        if (found) return found;
    }
    return NULL;
}

/* Call `function` with `return_to`, a `ret` instruction in a host, as the return address. That instruction then returns to
 * us. Mod Loader finds the plugin that opens a file from the return address, and looks for the file in the folder of that
 * plugin, so without this the path of a file in a mod folder does not exist. */
static __attribute__((naked, noinline)) HANDLE __cdecl open_as_host(void *return_to, CreateFileFn function, const void *path,
                                                                    DWORD access, DWORD share, LPSECURITY_ATTRIBUTES security,
                                                                    DWORD mode, DWORD flags, HANDLE like) {
    __asm__("pushl %ebp\n\t"
            "movl %esp, %ebp\n\t"
            "pushl $1f\n\t"
            "pushl 40(%ebp)\n\t"
            "pushl 36(%ebp)\n\t"
            "pushl 32(%ebp)\n\t"
            "pushl 28(%ebp)\n\t"
            "pushl 24(%ebp)\n\t"
            "pushl 20(%ebp)\n\t"
            "pushl 16(%ebp)\n\t"
            "pushl 8(%ebp)\n\t"
            "jmpl *12(%ebp)\n"
            "1:\n\t"
            "popl %ebp\n\t"
            "retl");
}

/* Return the place in FILES of the file at the path, or -1. */
static int find_file(int host, const void *path) {
    char narrow[MAX_PATH * 4];
    if (strcmp(HOSTS[host].function, "CreateFileW")) {
        path = strlen(path) < sizeof narrow ? path : "";
    } else {
        if (!WideCharToMultiByte(CP_ACP, 0, path, -1, narrow, sizeof narrow, NULL, NULL)) return -1;
        path = narrow;
    }
    const char *name = path;
    for (const char *c = path; *c; c++)
        if (*c == '\\' || *c == '/') name = c + 1;
    for (int i = 0; i < COUNT(FILES); i++)
        if (!_stricmp(name, FILES[i].name)) return i;
    return -1;
}

static void find_hosts(void);

/* Open one of our files for a host. Return 0 when it is another file, which the host then opens itself. */
static __declspec(noinline) int open_known_file(int host, const void *path, DWORD access, DWORD share, LPSECURITY_ATTRIBUTES security,
                                                DWORD mode, DWORD flags, HANDLE like, HANDLE *opened) {
    change_loaded_plugins();
    find_hosts();
    if (!path || mode != OPEN_EXISTING || !(access & GENERIC_READ) || (access & (GENERIC_WRITE | GENERIC_ALL)) || !g_return[host]) return 0;
    int index = find_file(host, path);
    if (index < 0) return 0;
    *opened = open_as_host(g_return[host], g_next[host], path, access, share, security, mode, flags, like);
    if (*opened == INVALID_HANDLE_VALUE) {
        DWORD error = GetLastError();
        log_result(&g_file_result[index], FILES[index].name, "NOT CHANGED, the mod could not open it.");
        SetLastError(error);
        return 1;
    }
    HANDLE changed = changed_file(index, *opened);
    if (changed != INVALID_HANDLE_VALUE) {
        CloseHandle(*opened);
        *opened = changed;
    }
    SetLastError(ERROR_SUCCESS);
    return 1;
}

/* A host calls its own one of these in place of its function. For all other files we jump to the next function, so that the
 * return address stays in the host. */
#define OPEN_FILE(host) \
    static HANDLE WINAPI open_file_##host(const void *path, DWORD access, DWORD share, LPSECURITY_ATTRIBUTES security, DWORD mode, \
                                          DWORD flags, HANDLE like) { \
        HANDLE opened; \
        if (open_known_file(host, path, access, share, security, mode, flags, like, &opened)) return opened; \
        __attribute__((musttail)) return g_next[host](path, access, share, security, mode, flags, like); \
    }
OPEN_FILE(0)
OPEN_FILE(1)
OPEN_FILE(2)
OPEN_FILE(3)
static const Host HOSTS[HOST_COUNT] = {
    {L"CLEO.asi", "CreateFileW", open_file_0},
    {L"V_HUD_by_DK22Pac.asi", "CreateFileA", open_file_1},
    {L"Urbanize (Junior_Djjr).asi", "CreateFileW", open_file_2},
    {L"ProperShaders.asi", "CreateFileW", open_file_3},
};

/* Put `function` in place of the import `import` in the import table of the module, and return the old one or NULL. */
static CreateFileFn replace_import(HMODULE module, const char *import, CreateFileFn function, CreateFileFn *next) {
    uint8_t *base = (uint8_t *)module;
    const IMAGE_NT_HEADERS32 *nt = (const IMAGE_NT_HEADERS32 *)(base + ((const IMAGE_DOS_HEADER *)base)->e_lfanew);
    const IMAGE_DATA_DIRECTORY *dir = &nt->OptionalHeader.DataDirectory[IMAGE_DIRECTORY_ENTRY_IMPORT];
    if (!dir->VirtualAddress || !dir->Size) return NULL;
    for (const IMAGE_IMPORT_DESCRIPTOR *d = (const IMAGE_IMPORT_DESCRIPTOR *)(base + dir->VirtualAddress); d->Name; d++) {
        if (!d->OriginalFirstThunk) continue;
        const IMAGE_THUNK_DATA32 *names = (const IMAGE_THUNK_DATA32 *)(base + d->OriginalFirstThunk);
        void **addresses = (void **)(base + d->FirstThunk);
        for (int i = 0; names[i].u1.AddressOfData; i++) {
            if (names[i].u1.Ordinal & IMAGE_ORDINAL_FLAG32) continue;
            const IMAGE_IMPORT_BY_NAME *name = (const IMAGE_IMPORT_BY_NAME *)(base + names[i].u1.AddressOfData);
            if (strcmp((const char *)name->Name, import)) continue;
            DWORD old;
            CreateFileFn before = (CreateFileFn)addresses[i];
            /* Windows has not filled in the table yet, and would replace our function. */
            if (addresses[i] == (void *)names[i].u1.AddressOfData) return NULL;
            if (!VirtualProtect(&addresses[i], sizeof(void *), PAGE_READWRITE, &old)) return NULL;
            *next = before;
            addresses[i] = (void *)function;
            VirtualProtect(&addresses[i], sizeof(void *), old, &old);
            return before;
        }
    }
    return NULL;
}

/* Hosts can be loaded after us. We look for them whenever another module is loaded or a known host opens a file. A host that is
 * being loaded has no addresses in its import table yet, so we wait until the next time. */
static void find_hosts(void) {
    static LONG busy;
    if (InterlockedExchange(&busy, 1)) return;
    for (int i = 0; i < HOST_COUNT; i++) {
        HMODULE module = g_next[i] ? NULL : GetModuleHandleW(HOSTS[i].plugin);
        if (!module) continue;
        g_return[i] = find_return(module);
        replace_import(module, HOSTS[i].function, HOSTS[i].open, &g_next[i]);
    }
    InterlockedExchange(&busy, 0);
}

/* One of the scripts of the game that are loaded when they are needed. The game has a list of these at the start of its
 * object for streamed scripts. */
typedef struct { uint8_t *data; uint32_t state; char name[20]; uint32_t size; } LoadedScript;
typedef char(__thiscall *LoadScriptFn)(LoadedScript *scripts, void *stream, int index);
static LoadScriptFn g_load_script;

static char __thiscall load_script(LoadedScript *scripts, void *stream, int index) {
    char loaded = g_load_script(scripts, stream, index);
    const LoadedScript *script = &scripts[index];
    if (!loaded || !script->data) return loaded;
    for (int i = 0; i < COUNT(STREAMED_SCRIPTS); i++) {
        const StreamedScript *known = &STREAMED_SCRIPTS[i];
        if (_strnicmp(script->name, known->name, sizeof script->name)) continue;
        const Change *last = &known->changes[known->count - 1];
        int changed = last->place + last->size <= script->size && apply(script->data, known->changes, known->count);
        log_result(&g_streamed_result[i], known->name, changed ? "changed." : "NOT CHANGED, it is another version or already has our changes.");
    }
    return loaded;
}

/* Watch the one place in GTA San Andreas 1.0 US where the game loads a streamed script. Return 0 when it is another game. */
static int watch_streamed_scripts(void) {
    uint8_t *const call = (uint8_t *)0x40CAB3; /* call the function that loads a script */
    static const uint8_t AFTER[] = {0x8B, 0x6C, 0x24, 0x34, 0x8D, 0x4C, 0x24, 0x14};
    MEMORY_BASIC_INFORMATION memory;
    DWORD old;
    int32_t distance;
    if (!VirtualQuery(call, &memory, sizeof memory) || memory.State != MEM_COMMIT || (memory.Protect & (PAGE_NOACCESS | PAGE_GUARD))) return 0;
    if (call[-5] != 0xB9 || call[0] != 0xE8 || memcmp(call + 5, AFTER, sizeof AFTER)) return 0;
    if (!VirtualProtect(call, 5, PAGE_EXECUTE_READWRITE, &old)) return 0;
    memcpy(&distance, call + 1, 4);
    g_load_script = (LoadScriptFn)(call + 5 + distance);
    distance = (int32_t)((uintptr_t)load_script - (uintptr_t)(call + 5));
    memcpy(call + 1, &distance, 4);
    VirtualProtect(call, 5, old, &old);
    FlushInstructionCache(GetCurrentProcess(), call, 5);
    return 1;
}

static int start(void) {
    g_create = (CreateFileFn)(void *)GetProcAddress(GetModuleHandleA("kernel32.dll"), "CreateFileW");
    if (g_create) find_hosts();
    if (!watch_streamed_scripts()) log_line("NOT CHANGED: the streamed scripts, because the game is another version.");
    RegisterFn register_notification = (RegisterFn)(void *)GetProcAddress(GetModuleHandleA("ntdll.dll"), "LdrRegisterDllNotification");
    void *cookie;
    if (!register_notification || register_notification(0, on_dll, NULL, &cookie))
        log_line("Windows does not tell us when a plugin is loaded, so we look for the plugins when CLEO opens a file.");
    change_loaded_plugins();
    return g_next[0] != NULL;
}

#ifndef MOD_PATCHES_TEST
BOOL WINAPI DllMain(HINSTANCE module, DWORD reason, LPVOID reserved) {
    (void)reserved;
    if (reason == DLL_PROCESS_ATTACH) {
        GetModuleFileNameA(module, g_log_path, sizeof g_log_path - 4);
        char *dot = strrchr(g_log_path, '.');
        strcpy(dot ? dot : g_log_path + strlen(g_log_path), ".log");
        log_line(start() ? "1.4.0 on." : "1.4.0: CLEO.asi is not loaded yet, or does not use CreateFileW.");
    }
    return TRUE;
}
#endif
