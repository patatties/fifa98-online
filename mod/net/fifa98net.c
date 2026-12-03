// fifa98net.dll - LAN (and later Steam) multiplayer for FIFA: Road to World Cup 98.
//
// Loaded by the entry stub in fifartwc.exe (see mod/patches/fifartwc.patch).
// What it does, all at runtime inside the game process:
//   1. Registers two network transports, "LAN" and "Steam", in the game's own transport
//      registry, so they appear in the game's Network Protocol menu. Both reuse the game's
//      IPX transport code (game discovery via SAP, game list, packet layer); they only differ
//      in which virtual network the packets travel over.
//   2. Replaces the game's Winsock imports with a virtual IPX network (AF_IPX datagram sockets).
//      LAN: IPX packets wrapped in UDP, broadcasts as UDP broadcasts.
//
// Addresses below are for fifartwc.exe 1,616,384 bytes (FIFA RTWC 98, Watcom build).

#define WIN32_LEAN_AND_MEAN
#include <winsock2.h>
#include <windows.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <stdarg.h>
#include <string.h>

// ---------------------------------------------------------------- game addresses

#define REG_DESC        ((void **)0x006134B0)   // transport descriptors[8]
#define REG_SERVICE     ((void **)0x00613490)   // per-transport service layer table[8]
#define NET_SERVICE     ((void *)0x005701EC)    // the game's packet service table (shared, as for IPX)
#define REG_COUNT       (*(int *)0x0055D34C)
#define IPX_DESC        ((uint8_t *)0x0055D354) // IPX transport descriptor (name, GUID, functions)
#define IPX_DESC_SIZE   0x5C
#define IPX_REGISTERED  (*(int *)0x0055D3B0)
#define IPX_OPEN        0x004B3A78              // descriptor +1C
#define REGISTER_CALL   0x00437957              // "call 004B4180" (register IPX) in network menu init
#define SINGLE_INSTANCE_JNE 0x0047860A          // "jne" after CreateMutexA/GetLastError()==ERROR_ALREADY_EXISTS

// Winsock IAT slots of fifartwc.exe (WSOCK32.dll, imported by ordinal)
#define IAT_SELECT      0x0053F5DC
#define IAT_SENDTO      0x0053F5E0
#define IAT_GETSOCKNAME 0x0053F5E4
#define IAT_BIND        0x0053F5E8
#define IAT_IOCTLSOCKET 0x0053F5F0
#define IAT_SETSOCKOPT  0x0053F5F4
#define IAT_CLOSESOCKET 0x0053F5FC
#define IAT_SOCKET      0x0053F600
#define IAT_RECVFROM    0x0053F60C

// ---------------------------------------------------------------- logging

static CRITICAL_SECTION g_cs;
static FILE *g_log;

static void logf(const char *fmt, ...)
{
    if (!g_log) return;
    SYSTEMTIME t; GetLocalTime(&t);
    fprintf(g_log, "%02d:%02d:%02d.%03d ", t.wHour, t.wMinute, t.wSecond, t.wMilliseconds);
    va_list ap; va_start(ap, fmt); vfprintf(g_log, fmt, ap); va_end(ap);
    fputc('\n', g_log); fflush(g_log);
}

static const char *nodestr(const uint8_t *n)
{
    static char buf[4][20]; static int k;
    char *b = buf[k++ & 3];
    sprintf(b, "%02X%02X%02X%02X%02X%02X", n[0], n[1], n[2], n[3], n[4], n[5]);
    return b;
}

// ---------------------------------------------------------------- virtual IPX network

#pragma pack(push, 1)
typedef struct {                // Windows SOCKADDR_IPX
    short family;               // AF_IPX = 6
    uint8_t net[4];
    uint8_t node[6];
    uint16_t sock;              // network byte order
} ipxaddr_t;

typedef struct {                // header in front of every IPX packet on the wire
    uint32_t magic;
    uint8_t ver, kind;
    uint8_t src_node[6];
    uint16_t src_sock;
    uint8_t dst_node[6];
    uint16_t dst_sock;
} wirehdr_t;
#pragma pack(pop)

