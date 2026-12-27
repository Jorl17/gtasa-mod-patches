/* Checks the built add-on with the code of the game and of GTA V HUD, without starting the game.
 *
 *     test_game.exe <add-on> <gta_sa.exe> <list file> <V_HUD_by_DK22Pac.asi>
 *
 * We copy the sections of gta_sa.exe to their addresses, so that the add-on and the HUD find the code that they change. Then
 * we run the instructions with which the game loads a streamed script, and the function with which the HUD reads
 * controls.dat. The current folder must have the HUD, and the folder GTAVHud_by_DK22Pac with its ini and
 * the original controls.dat. The keys that the
 * HUD found are then in VHUD_debug.log, next to the HUD. */
#include <windows.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static int g_failed;
static void check(int ok, const char *what) { printf("%s  %s\n", ok ? "ok    " : "FAILED", what); fflush(stdout); g_failed += !ok; }

static uint8_t *read_file(const char *path, DWORD *size) {
    HANDLE file = CreateFileA(path, GENERIC_READ, FILE_SHARE_READ, NULL, OPEN_EXISTING, 0, NULL);
    DWORD read;
    if (file == INVALID_HANDLE_VALUE) return NULL;
    *size = GetFileSize(file, NULL);
    uint8_t *data = malloc(*size);
    ReadFile(file, data, *size, &read, NULL);
    CloseHandle(file);
    return data;
}

static int copy_game(const char *path) {
    DWORD size;
    uint8_t *file = read_file(path, &size);
    if (!file) return 0;
    const IMAGE_NT_HEADERS32 *nt = (const IMAGE_NT_HEADERS32 *)(file + ((const IMAGE_DOS_HEADER *)file)->e_lfanew);
    uint8_t *base = (uint8_t *)nt->OptionalHeader.ImageBase;
    if (VirtualAlloc(base, nt->OptionalHeader.SizeOfImage, MEM_COMMIT, PAGE_EXECUTE_READWRITE) != base) return 0;
    memcpy(base, file, nt->OptionalHeader.SizeOfHeaders);
    const IMAGE_SECTION_HEADER *section = IMAGE_FIRST_SECTION(nt);
    for (int i = 0; i < nt->FileHeader.NumberOfSections; i++)
        memcpy(base + section[i].VirtualAddress, file + section[i].PointerToRawData, min(section[i].SizeOfRawData, section[i].Misc.VirtualSize));
    return 1;
}

static void write_jump(uint32_t at, const void *to) {
    *(uint8_t *)at = 0xE9;
    *(int32_t *)(at + 1) = (int32_t)((uint32_t)to - at - 5);
}

/* These have the place of three functions of the game, which need its open files and its memory manager. */
static char __cdecl find_chunk(void *stream, const char *text) { (void)stream, (void)text; return 1; }
static uint32_t __cdecl read_stream(const uint8_t *stream, void *to, uint32_t size) { memcpy(to, stream, size); return size; }

static uint32_t g_stream, g_model, g_after;
/* Run the game's code from 0x40CAA6, which loads the script with the number g_model, up to 0x40CAB8. */
static __attribute__((naked)) void load_in_game(void) {
    __asm__("pushal\n\t"
            "movl %0, %%edi\n\t"
            "movl %1, %%esi\n\t"
            "movl $1f, %2\n\t"
            "movl $0x40CAA6, %%eax\n\t"
            "jmpl *%%eax\n"
            "1:\n\t"
            "popal\n\t"
            "retl" :: "m"(g_stream), "m"(g_model), "m"(g_after));
}

