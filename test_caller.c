/* Checks with the built add-on that every file which we change reaches the plugin that opens it, when Mod Loader is between
 * the plugin and Windows. As in Mod Loader, a file of a mod is found only when the return address is in that plugin.
 *
 *     test_caller.exe <add-on> <list file>
 *
 * The same source is the program and, with -DHOST, a stand-in for a plugin that opens files. */
#include <windows.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#ifdef HOST
__declspec(dllexport) HANDLE open_it(const char *path) {
#ifdef HOST_ANSI
    HANDLE file = CreateFileA(path, GENERIC_READ, FILE_SHARE_READ, NULL, OPEN_EXISTING, 0, NULL);
#else
    wchar_t wide[MAX_PATH];
    MultiByteToWideChar(CP_ACP, 0, path, -1, wide, MAX_PATH);
    HANDLE file = CreateFileW(wide, GENERIC_READ, FILE_SHARE_READ, NULL, OPEN_EXISTING, 0, NULL);
#endif
    __asm__ volatile("" ::: "memory");
    return file;
}
#else
typedef HANDLE (*OpenFn)(const char *path);
/* The file names of the plugins, and the function with which each one opens files. */
static const struct { const char *plugin, *function; } HOSTS[] = {
    {"CLEO.asi", "CreateFileW"},
    {"V_HUD_by_DK22Pac.asi", "CreateFileA"},
    {"Urbanize (Junior_Djjr).asi", "CreateFileW"},
    {"ProperShaders.asi", "CreateFileW"},
};
static const char MOD_FOLDER[] = "in the mod folder\\";
static HMODULE g_host;
static const char *g_original; /* the file that Mod Loader finds for a path in MOD_FOLDER */
static int g_calls, g_right_caller, g_failed;

static int called_from_host(void *address) {
    HMODULE caller = NULL;
    GetModuleHandleExA(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT, address, &caller);
    g_calls++;
    g_right_caller += caller == g_host;
    return caller == g_host;
}
static const char *translate(const char *path, int from_host) {
    return from_host && !strncmp(path, MOD_FOLDER, strlen(MOD_FOLDER)) ? g_original : path;
}
static HANDLE WINAPI mod_loader_a(LPCSTR path, DWORD b, DWORD c, LPSECURITY_ATTRIBUTES d, DWORD e, DWORD f, HANDLE g) {
    return CreateFileA(translate(path, called_from_host(__builtin_return_address(0))), b, c, d, e, f, g);
}
static HANDLE WINAPI mod_loader_w(LPCWSTR path, DWORD b, DWORD c, LPSECURITY_ATTRIBUTES d, DWORD e, DWORD f, HANDLE g) {
    char narrow[MAX_PATH * 2];
    int from_host = called_from_host(__builtin_return_address(0));
    WideCharToMultiByte(CP_ACP, 0, path, -1, narrow, sizeof narrow, NULL, NULL);
    return CreateFileA(translate(narrow, from_host), b, c, d, e, f, g);
}
static void check(int ok, const char *what, const char *name) {
    printf("%s  %s: %s\n", ok ? "ok    " : "FAILED", name, what);
    g_failed += !ok;
}

static uint8_t *content(HANDLE file, DWORD *size) {
    DWORD read;
    if (file == INVALID_HANDLE_VALUE) return NULL;
    *size = GetFileSize(file, NULL);
    uint8_t *data = malloc(*size + 1);
    if (!ReadFile(file, data, *size, &read, NULL) || read != *size) *size = 0;
    CloseHandle(file);
    return data;
}

/* Put our stand-in for Mod Loader in the import table of the host. */
static void add_mod_loader(HMODULE host, const char *function) {
    void *real = (void *)GetProcAddress(GetModuleHandleA("kernel32.dll"), function);
    const IMAGE_NT_HEADERS32 *nt = (void *)((char *)host + ((IMAGE_DOS_HEADER *)host)->e_lfanew);
    void **words = (void **)host;
    for (DWORD i = 0; i < nt->OptionalHeader.SizeOfImage / 4; i++) {
        DWORD old;
        if (words[i] != real) continue;
        VirtualProtect(&words[i], 4, PAGE_READWRITE, &old);
        words[i] = strcmp(function, "CreateFileW") ? (void *)mod_loader_a : (void *)mod_loader_w;
    }
}

int main(int argc, char **argv) {
    enum { COUNT = sizeof HOSTS / sizeof *HOSTS };
    if (argc < 3) return 2;
    OpenFn open_it[COUNT];
    HMODULE module[COUNT];
    for (int i = 0; i < COUNT; i++) {
        module[i] = LoadLibraryA(HOSTS[i].plugin);
        if (!module[i]) return 3;
        open_it[i] = (OpenFn)(void *)GetProcAddress(module[i], "open_it");
        add_mod_loader(module[i], HOSTS[i].function);
    }
    check(LoadLibraryA(argv[1]) != NULL, "is loaded", "the add-on");
    char self[MAX_PATH];
    GetModuleFileNameA(NULL, self, MAX_PATH);
    for (int i = 0; i < COUNT; i++) {
        g_host = module[i];
        g_calls = g_right_caller = 0;
        for (int n = 0; n < 1000; n++) CloseHandle(open_it[i](self));
        check(g_calls == 1000 && g_right_caller == 1000, "each other file goes through Mod Loader, with the plugin as the caller", HOSTS[i].plugin);
        HANDLE file = open_it[i]("does not exist");
        check(file == INVALID_HANDLE_VALUE && GetLastError() == ERROR_FILE_NOT_FOUND, "a missing file gives the usual error", HOSTS[i].plugin);
        char line[2048], original[900], changed[900], path[1000], what[1100];
        FILE *list = fopen(argv[2], "rb");
        while (list && fgets(line, sizeof line, list)) {
            line[strcspn(line, "\r\n")] = 0;
            if (sscanf(line, "script|%899[^|]|%899[^|]", original, changed) != 2) continue;
            snprintf(path, sizeof path, "%s%s", MOD_FOLDER, strrchr(original, '\\') + 1);
            g_original = original;
            g_calls = g_right_caller = 0;
            DWORD size = 0, wanted_size = 0;
            uint8_t *data = content(open_it[i](path), &size);
            uint8_t *wanted = content(CreateFileA(changed, GENERIC_READ, FILE_SHARE_READ, NULL, OPEN_EXISTING, 0, NULL), &wanted_size);
            snprintf(what, sizeof what, "reads our version of %s", strrchr(original, '\\') + 1);
            check(data && wanted && size == wanted_size && !memcmp(data, wanted, size), what, HOSTS[i].plugin);
            check(g_calls == 1 && g_right_caller == 1, "and Mod Loader sees the plugin as the caller", HOSTS[i].plugin);
        }
        if (list) fclose(list);
    }
    printf("%d failed\n", g_failed);
    return g_failed != 0;
}
#endif