#define WIRE_MAGIC   0x4E383946u    // "F98N"
#define WIRE_VER     1
#define LAN_PORT     21398          // shared UDP port for broadcasts (SO_REUSEADDR)
#define MAX_PAYLOAD  1024
#define MAX_SOCKS    16
#define MAX_QUEUE    512
#define MAX_PEERS    64
#define SOCK_BASE    0x7F000000u    // virtual SOCKET handles: SOCK_BASE + index

enum { MODE_NONE, MODE_LAN, MODE_STEAM };
int g_mode = MODE_NONE;             // set by the transport's open thunk

typedef struct pkt {
    struct pkt *next;
    uint8_t src_node[6];
    uint16_t src_sock;
    int len;
    uint8_t data[];
} pkt_t;

typedef struct {
    int used, nonblock;
    uint16_t port;                  // network byte order, 0 = not bound
    pkt_t *head, *tail;
    int count;
} vsock_t;

typedef struct {
    uint8_t node[6];
    struct sockaddr_in addr;
} peer_t;

static vsock_t g_socks[MAX_SOCKS];
static peer_t g_peers[MAX_PEERS];
static int g_npeers;
static uint8_t g_node[6];
static const uint8_t BCAST[6] = { 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF };
static uint16_t g_next_dyn = 0x4000;

static SOCKET g_udp = INVALID_SOCKET;    // own unicast socket (ephemeral port)
static SOCKET g_udp_bc = INVALID_SOCKET; // shared broadcast port
static int g_lan_ready;

static vsock_t *vs_get(SOCKET s)
{
    uint32_t i = (uint32_t)s - SOCK_BASE;
    return i < MAX_SOCKS && g_socks[i].used ? &g_socks[i] : NULL;
}
// Packet trace in the log (first packets only), for debugging the protocol.
static int g_trace = 400;
static void trace(const char *dir, const uint8_t *sn, uint16_t ss, const uint8_t *dn, uint16_t ds, const uint8_t *d, int len)
{
    if (g_trace <= 0) return;
    g_trace--;
    char hex[3 * 64 + 1]; int n = len < 64 ? len : 64;
    for (int i = 0; i < n; i++) sprintf(hex + 3 * i, "%02X ", d[i]);
    hex[3 * n] = 0;
    logf("%s %s:%04X -> %s:%04X len %d: %s", dir, nodestr(sn), ntohs(ss), nodestr(dn), ntohs(ds), len, hex);
}

static void deliver(const uint8_t *src_node, uint16_t src_sock, const uint8_t *dst_node, uint16_t dst_sock,
                    const uint8_t *data, int len)
{
    if (memcmp(dst_node, g_node, 6) && memcmp(dst_node, BCAST, 6)) return;
    trace("RECV", src_node, src_sock, dst_node, dst_sock, data, len);
    for (int i = 0; i < MAX_SOCKS; i++) {
        vsock_t *v = &g_socks[i];
        if (!v->used || v->port != dst_sock) continue;
        pkt_t *p = malloc(sizeof(pkt_t) + len);
        if (!p) return;
        p->next = NULL; memcpy(p->src_node, src_node, 6); p->src_sock = src_sock; p->len = len;
        memcpy(p->data, data, len);
        if (v->count >= MAX_QUEUE) { pkt_t *old = v->head; v->head = old->next; if (!v->head) v->tail = NULL; free(old); v->count--; }
        if (v->tail) v->tail->next = p; else v->head = p;
        v->tail = p; v->count++;
        return;
    }
}

static void peer_learn(const uint8_t *node, const struct sockaddr_in *a, int unicast)
{
    for (int i = 0; i < g_npeers; i++)
        if (!memcmp(g_peers[i].node, node, 6)) {
            if (!unicast) return;   // broadcasts arrive twice (LAN IP + loopback); trust unicast only
            if (memcmp(&g_peers[i].addr, a, sizeof *a)) logf("peer %s now at %s:%d", nodestr(node), inet_ntoa(a->sin_addr), ntohs(a->sin_port));
            g_peers[i].addr = *a; return;
        }
    if (g_npeers == MAX_PEERS) return;
    memcpy(g_peers[g_npeers].node, node, 6); g_peers[g_npeers].addr = *a; g_npeers++;
    logf("new LAN peer %s at %s:%d", nodestr(node), inet_ntoa(a->sin_addr), ntohs(a->sin_port));
}

