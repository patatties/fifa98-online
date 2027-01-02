// Build as an x86 console test with the net DLL's compiler and libraries, without -shared.
// Each invocation starts with fresh DLL state. Do not initialize any game hooks or Steam.
#define WIN32_LEAN_AND_MEAN
#include <winsock2.h>
#include <windows.h>
static int attempts;
static HMODULE WINAPI no_load(LPCSTR path) { (void)path; attempts++; return NULL; }
#define LoadLibraryA no_load
#include "../net/fifa98net.c"

int main(int argc, char **argv)
{
    if (argc != 2) return 2;
    int i = atoi(argv[1]);
    const struct { const char *host, *who, *join; int kind, loads, friends, invite; } cases[] = {
        {"lan", NULL, NULL, AUTO_HOST, 0, 0, 0},
        {"LaN", "private", NULL, AUTO_HOST, 0, 0, 0},
        {"lan", "friends", NULL, AUTO_HOST, 0, 0, 0},
        {"steam", "private", NULL, AUTO_HOST, 1, 1, 1},
        {"steam", "friends", NULL, AUTO_HOST, 1, 1, 0},
        {"steam", "all", NULL, AUTO_HOST, 1, 0, 0},
        {NULL, NULL, NULL, AUTO_OFF, 1, 0, 0},
        {NULL, NULL, "steam:1", AUTO_JOIN, 1, 0, 0},
        {NULL, NULL, "lan:127.0.0.1", AUTO_JOIN, 1, 0, 0},
    };
    if (i < 0 || i >= (int)ARRAYSIZE(cases)) return 2;
    SetEnvironmentVariableA("FIFA98_HOST", cases[i].host);
    SetEnvironmentVariableA("FIFA98_WHO", cases[i].who);
    SetEnvironmentVariableA("FIFA98_JOIN", cases[i].join);
    auto_init();
    int first = steam_start(), second = steam_start();
    printf("case %d: kind=%d loads=%d friends=%d private=%d\n", i, g_auto.kind, attempts, g_auto.friends_only, g_private);
    return first || second || attempts != cases[i].loads || g_auto.kind != cases[i].kind ||
           g_auto.friends_only != cases[i].friends || g_private != cases[i].invite;
}