static void test_streamed_script(const char *list_path) {
    enum { FIRST_MODEL = 0x6676, NUMBER = 5 };
    struct { uint8_t *data; uint32_t state; char name[20]; uint32_t size; } *scripts = (void *)0xA47B60;
    char line[2048], original[900], changed[900];
    FILE *list = fopen(list_path, "rb");
    int found = 0;
    while (list && !found && fgets(line, sizeof line, list)) {
        line[strcspn(line, "\r\n")] = 0;
        found = sscanf(line, "streamed|%899[^|]|%899[^|]", original, changed) == 2;
    }
    DWORD size = 0, wanted_size = 0;
    uint8_t *data = found ? read_file(original, &size) : NULL, *wanted = found ? read_file(changed, &wanted_size) : NULL;
    check(data && wanted && size == wanted_size, "both versions of the dance script were read");
    if (!data || !wanted) return;
    write_jump(0x464FF0, find_chunk);
    write_jump(0x821195, malloc);
    write_jump(0x7EC9D0, read_stream);
    memcpy((void *)0x40CAB8, "\xFF\x25", 2); /* back to load_in_game */
    *(void **)0x40CABA = &g_after;
    g_stream = (uint32_t)data;
    g_model = FIRST_MODEL + NUMBER;
    for (int time = 1; time <= 2; time++) {
        strcpy(scripts[NUMBER].name, "DANCE");
        scripts[NUMBER].size = 0x43DC; /* from the list in main.scm */
        scripts[NUMBER].data = NULL;
        load_in_game();
        check(scripts[NUMBER].data && !memcmp(scripts[NUMBER].data, wanted, scripts[NUMBER].size), "the dance script that the game loaded has our changes");
    }
    strcpy(scripts[NUMBER].name, "DANCER");
    load_in_game();
    check(!memcmp(scripts[NUMBER].data, data, scripts[NUMBER].size), "a script with another name is not changed");
}

/* Load a plugin of the current folder, and not one with the same name next to this program. */
static HMODULE load_plugin(const char *name) {
    char path[MAX_PATH];
    return GetFullPathNameA(name, MAX_PATH, path, NULL) ? LoadLibraryA(path) : NULL;
}

static LONG CALLBACK show_crash(EXCEPTION_POINTERS *crash) {
    printf("error %lX at %p\n", crash->ExceptionRecord->ExceptionCode, crash->ExceptionRecord->ExceptionAddress);
    fflush(stdout);
    return EXCEPTION_CONTINUE_SEARCH;
}

/* Start this program again with the addresses of the game reserved before anything else can use them. */
static int run_with_reserved_addresses(void) {
    char self[MAX_PATH];
    STARTUPINFOA startup = {.cb = sizeof startup};
    PROCESS_INFORMATION process;
    DWORD code = 3;
    GetModuleFileNameA(NULL, self, MAX_PATH);
    SetEnvironmentVariableA("TEST_GAME_RESERVED", "1");
    if (!CreateProcessA(self, GetCommandLineA(), NULL, NULL, TRUE, CREATE_SUSPENDED, NULL, NULL, &startup, &process)) return code;
    if (!VirtualAllocEx(process.hProcess, (void *)0x400000, 0x1200000, MEM_RESERVE, PAGE_EXECUTE_READWRITE)) printf("error %lu\n", GetLastError());
    ResumeThread(process.hThread);
    WaitForSingleObject(process.hProcess, 40000);
    GetExitCodeProcess(process.hProcess, &code);
    return (int)code;
}

int main(int argc, char **argv) {
    if (argc < 5) return 2;
    if (!getenv("TEST_GAME_RESERVED")) return run_with_reserved_addresses();
    SetUnhandledExceptionFilter(show_crash);
    check(copy_game(argv[2]), "the code of the game is at its address");
    HMODULE hud = load_plugin(argv[4]);
    check(hud != NULL, "GTA V HUD is loaded, before the add-on");
    check(load_plugin(argv[1]) != NULL, "the add-on is loaded");
    if (hud) {
        void (*start_hud)(void) = (void (*)(void))((uint8_t *)hud + 0x25440); /* the game calls this when it starts */
        void (*read_controls)(void) = (void (*)(void))((uint8_t *)hud + 0x12C0);
        start_hud();
        check(1, "the HUD started");
        read_controls();
        BOOL(WINAPI *end_hud)(HMODULE, DWORD, void *) = (void *)((uint8_t *)hud + 0x253E0);
        end_hud(hud, DLL_PROCESS_DETACH, NULL); /* this writes its log to the disk */
        check(1, "the HUD read controls.dat");
    }
    test_streamed_script(argv[3]);
    printf("%d failed\n", g_failed);
    fflush(stdout);
    TerminateProcess(GetCurrentProcess(), g_failed != 0); /* the HUD must not clean up a game that never started */
}