static const struct sockaddr_in *peer_find(const uint8_t *node)
{
    for (int i = 0; i < g_npeers; i++) if (!memcmp(g_peers[i].node, node, 6)) return &g_peers[i].addr;
    return NULL;
}

// ---- LAN backend

static int lan_init(void)
{
    if (g_lan_ready) return 1;
    WSADATA wd; WSAStartup(MAKEWORD(2, 2), &wd);
    u_long one = 1; BOOL yes = TRUE;

    g_udp = socket(AF_INET, SOCK_DGRAM, IPPROTO_UDP);
    struct sockaddr_in a = { 0 }; a.sin_family = AF_INET; a.sin_addr.s_addr = htonl(INADDR_ANY);
    if (g_udp == INVALID_SOCKET || bind(g_udp, (struct sockaddr *)&a, sizeof a)) { logf("LAN: unicast socket failed (%d)", WSAGetLastError()); return 0; }
    setsockopt(g_udp, SOL_SOCKET, SO_BROADCAST, (char *)&yes, sizeof yes);
    ioctlsocket(g_udp, FIONBIO, &one);

    g_udp_bc = socket(AF_INET, SOCK_DGRAM, IPPROTO_UDP);
    setsockopt(g_udp_bc, SOL_SOCKET, SO_REUSEADDR, (char *)&yes, sizeof yes);
    a.sin_port = htons(LAN_PORT);
    if (g_udp_bc == INVALID_SOCKET || bind(g_udp_bc, (struct sockaddr *)&a, sizeof a)) { logf("LAN: broadcast socket failed (%d)", WSAGetLastError()); return 0; }
    ioctlsocket(g_udp_bc, FIONBIO, &one);

    int alen = sizeof a; getsockname(g_udp, (struct sockaddr *)&a, &alen);
    logf("LAN ready: node %s, unicast port %d, broadcast port %d", nodestr(g_node), ntohs(a.sin_port), LAN_PORT);
    g_lan_ready = 1;
    return 1;
}

static void lan_send(const wirehdr_t *h, const uint8_t *data, int len)
{
    uint8_t buf[sizeof(wirehdr_t) + MAX_PAYLOAD];
    memcpy(buf, h, sizeof *h); memcpy(buf + sizeof *h, data, len);
    if (!memcmp(h->dst_node, BCAST, 6)) {
        struct sockaddr_in b = { 0 }; b.sin_family = AF_INET; b.sin_port = htons(LAN_PORT);
        b.sin_addr.s_addr = htonl(INADDR_BROADCAST);
        sendto(g_udp, (char *)buf, sizeof *h + len, 0, (struct sockaddr *)&b, sizeof b);
        b.sin_addr.s_addr = htonl(INADDR_LOOPBACK);       // other instances on this PC
        sendto(g_udp, (char *)buf, sizeof *h + len, 0, (struct sockaddr *)&b, sizeof b);
    } else {
        const struct sockaddr_in *to = peer_find(h->dst_node);
        if (to) sendto(g_udp, (char *)buf, sizeof *h + len, 0, (const struct sockaddr *)to, sizeof *to);
        else logf("LAN: no address for node %s, packet dropped", nodestr(h->dst_node));
    }
}

static void lan_poll(void)
{
    if (!g_lan_ready) return;
    SOCKET ss[2] = { g_udp, g_udp_bc };
    uint8_t buf[sizeof(wirehdr_t) + MAX_PAYLOAD];
    for (int k = 0; k < 2; k++)
        for (;;) {
            struct sockaddr_in from; int flen = sizeof from;
            int n = recvfrom(ss[k], (char *)buf, sizeof buf, 0, (struct sockaddr *)&from, &flen);
            if (n < 0) break;
            if (n < (int)sizeof(wirehdr_t)) continue;
            wirehdr_t *h = (wirehdr_t *)buf;
            if (h->magic != WIRE_MAGIC || h->ver != WIRE_VER) continue;
            if (!memcmp(h->src_node, g_node, 6)) continue;      // our own broadcast
            peer_learn(h->src_node, &from, k == 0);
            deliver(h->src_node, h->src_sock, h->dst_node, h->dst_sock, buf + sizeof *h, n - sizeof *h);
        }
}

static void net_poll(void)
{
    if (g_mode == MODE_LAN) lan_poll();
}

static int net_ready(void)
{
    if (g_mode == MODE_LAN) return lan_init();
    return 0;
}

// ---------------------------------------------------------------- Winsock replacements

static int fail(int err) { WSASetLastError(err); return SOCKET_ERROR; }

static SOCKET WSAAPI my_socket(int af, int type, int proto)
{
    EnterCriticalSection(&g_cs);
    SOCKET r = INVALID_SOCKET;
    if (af != 6 /* AF_IPX */) { logf("socket(af=%d) not supported", af); WSASetLastError(WSAEAFNOSUPPORT); }
    else if (!net_ready()) { logf("socket: no network for mode %d", g_mode); WSASetLastError(WSAENETDOWN); }
    else {
        for (int i = 0; i < MAX_SOCKS; i++)
            if (!g_socks[i].used) { memset(&g_socks[i], 0, sizeof g_socks[i]); g_socks[i].used = 1; r = SOCK_BASE + i; break; }
        if (r == INVALID_SOCKET) WSASetLastError(WSAEMFILE);
    }
    logf("socket(%d,%d,%d) = %08X  [from %p]", af, type, proto, (unsigned)r, __builtin_return_address(0));
    LeaveCriticalSection(&g_cs);
    return r;
}

static int WSAAPI my_bind(SOCKET s, const struct sockaddr *name, int namelen)
{
    EnterCriticalSection(&g_cs);
    int r = 0;
    vsock_t *v = vs_get(s);
    const ipxaddr_t *a = (const ipxaddr_t *)name;
    if (!v) r = fail(WSAENOTSOCK);
    else if (namelen < (int)sizeof(ipxaddr_t)) r = fail(WSAEFAULT);
    else {
        uint16_t port = a->sock;
        if (!port) {
            for (;;) {
                port = htons(g_next_dyn++);
                int used = 0;
                for (int i = 0; i < MAX_SOCKS; i++) if (g_socks[i].used && g_socks[i].port == port) used = 1;
                if (!used) break;
            }
        }
        for (int i = 0; i < MAX_SOCKS; i++)
            if (g_socks[i].used && &g_socks[i] != v && g_socks[i].port == port) { r = fail(WSAEADDRINUSE); break; }
        if (!r) v->port = port;
        logf("bind(%08X, socket %04X) = %d", (unsigned)s, ntohs(port), r);
    }
    LeaveCriticalSection(&g_cs);
    return r;
}

static int WSAAPI my_getsockname(SOCKET s, struct sockaddr *name, int *namelen)
{
    EnterCriticalSection(&g_cs);
    int r = 0;
    vsock_t *v = vs_get(s);
    if (!v) r = fail(WSAENOTSOCK);
    else if (*namelen < (int)sizeof(ipxaddr_t)) r = fail(WSAEFAULT);
    else {
        ipxaddr_t *a = (ipxaddr_t *)name;
        memset(a, 0, sizeof *a); a->family = 6; memcpy(a->node, g_node, 6); a->sock = v->port;
        *namelen = sizeof *a;
    }
    LeaveCriticalSection(&g_cs);
    return r;
}

static int WSAAPI my_setsockopt(SOCKET s, int level, int opt, const char *val, int len)
{
    (void)level; (void)opt; (void)val; (void)len;
    return vs_get(s) ? 0 : fail(WSAENOTSOCK);
}

static int WSAAPI my_ioctlsocket(SOCKET s, long cmd, u_long *arg)
{
    EnterCriticalSection(&g_cs);
    int r = 0;
    vsock_t *v = vs_get(s);
    if (!v) r = fail(WSAENOTSOCK);
    else if (cmd == (long)FIONBIO) v->nonblock = *arg != 0;
    else if (cmd == (long)FIONREAD) { net_poll(); *arg = v->head ? v->head->len : 0; }
    else r = fail(WSAEINVAL);
    LeaveCriticalSection(&g_cs);
    return r;
}

static int WSAAPI my_sendto(SOCKET s, const char *buf, int len, int flags, const struct sockaddr *to, int tolen)
{
    (void)flags;
    EnterCriticalSection(&g_cs);
    int r = len;
    vsock_t *v = vs_get(s);
    const ipxaddr_t *a = (const ipxaddr_t *)to;
    if (!v) r = fail(WSAENOTSOCK);
    else if (!to || tolen < (int)sizeof(ipxaddr_t)) r = fail(WSAEFAULT);
    else if (len > MAX_PAYLOAD) r = fail(WSAEMSGSIZE);
    else {
        if (!v->port) { uint16_t p = htons(g_next_dyn++); v->port = p; }   // implicit bind
        wirehdr_t h = { WIRE_MAGIC, WIRE_VER, 0, { 0 }, v->port, { 0 }, a->sock };
        memcpy(h.src_node, g_node, 6); memcpy(h.dst_node, a->node, 6);
        trace("SEND", g_node, v->port, a->node, a->sock, (const uint8_t *)buf, len);
        if (!memcmp(a->node, g_node, 6)) deliver(g_node, v->port, g_node, a->sock, (const uint8_t *)buf, len);
        else if (g_mode == MODE_LAN) lan_send(&h, (const uint8_t *)buf, len);
    }
    LeaveCriticalSection(&g_cs);
    return r;
}

static int WSAAPI my_recvfrom(SOCKET s, char *buf, int len, int flags, struct sockaddr *from, int *fromlen)
{
    (void)flags;
    for (;;) {
        EnterCriticalSection(&g_cs);
        vsock_t *v = vs_get(s);
        if (!v) { LeaveCriticalSection(&g_cs); return fail(WSAENOTSOCK); }
        net_poll();
        pkt_t *p = v->head;
        if (p) {
            v->head = p->next; if (!v->head) v->tail = NULL; v->count--;
            int n = p->len < len ? p->len : len;
            memcpy(buf, p->data, n);
            if (from && fromlen && *fromlen >= (int)sizeof(ipxaddr_t)) {
                ipxaddr_t *a = (ipxaddr_t *)from;
                memset(a, 0, sizeof *a); a->family = 6; memcpy(a->node, p->src_node, 6); a->sock = p->src_sock;
                *fromlen = sizeof *a;
            }
            free(p);
            LeaveCriticalSection(&g_cs);
            return n;
        }
        int nb = v->nonblock;
        LeaveCriticalSection(&g_cs);
        if (nb) return fail(WSAEWOULDBLOCK);
        Sleep(2);
    }
}

static int WSAAPI my_select(int nfds, fd_set *rd, fd_set *wr, fd_set *ex, const struct timeval *tv)
{
    (void)nfds;
    DWORD start = GetTickCount();
    DWORD limit = tv ? (DWORD)(tv->tv_sec * 1000 + tv->tv_usec / 1000) : INFINITE;
    fd_set want = { 0 };
    if (rd) want = *rd;
    for (;;) {
        EnterCriticalSection(&g_cs);
        net_poll();
        int ready = 0, closed = 0;
        fd_set got = { 0 };
        for (u_int i = 0; i < want.fd_count; i++) {
            vsock_t *v = vs_get(want.fd_array[i]);
            if (!v) closed = 1;
            else if (v->head) got.fd_array[got.fd_count++] = want.fd_array[i];
        }
        LeaveCriticalSection(&g_cs);
        if (closed) return fail(WSAENOTSOCK);
        ready = got.fd_count + (wr ? wr->fd_count : 0);
        if (ready || (limit != INFINITE && GetTickCount() - start >= limit)) {
            if (rd) *rd = got;
            if (ex) ex->fd_count = 0;
            return ready;
        }
        Sleep(2);
    }
}

static int WSAAPI my_closesocket(SOCKET s)
{
    EnterCriticalSection(&g_cs);
    int r = 0;
    vsock_t *v = vs_get(s);
    if (!v) r = fail(WSAENOTSOCK);
    else {
        while (v->head) { pkt_t *p = v->head; v->head = p->next; free(p); }
        logf("closesocket(%08X, socket %04X)  [from %p]", (unsigned)s, ntohs(v->port), __builtin_return_address(0));
        memset(v, 0, sizeof *v);
    }
    LeaveCriticalSection(&g_cs);
    return r;
}

// ---------------------------------------------------------------- transports in the game menu

static uint8_t g_desc_lan[IPX_DESC_SIZE];
static const uint8_t GUID_LAN[16]   = { 0x46,0x39,0x38,0x4C,0x41,0x4E,0x00,0x01, 0x8A,0x1B,0x5E,0x00,0x46,0x49,0x46,0x41 };

// Game code calls these with Watcom register arguments; they only set the mode and jump on.
__attribute__((naked)) static void open_lan(void)
{
    __asm__("movl $1, _g_mode\n\t"
            "pushl $0x004B3A78\n\t"
            "ret");
}

static void add_transport(uint8_t *desc, const char *name, const uint8_t *guid, void (*open)(void))
{
    memcpy(desc, IPX_DESC, IPX_DESC_SIZE);
    *(const char **)desc = name;
    memcpy(desc + 4, guid, 16);
    *(void **)(desc + 0x1C) = (void *)open;
    int n = REG_COUNT;
    if (n >= 8) return;
    REG_DESC[n] = desc;
    REG_SERVICE[n] = NET_SERVICE;
    REG_COUNT = n + 1;
    logf("transport %d: %s", n, name);
}

// Replaces "call 004B4180" (register IPX). Called once per network menu init.
void register_transports(void)
{
    EnterCriticalSection(&g_cs);
    if (!IPX_REGISTERED) {
        add_transport(g_desc_lan, "LAN", GUID_LAN, open_lan);
        IPX_REGISTERED = 1;
    }
    LeaveCriticalSection(&g_cs);
}

__attribute__((naked)) static void register_thunk(void)
{
    __asm__("pushal\n\t"
            "call _register_transports\n\t"
            "popal\n\t"
            "movl $1, %eax\n\t"
            "ret");
}

// ---------------------------------------------------------------- install

static int patch_bytes(uintptr_t addr, const void *bytes, size_t n)
{
    DWORD old;
    if (!VirtualProtect((void *)addr, n, PAGE_EXECUTE_READWRITE, &old)) return 0;
    memcpy((void *)addr, bytes, n);
    VirtualProtect((void *)addr, n, old, &old);
    FlushInstructionCache(GetCurrentProcess(), (void *)addr, n);
    return 1;
}

static void patch_iat(uintptr_t slot, void *fn) { patch_bytes(slot, &fn, 4); }

static void install(void)
{
    static const uint8_t expect[5] = { 0xE8, 0x24, 0xC8, 0x07, 0x00 };
    if (memcmp((void *)REGISTER_CALL, expect, 5)) { logf("unknown fifartwc.exe version, network mod disabled"); return; }

    uint8_t call[5] = { 0xE8 };
    int32_t rel = (int32_t)((uintptr_t)register_thunk - (REGISTER_CALL + 5));
    memcpy(call + 1, &rel, 4);
    patch_bytes(REGISTER_CALL, call, 5);

    patch_iat(IAT_SOCKET, (void *)my_socket);
    patch_iat(IAT_BIND, (void *)my_bind);
    patch_iat(IAT_GETSOCKNAME, (void *)my_getsockname);
    patch_iat(IAT_SETSOCKOPT, (void *)my_setsockopt);
    patch_iat(IAT_IOCTLSOCKET, (void *)my_ioctlsocket);
    patch_iat(IAT_SENDTO, (void *)my_sendto);
    patch_iat(IAT_RECVFROM, (void *)my_recvfrom);
    patch_iat(IAT_SELECT, (void *)my_select);
    patch_iat(IAT_CLOSESOCKET, (void *)my_closesocket);

    // Test aid: FIFA98_MULTI=1 allows a second game instance on this PC (LAN tests).
    // The game creates a mutex and quits if it already exists ("cmp eax,0B7h; jne" -> "jmp").
    char multi[4];
    if (GetEnvironmentVariableA("FIFA98_MULTI", multi, sizeof multi) && multi[0] == '1') {
        static const uint8_t jne[2] = { 0x75, 0x36 }, jmp[2] = { 0xEB, 0x36 };
        if (!memcmp((void *)SINGLE_INSTANCE_JNE, jne, 2)) { patch_bytes(SINGLE_INSTANCE_JNE, jmp, 2); logf("multiple instances allowed"); }
    }
    logf("installed");
}

// Logs access violations (EIP, registers, stack) to fifa98net.log; does not handle them.
static LONG CALLBACK crash_logger(PEXCEPTION_POINTERS ep)
{
    static int n;
    DWORD code = ep->ExceptionRecord->ExceptionCode;
    if (code != EXCEPTION_ACCESS_VIOLATION && code != EXCEPTION_ILLEGAL_INSTRUCTION && code != EXCEPTION_INT_DIVIDE_BY_ZERO) return EXCEPTION_CONTINUE_SEARCH;
    if (n++ >= 3) return EXCEPTION_CONTINUE_SEARCH;
    CONTEXT *c = ep->ContextRecord;
    logf("EXCEPTION %08lX at EIP=%08lX (access %lu addr %08lX)", code, c->Eip,
         ep->ExceptionRecord->NumberParameters > 0 ? (unsigned long)ep->ExceptionRecord->ExceptionInformation[0] : 0,
         ep->ExceptionRecord->NumberParameters > 1 ? (unsigned long)ep->ExceptionRecord->ExceptionInformation[1] : 0);
    logf("  EAX=%08lX EBX=%08lX ECX=%08lX EDX=%08lX ESI=%08lX EDI=%08lX EBP=%08lX ESP=%08lX",
         c->Eax, c->Ebx, c->Ecx, c->Edx, c->Esi, c->Edi, c->Ebp, c->Esp);
    uint32_t *sp = (uint32_t *)c->Esp;
    for (int i = 0; i < 32; i += 8)
        if (!IsBadReadPtr(sp + i, 32))
            logf("  [ESP+%02X] %08X %08X %08X %08X %08X %08X %08X %08X", i * 4, sp[i], sp[i+1], sp[i+2], sp[i+3], sp[i+4], sp[i+5], sp[i+6], sp[i+7]);
    return EXCEPTION_CONTINUE_SEARCH;
}

BOOL WINAPI DllMain(HINSTANCE inst, DWORD reason, LPVOID reserved)
{
    (void)inst; (void)reserved;
    if (reason == DLL_PROCESS_ATTACH) {
        InitializeCriticalSection(&g_cs);
        // first instance logs to fifa98net.log, a second (test) instance to fifa98net-2.log
        HANDLE mx = CreateMutexA(NULL, FALSE, "fifa98net-log");
        g_log = fopen(GetLastError() == ERROR_ALREADY_EXISTS ? "fifa98net-2.log" : "fifa98net.log", "w");
        (void)mx;
        logf("fifa98net loaded");
        AddVectoredExceptionHandler(1, crash_logger);
        // random node id for this game instance (never the broadcast address)
        LARGE_INTEGER t; QueryPerformanceCounter(&t);
        uint32_t seed = (uint32_t)t.QuadPart ^ GetCurrentProcessId() * 2654435761u ^ GetTickCount();
        for (int i = 0; i < 6; i++) { seed = seed * 1103515245u + 12345u; g_node[i] = (uint8_t)(seed >> 16); }
        g_node[0] = (g_node[0] & 0xFE) | 0x02;   // locally administered, never all-FF
        install();
    }
    return TRUE;
}
