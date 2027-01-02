// fifa98net.dll - LAN and Steam multiplayer for FIFA: Road to World Cup 98.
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
#include <shlwapi.h>
#include <shlobj.h>
#include <stdint.h>
#include <stdbool.h>
#include <stddef.h>
#include <stdio.h>
#include <stdlib.h>
#include <stdarg.h>
#include <string.h>
#include <ctype.h>
#include <mmsystem.h>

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
#define NET_GAME            (*(volatile int *)0x005C4848)   // a network session is running
#define NET_MASTER          (*(volatile int *)0x005C4840)   // index of the master (host) PC
#define NET_SELF_PTR        (*(volatile uint8_t **)0x005C4998) // [+6C] = index of this PC
#define CURSOR_OWNER        (*(volatile int *)0x005E0320)   // PC whose input drives the menu cursor
static int local_machine(void) { return NET_SELF_PTR ? *(volatile int *)(NET_SELF_PTR + 0x6C) : 0; }
#define CUR_SCREEN        (*(volatile uint8_t **)0x005C6308)   // current menu screen, name at +4
#define MOUSE_X           (*(volatile int *)0x00600394)        // this PC's own mouse
#define MOUSE_Y           (*(volatile int *)0x00600390)
#define MOUSE_BUTTONS     (*(volatile int *)0x0060039C)
#define LOBBY_DISCONNECT  0x00456150                           // eax = screen: close session, back to the browser
int cursor_hidden(void);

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
int g_public = 1;                   // host a public Steam lobby (else friends only); set by the open thunk
static int g_private;                // -who private: invite-only Steam lobby, not in any list, no "Join game"
static char g_match_type[32] = "Friendly";   // match type the host chose (Steam lobby data "mode")
#define STR2(x) #x
#define STR(x) STR2(x)
#ifdef FIFA98_VERSION_RAW
#define FIFA98_VERSION STR(FIFA98_VERSION_RAW)   // mod/VERSION (build.ps1)
#else
#define FIFA98_VERSION "0.0.0"
#endif
#define LOBBY_GAME "fifa98-online"          // Steam lobby key "game" of our lobbies
static int open_count(void);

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

static void net_send(const uint8_t *dst_node, uint16_t dst_sock, uint16_t src_sock, const uint8_t *data, int len);
static void steam_host(int on);

// SAP agent. The host's SAP thread answers "find games" queries, but the game runs on one CPU core
// and that thread often gets its turn only after ~1 s, longer than a joining player waits. So we
// remember the host's own SAP advertisement and answer queries for it right away, like an IPX router.
#define SAP_SOCK_N  htons(0x452)
static uint8_t g_sap_ad[MAX_PAYLOAD];
static int g_sap_len;

static void sap_note_send(uint16_t src_sock, const uint8_t *data, int len)
{
    if (src_sock != SAP_SOCK_N || len < 4 || len > MAX_PAYLOAD || data[0] != 0 || data[1] != 2) return;
    if (len != g_sap_len || memcmp(g_sap_ad, data, len)) logf("SAP agent: advertising (%d bytes)", len);
    memcpy(g_sap_ad, data, len); g_sap_len = len;
}

static void sap_answer(const uint8_t *src_node, uint16_t src_sock, uint16_t dst_sock, const uint8_t *data, int len)
{
    if (dst_sock != SAP_SOCK_N || !g_sap_len || len < 4 || data[0] != 0 || data[1] != 1) return;
    if (memcmp(data + 2, g_sap_ad + 2, 2)) return;           // other service type
    net_send(src_node, src_sock, SAP_SOCK_N, g_sap_ad, g_sap_len);
}

// ---- two players per game
// A game is for two PCs. Once somebody joined, the host no longer answers "find games" (LAN or Steam),
// so the game disappears from every list; a join request ('add') of any other PC is ignored (that
// player gets the game's "Error establishing connection"). When the joiner leaves it is open again.
#define MAX_PLAYERS 2
static int g_hosting;                       // this PC hosts (its SAP socket is open)
static uint8_t g_member[6]; static int g_has_member;
static int net_players(void);

// ---- -host / -join from the command line (FIFA98.exe sets FIFA98_HOST / FIFA98_JOIN, see auto_frame)
enum { AUTO_OFF, AUTO_HOST, AUTO_JOIN };
static struct {
    int kind, stage, tries;
    int lan_only;                   // direct LAN host: no Steam for this process
    int steam;                      // join: target is a Steam host (else LAN)
    int friends_only;               // host: friends-only Steam lobby
    uint32_t ip;                    // join lan: the host's IPv4 address (network order)
    uint64_t sid, lobby;            // join steam: host account / lobby (host looked up from the lobby data)
    int filter;                     // join: only the target's game is listed
    int found; DWORD found_at;      // join: the target answered "find games"
    DWORD at, deadline;
} g_auto;
static int auto_is_target(const uint8_t *node);

// 1 = drop this packet: while joining from the command line, only the target's game is listed
static int auto_gate(const uint8_t *src, const uint8_t *d, int len)
{
    if (!g_auto.filter || len < 2 || d[0] != 0 || d[1] != 2) return 0;      // SAP answers/adverts only
    if (!auto_is_target(src)) return 1;
    if (!g_auto.found) { g_auto.found = 1; g_auto.found_at = GetTickCount(); logf("auto: the game of %s answered", nodestr(src)); }
    return 0;
}

// 1 = drop this packet (host side only)
static int host_gate(const uint8_t *src, uint16_t dst_sock, const uint8_t *d, int len)
{
    if (!g_hosting) return 0;
    int players = net_players();
    int join = len >= 4 && d[0] == 0xEA && !memcmp(d + 1, "add", 3);
    if (players < MAX_PLAYERS) {
        if (players <= 1 && !join) g_has_member = 0;               // nobody (left) in the game
        if (join && !g_has_member) { memcpy(g_member, src, 6); g_has_member = 1; }
        return 0;
    }
    if (dst_sock == SAP_SOCK_N && len >= 2 && d[0] == 0 && d[1] == 1) return 1;   // full: invisible
    if (join && (!g_has_member || memcmp(g_member, src, 6))) { logf("game full: join of %s refused", nodestr(src)); return 1; }
    return 0;
}

static void deliver(const uint8_t *src_node, uint16_t src_sock, const uint8_t *dst_node, uint16_t dst_sock,
                    const uint8_t *data, int len)
{
    if (memcmp(dst_node, g_node, 6) && memcmp(dst_node, BCAST, 6)) return;
    trace("RECV", src_node, src_sock, dst_node, dst_sock, data, len);
    if (memcmp(src_node, g_node, 6) && host_gate(src_node, dst_sock, data, len)) return;
    if (memcmp(src_node, g_node, 6) && auto_gate(src_node, data, len)) return;
    sap_answer(src_node, src_sock, dst_sock, data, len);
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
        if (g_auto.kind == AUTO_JOIN && !g_auto.steam && g_auto.ip) {   // -join lan:<ip>: also a host outside our subnet
            b.sin_addr.s_addr = g_auto.ip;
            sendto(g_udp, (char *)buf, sizeof *h + len, 0, (struct sockaddr *)&b, sizeof b);
        }
    } else {
        const struct sockaddr_in *to = peer_find(h->dst_node);
        if (to) sendto(g_udp, (char *)buf, sizeof *h + len, 0, (const struct sockaddr *)to, sizeof *to);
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

static void game_path(char *out, size_t n, const char *rel);

// ---- Steam backend
// steam_api.dll (32-bit flat API) is loaded at runtime; without it, or without a running Steam client,
// the game simply plays on LAN. IPX packets travel as ISteamNetworkingMessages (Steam relay, no port
// forwarding). Hosting creates a friends-only lobby + rich presence; a "find games" broadcast goes to
// every friend that is in a lobby of this app, to invited friends and to known Steam peers.
// AppID: 480 (Spacewar, Valve's test app) unless steam_appid.txt / SteamAppId say otherwise.

#define SAPI __cdecl
#define STEAM_APPID_DEFAULT "480"

typedef struct { int32_t user; int32_t id; uint8_t *param; int32_t size; } CallbackMsg;
typedef struct { int32_t type; int32_t size; union { uint64_t steamid; uint8_t buf[128]; } u; } NetIdentity;
typedef struct {                        // SteamNetworkingMessage_t (only the first fields are used)
    void *data; int32_t size; uint32_t conn; NetIdentity peer;
} NetMessage;
typedef struct { uint64_t game; uint32_t ip; uint16_t port, qport; uint64_t lobby; } FriendGameInfo;
_Static_assert(sizeof(NetIdentity) == 136, "SteamNetworkingIdentity size");
_Static_assert(offsetof(NetMessage, peer) == 16, "SteamNetworkingMessage_t layout");
_Static_assert(offsetof(FriendGameInfo, lobby) == 16, "FriendGameInfo_t layout");

enum { CB_RICH_JOIN = 337, CB_LOBBY_JOIN = 333, CB_LOBBY_MATCH_LIST = 510, CB_LOBBY_CREATED = 513, CB_CALL_DONE = 703,
       CB_MSG_SESSION_REQUEST = 1251, CB_MSG_SESSION_FAILED = 1252 };
#define ID_STEAMID 16                    // k_ESteamNetworkingIdentityType_SteamID
#define SEND_FLAGS (1 | 32)              // unreliable, no Nagle, auto-restart broken session

static struct {
    HMODULE dll; int ready; int32_t pipe; uint64_t me; uint32_t appid;
    void *user, *friends, *mm, *nm, *utils;
    uint64_t lobby, lobby_call, list_call; int hosting;
    uint64_t targets[32]; int ntargets;  // Steam IDs that receive broadcasts
    struct { uint8_t node[6]; uint64_t sid; } peers[MAX_PEERS]; int npeers;
    DWORD last_frame, last_friends, last_list;
    int (SAPI *InitFlat)(char *);
    int32_t (SAPI *GetHSteamPipe)(void);
    void (SAPI *MDInit)(void);
    void (SAPI *MDRunFrame)(int32_t);
    bool (SAPI *MDNext)(int32_t, CallbackMsg *);
    void (SAPI *MDFree)(int32_t);
    bool (SAPI *MDCallResult)(int32_t, uint64_t, void *, int, int, bool *);
    void *(SAPI *User)(void);
    uint64_t (SAPI *GetSteamID)(void *);
    void *(SAPI *Friends)(void);
    const char *(SAPI *PersonaName)(void *);
    int (SAPI *FriendCount)(void *, int);
    uint64_t (SAPI *FriendByIndex)(void *, int, int);
    bool (SAPI *FriendGamePlayed)(void *, uint64_t, FriendGameInfo *);
    const char *(SAPI *FriendName)(void *, uint64_t);
    bool (SAPI *SetRichPresence)(void *, const char *, const char *);
    void (SAPI *ClearRichPresence)(void *);
    void *(SAPI *MM)(void);
    uint64_t (SAPI *CreateLobby)(void *, int, int);
    void (SAPI *LeaveLobby)(void *, uint64_t);
    bool (SAPI *SetLobbyData)(void *, uint64_t, const char *, const char *);
    void (SAPI *AddStringFilter)(void *, const char *, const char *, int);
    void (SAPI *AddDistanceFilter)(void *, int);
    uint64_t (SAPI *RequestLobbyList)(void *);
    uint64_t (SAPI *GetLobbyByIndex)(void *, int);
    const char *(SAPI *GetLobbyData)(void *, uint64_t, const char *);
    int (SAPI *NumLobbyMembers)(void *, uint64_t);
    int (SAPI *LobbyMemberLimit)(void *, uint64_t);
    bool (SAPI *SetLobbyJoinable)(void *, uint64_t, bool);
    bool (SAPI *RequestLobbyData)(void *, uint64_t);
    void *(SAPI *NM)(void);
    int (SAPI *SendMessageToUser)(void *, const NetIdentity *, const void *, uint32_t, int, int);
    int (SAPI *ReceiveMessages)(void *, int, NetMessage **, int);
    bool (SAPI *AcceptSession)(void *, const NetIdentity *);
    void (SAPI *Release)(NetMessage *);
    void *(SAPI *Utils)(void);
    uint32_t (SAPI *GetAppID)(void *);
    void *(SAPI *NU)(void);
    void (SAPI *InitRelay)(void *);
    void (SAPI *InviteDialog)(void *, uint64_t);
    bool (SAPI *OverlayEnabled)(void *);
} st;

static NetIdentity steam_identity(uint64_t sid)
{
    NetIdentity id; memset(&id, 0, sizeof id); id.type = ID_STEAMID; id.size = 8; id.u.steamid = sid; return id;
}

static void steam_add_target(uint64_t sid, const char *why)
{
    if (!sid || sid == st.me) return;
    for (int i = 0; i < st.ntargets; i++) if (st.targets[i] == sid) return;
    if (st.ntargets == 32) return;
    st.targets[st.ntargets++] = sid;
    logf("Steam: %s %s", why, st.FriendName ? st.FriendName(st.friends, sid) : "?");
}

static int steam_init(void)
{
    char dir[MAX_PATH]; game_path(dir, sizeof dir, "steam_api.dll");
    st.dll = LoadLibraryA(dir);
    if (!st.dll) { logf("Steam: no steam_api.dll, LAN only"); return 0; }
#define SF(field, name) if (!(*(FARPROC *)&st.field = GetProcAddress(st.dll, name))) { logf("Steam: %s missing", name); return 0; }
    SF(InitFlat, "SteamAPI_InitFlat") SF(GetHSteamPipe, "SteamAPI_GetHSteamPipe")
    SF(MDInit, "SteamAPI_ManualDispatch_Init") SF(MDRunFrame, "SteamAPI_ManualDispatch_RunFrame")
    SF(MDNext, "SteamAPI_ManualDispatch_GetNextCallback") SF(MDFree, "SteamAPI_ManualDispatch_FreeLastCallback")
    SF(MDCallResult, "SteamAPI_ManualDispatch_GetAPICallResult")
    SF(User, "SteamAPI_SteamUser_v023") SF(GetSteamID, "SteamAPI_ISteamUser_GetSteamID")
    SF(Friends, "SteamAPI_SteamFriends_v017") SF(PersonaName, "SteamAPI_ISteamFriends_GetPersonaName")
    SF(FriendCount, "SteamAPI_ISteamFriends_GetFriendCount") SF(FriendByIndex, "SteamAPI_ISteamFriends_GetFriendByIndex")
    SF(FriendGamePlayed, "SteamAPI_ISteamFriends_GetFriendGamePlayed") SF(FriendName, "SteamAPI_ISteamFriends_GetFriendPersonaName")
    SF(SetRichPresence, "SteamAPI_ISteamFriends_SetRichPresence") SF(ClearRichPresence, "SteamAPI_ISteamFriends_ClearRichPresence")
    SF(MM, "SteamAPI_SteamMatchmaking_v009") SF(CreateLobby, "SteamAPI_ISteamMatchmaking_CreateLobby")
    SF(LeaveLobby, "SteamAPI_ISteamMatchmaking_LeaveLobby") SF(SetLobbyData, "SteamAPI_ISteamMatchmaking_SetLobbyData")
    SF(AddStringFilter, "SteamAPI_ISteamMatchmaking_AddRequestLobbyListStringFilter")
    SF(AddDistanceFilter, "SteamAPI_ISteamMatchmaking_AddRequestLobbyListDistanceFilter")
    SF(RequestLobbyList, "SteamAPI_ISteamMatchmaking_RequestLobbyList")
    SF(GetLobbyByIndex, "SteamAPI_ISteamMatchmaking_GetLobbyByIndex") SF(GetLobbyData, "SteamAPI_ISteamMatchmaking_GetLobbyData")
    SF(NumLobbyMembers, "SteamAPI_ISteamMatchmaking_GetNumLobbyMembers") SF(LobbyMemberLimit, "SteamAPI_ISteamMatchmaking_GetLobbyMemberLimit")
    SF(SetLobbyJoinable, "SteamAPI_ISteamMatchmaking_SetLobbyJoinable")
    SF(RequestLobbyData, "SteamAPI_ISteamMatchmaking_RequestLobbyData")
    SF(NM, "SteamAPI_SteamNetworkingMessages_SteamAPI_v002")
    SF(SendMessageToUser, "SteamAPI_ISteamNetworkingMessages_SendMessageToUser")
    SF(ReceiveMessages, "SteamAPI_ISteamNetworkingMessages_ReceiveMessagesOnChannel")
    SF(AcceptSession, "SteamAPI_ISteamNetworkingMessages_AcceptSessionWithUser")
    SF(Release, "SteamAPI_SteamNetworkingMessage_t_Release")
    SF(Utils, "SteamAPI_SteamUtils_v010") SF(GetAppID, "SteamAPI_ISteamUtils_GetAppID")
    SF(NU, "SteamAPI_SteamNetworkingUtils_SteamAPI_v004") SF(InitRelay, "SteamAPI_ISteamNetworkingUtils_InitRelayNetworkAccess")
    SF(InviteDialog, "SteamAPI_ISteamFriends_ActivateGameOverlayInviteDialog") SF(OverlayEnabled, "SteamAPI_ISteamUtils_IsOverlayEnabled")
#undef SF
    char appid[16]; char txt[MAX_PATH]; game_path(txt, sizeof txt, "steam_appid.txt");
    if (!GetEnvironmentVariableA("SteamAppId", appid, sizeof appid) && GetFileAttributesA(txt) == INVALID_FILE_ATTRIBUTES)
        SetEnvironmentVariableA("SteamAppId", STEAM_APPID_DEFAULT);
    char err[1024] = "";
    int r = st.InitFlat(err);
    if (r != 0) { logf("Steam: not available (%d: %s), LAN only", r, err); return 0; }
    st.MDInit();
    st.pipe = st.GetHSteamPipe();
    st.user = st.User(); st.friends = st.Friends(); st.mm = st.MM(); st.nm = st.NM(); st.utils = st.Utils();
    st.me = st.GetSteamID(st.user); st.appid = st.GetAppID(st.utils);
    st.InitRelay(st.NU());
    st.ready = 1;
    logf("Steam ready: %s, app %u", st.PersonaName(st.friends), st.appid);
    return 1;
}

// friends that are in a lobby of this app may be hosting: they receive our "find games" broadcasts
static void steam_scan_friends(void)
{
    int n = st.FriendCount(st.friends, 4 /* immediate */);
    for (int i = 0; i < n; i++) {
        uint64_t f = st.FriendByIndex(st.friends, i, 4);
        FriendGameInfo gi;
        if (st.FriendGamePlayed(st.friends, f, &gi) && (uint32_t)(gi.game & 0xFFFFFF) == st.appid && gi.lobby)
            steam_add_target(f, "friend hosting:");
    }
}

static void steam_learn(const uint8_t *node, uint64_t sid)
{
    for (int i = 0; i < st.npeers; i++) if (!memcmp(st.peers[i].node, node, 6)) { st.peers[i].sid = sid; return; }
    if (st.npeers == MAX_PEERS) return;
    memcpy(st.peers[st.npeers].node, node, 6); st.peers[st.npeers].sid = sid; st.npeers++;
    logf("new Steam peer %s = %s", nodestr(node), st.FriendName(st.friends, sid));
    steam_add_target(sid, "peer");
}

static uint64_t steam_find(const uint8_t *node)
{
    for (int i = 0; i < st.npeers; i++) if (!memcmp(st.peers[i].node, node, 6)) return st.peers[i].sid;
    return 0;
}

static void steam_send_to(uint64_t sid, const uint8_t *buf, int len)
{
    NetIdentity id = steam_identity(sid);
    st.SendMessageToUser(st.nm, &id, buf, len, SEND_FLAGS, 0);
}

static void steam_send(const wirehdr_t *h, const uint8_t *data, int len)
{
    uint8_t buf[sizeof(wirehdr_t) + MAX_PAYLOAD];
    memcpy(buf, h, sizeof *h); memcpy(buf + sizeof *h, data, len);
    if (!memcmp(h->dst_node, BCAST, 6)) {
        for (int i = 0; i < st.ntargets; i++) steam_send_to(st.targets[i], buf, sizeof *h + len);
    } else {
        uint64_t sid = steam_find(h->dst_node);
        if (sid) steam_send_to(sid, buf, sizeof *h + len);
    }
}

static void steam_host(int on)
{
    if (!st.ready || on == st.hosting) return;
    st.hosting = on;
    if (on) {
        int type = g_private ? 0 /* private: invite only */ : g_public ? 2 /* public */ : 1 /* friends only */;
        st.lobby_call = st.CreateLobby(st.mm, type, MAX_PLAYERS);
        st.SetRichPresence(st.friends, "status", "Hosting a FIFA 98 game");
        logf("Steam: hosting, creating %s lobby", type == 0 ? "an invite-only" : type == 2 ? "a public" : "a friends-only");
    } else {
        if (st.lobby) { st.LeaveLobby(st.mm, st.lobby); st.lobby = 0; }
        st.ClearRichPresence(st.friends);
        logf("Steam: stopped hosting");
    }
}

static void steam_callbacks(void)
{
    st.MDRunFrame(st.pipe);
    CallbackMsg cb;
    while (st.MDNext(st.pipe, &cb)) {
        if (cb.id == CB_CALL_DONE) {
            uint64_t call; memcpy(&call, cb.param, 8);
            if (call == st.lobby_call) {
                uint8_t res[16]; bool failed = true;
                if (st.MDCallResult(st.pipe, call, res, sizeof res, CB_LOBBY_CREATED, &failed) && !failed && *(int32_t *)res == 1) {
                    memcpy(&st.lobby, res + 8, 8);
                    // what a public game list filters on and needs to reach the host
                    char sid[24]; snprintf(sid, sizeof sid, "%llu", (unsigned long long)st.me);
                    st.SetLobbyData(st.mm, st.lobby, "game", LOBBY_GAME);
                    st.SetLobbyData(st.mm, st.lobby, "ver", FIFA98_VERSION);
                    st.SetLobbyData(st.mm, st.lobby, "host", sid);
                    st.SetLobbyData(st.mm, st.lobby, "name", (const char *)0x005E8F38);   // player name
                    st.SetLobbyData(st.mm, st.lobby, "mode", g_match_type);
                    char conn[64]; snprintf(conn, sizeof conn, "+connect_lobby %llu", (unsigned long long)st.lobby);
                    if (!g_private) st.SetRichPresence(st.friends, "connect", conn);   // "Join game" in the friends list
                    logf("Steam: lobby %llu ready (%s)", (unsigned long long)st.lobby, g_private ? "invite only: Invite Friend in the lobby" : g_public ? "public: everyone can find it" : "friends only");
                    if (!st.hosting) { st.LeaveLobby(st.mm, st.lobby); st.lobby = 0; }
                } else logf("Steam: creating the lobby failed");
            } else if (call == st.list_call) {           // public games: their hosts get our "find games"
                uint32_t count = 0; bool failed = true;
                st.list_call = 0;
                static int last_count = -1;
                if (st.MDCallResult(st.pipe, call, &count, sizeof count, CB_LOBBY_MATCH_LIST, &failed) && !failed && (int)count != last_count)
                    logf("Steam: %u public game(s) of this version", (unsigned)(last_count = (int)count));
                if (!failed)
                    for (uint32_t i = 0; i < count; i++) {
                        uint64_t lobby = st.GetLobbyByIndex(st.mm, i);
                        const char *host = st.GetLobbyData(st.mm, lobby, "host");
                        if (host && *host) steam_add_target(strtoull(host, NULL, 10), "public game of");
                        static uint64_t shown[32]; int k = 0;
                        while (k < 32 && shown[k] && shown[k] != lobby) k++;
                        if (k < 32 && !shown[k]) {             // log every public game once, with its details
                            shown[k] = lobby;
                            logf("Steam public game: %s | %s | version %s | %d/%d players | host %s%s",
                                 st.GetLobbyData(st.mm, lobby, "name"), st.GetLobbyData(st.mm, lobby, "mode"), st.GetLobbyData(st.mm, lobby, "ver"),
                                 st.NumLobbyMembers(st.mm, lobby), st.LobbyMemberLimit(st.mm, lobby), host, strtoull(host, NULL, 10) == st.me ? " (that is me)" : "");
                        }
                    }
            }
        } else if (cb.id == CB_MSG_SESSION_REQUEST) {
            NetIdentity *id = (NetIdentity *)cb.param;
            st.AcceptSession(st.nm, id);
        } else if (cb.id == CB_MSG_SESSION_FAILED) {
            logf("Steam: connection to a player failed");
        } else if (cb.id == CB_LOBBY_JOIN) {           // accepted an invite in the Steam overlay
            uint64_t friend_; memcpy(&friend_, cb.param + 8, 8);
            steam_add_target(friend_, "invite from");
        } else if (cb.id == CB_RICH_JOIN) {            // "Join game" in the Steam friends list
            uint64_t friend_; memcpy(&friend_, cb.param, 8);
            steam_add_target(friend_, "join request for");
        }
        st.MDFree(st.pipe);
    }
}

static void steam_poll(void)
{
    if (!st.ready) return;
    DWORD now = GetTickCount();
    if (now - st.last_frame >= 10) { st.last_frame = now; steam_callbacks(); }
    if (now - st.last_friends >= 2000) { st.last_friends = now; steam_scan_friends(); }
    if (st.lobby) {                         // players in the lobby data; a full game leaves the public list
        static int shown = -1; static uint64_t for_lobby;
        if (for_lobby != st.lobby) { for_lobby = st.lobby; shown = -1; }
        int n = net_players() < 1 ? 1 : net_players();
        if (n != shown) {
            shown = n;
            char v[8]; snprintf(v, sizeof v, "%d/%d", n, MAX_PLAYERS);
            st.SetLobbyData(st.mm, st.lobby, "players", v);
            st.SetLobbyJoinable(st.mm, st.lobby, n < MAX_PLAYERS);
            logf("Steam: lobby %s%s", v, n >= MAX_PLAYERS ? " (full, not listed)" : "");
        }
    }
    // -join steam:<lobby id>: the host's account is in the lobby data ("host")
    if (g_auto.kind == AUTO_JOIN && g_auto.steam && g_auto.lobby && !g_auto.sid) {
        static DWORD asked;
        if (!asked || now - asked >= 3000) { asked = now; st.RequestLobbyData(st.mm, g_auto.lobby); }
        const char *host = st.GetLobbyData(st.mm, g_auto.lobby, "host");
        if (host && *host) {
            g_auto.sid = strtoull(host, NULL, 10);
            logf("auto: lobby %llu belongs to %s", (unsigned long long)g_auto.lobby, st.FriendName(st.friends, g_auto.sid));
            steam_add_target(g_auto.sid, "join target:");
        }
    }
    // looking for games (network open, not hosting): ask Steam for public games of this mod version
    if (!st.hosting && !st.list_call && open_count() && now - st.last_list >= 5000) {
        st.last_list = now;
        st.AddStringFilter(st.mm, "game", LOBBY_GAME, 0 /* equal */);
        st.AddStringFilter(st.mm, "ver", FIFA98_VERSION, 0);
        st.AddDistanceFilter(st.mm, 3 /* worldwide */);
        st.list_call = st.RequestLobbyList(st.mm);
    }
    NetMessage *msgs[32];
    int n = st.ReceiveMessages(st.nm, 0, msgs, 32);
    for (int i = 0; i < n; i++) {
        NetMessage *m = msgs[i];
        if (m->size >= (int)sizeof(wirehdr_t) && m->peer.type == ID_STEAMID) {
            const wirehdr_t *h = (const wirehdr_t *)m->data;
            if (h->magic == WIRE_MAGIC && h->ver == WIRE_VER && memcmp(h->src_node, g_node, 6)) {
                steam_learn(h->src_node, m->peer.u.steamid);
                deliver(h->src_node, h->src_sock, h->dst_node, h->dst_sock, (const uint8_t *)m->data + sizeof *h, m->size - sizeof *h);
            }
        }
        st.Release(m);
    }
}

// Sends one IPX packet from this node: broadcasts go to the LAN and to Steam targets,
// unicasts take the route the peer was learned on.
static void net_send(const uint8_t *dst_node, uint16_t dst_sock, uint16_t src_sock, const uint8_t *data, int len)
{
    trace("SEND", g_node, src_sock, dst_node, dst_sock, data, len);
    if (!memcmp(dst_node, g_node, 6)) { deliver(g_node, src_sock, g_node, dst_sock, data, len); return; }
    wirehdr_t h = { WIRE_MAGIC, WIRE_VER, 0, { 0 }, src_sock, { 0 }, dst_sock };
    memcpy(h.src_node, g_node, 6); memcpy(h.dst_node, dst_node, 6);
    int bcast = !memcmp(dst_node, BCAST, 6);
    if (bcast || peer_find(dst_node)) lan_send(&h, data, len);
    if (st.ready && (bcast || steam_find(dst_node))) steam_send(&h, data, len);
    if (!bcast && !peer_find(dst_node) && !(st.ready && steam_find(dst_node)))
        logf("no route to node %s, packet dropped", nodestr(dst_node));
}

static void net_poll(void)
{
    {   // menu screen changes (log)
        static char last[16];
        const uint8_t *scr = (const uint8_t *)CUR_SCREEN;
        char now[16] = "";
        if (scr && !IsBadReadPtr(scr + 4, 12)) { memcpy(now, scr + 4, 12); now[12] = 0; }
        if (strcmp(now, last)) { strcpy(last, now); logf("screen: %s", now); }
    }
    static int la = -1, lo = -1, ll = -1, lm = -1;    // menu cursor ownership (logged on change)
    if (NET_GAME != la || CURSOR_OWNER != lo || local_machine() != ll || NET_MASTER != lm) {
        la = NET_GAME; lo = CURSOR_OWNER; ll = local_machine(); lm = NET_MASTER;
        logf("menu: net game %d, cursor owner %d, this PC %d, master %d%s", la, lo, ll, lm, cursor_hidden() ? " -> cursor hidden here" : "");
    }
    lan_poll();
    steam_poll();
}

static int net_ready(void)
{
    if (g_mode == MODE_LAN) return lan_init();
    return 0;
}

// ---------------------------------------------------------------- Winsock replacements

// While a network session is open the game may use two CPU cores. The exe pins itself to one core
// (intro videos deadlock on multi-core); on one core the host's network thread is starved for up to
// a second, longer than a joining player waits.
static void set_cores(int open_socks)
{
    DWORD_PTR proc, sys;
    if (!GetProcessAffinityMask(GetCurrentProcess(), &proc, &sys)) return;
    DWORD_PTR want = sys & -sys;                         // lowest core
    if (open_socks) { DWORD_PTR rest = sys & ~want; if (rest) want |= rest & -rest; }   // + next core
    if (want != proc) { SetProcessAffinityMask(GetCurrentProcess(), want); logf("CPU cores: %s", open_socks ? "2 (network open)" : "1"); }
}

static int open_count(void) { int n = 0; for (int i = 0; i < MAX_SOCKS; i++) n += g_socks[i].used; return n; }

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
        if (r != INVALID_SOCKET) set_cores(1);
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
        if (!r) { v->port = port; if (port == SAP_SOCK_N) { g_hosting = 1; g_has_member = 0; steam_host(1); } }   // the host binds the SAP socket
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
        sap_note_send(v->port, (const uint8_t *)buf, len);
        net_send(a->node, a->sock, v->port, (const uint8_t *)buf, len);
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
        if (v->port == SAP_SOCK_N) { g_sap_len = 0; g_hosting = 0; steam_host(0); }   // host stopped advertising
        logf("closesocket(%08X, socket %04X)  [from %p]", (unsigned)s, ntohs(v->port), __builtin_return_address(0));
        memset(v, 0, sizeof *v);
        if (!open_count()) set_cores(0);
    }
    LeaveCriticalSection(&g_cs);
    return r;
}

// ---------------------------------------------------------------- transports in the game menu

static uint8_t g_desc_lan[IPX_DESC_SIZE], g_desc_friends[IPX_DESC_SIZE];
static const uint8_t GUID_LAN[16]   = { 0x46,0x39,0x38,0x4C,0x41,0x4E,0x00,0x01, 0x8A,0x1B,0x5E,0x00,0x46,0x49,0x46,0x41 };
static const uint8_t GUID_FRIENDS[16] = { 0x46,0x39,0x38,0x46,0x52,0x4E,0x00,0x01, 0x8A,0x1B,0x5E,0x00,0x46,0x49,0x46,0x41 };

// Game code calls these with Watcom register arguments; they only set the mode and jump on.
// "Open to: Everyone" hosts a public Steam lobby, "Friends only" a friends-only one; finding and
// joining games is the same for both (LAN, friends, public games).
__attribute__((naked)) static void open_lan(void)
{
    __asm__("movl $1, _g_mode\n\t"
            "movl $1, _g_public\n\t"
            "pushl $0x004B3A78\n\t"
            "ret");
}

__attribute__((naked)) static void open_friends(void)
{
    __asm__("movl $1, _g_mode\n\t"
            "movl $0, _g_public\n\t"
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


void use_steam_name(void);
static int steam_start(void);

// Replaces "call 004B4180" (register IPX). Called once per network menu init.
void register_transports(void)
{
    EnterCriticalSection(&g_cs);
    if (!IPX_REGISTERED) {
        int steam = steam_start();
        if (steam) {                           // the game's Network button switches between them
            use_steam_name();
            add_transport(g_desc_lan, "Everyone", GUID_LAN, open_lan);
            add_transport(g_desc_friends, "Friends only", GUID_FRIENDS, open_friends);
        } else add_transport(g_desc_lan, "LAN", GUID_LAN, open_lan);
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

// ---------------------------------------------------------------- one cursor per player
// Menus in a network game are lockstep: every PC runs the same menus on the same input. The menu
// cursor follows one PC, the "cursor owner" (5E0320, the host = 0 unless a screen hands it to a
// player). Every other PC used to show that remote cursor moving. We keep all menu logic as it is
// (needed for sync) and only skip drawing the cursor on PCs that do not own it.
#define CALL_DRAW_CURSOR  0x0043E6C1          // call 004436A0 (draw menu cursor)
#define CALL_DRAW_CURSOR2 0x0043E889          // call 004436F0 (draw menu cursor, other path)

// The lobby ("mnninit") is the exception: a player who joined sees his own cursor there and can
// leave with the X button. His clicks are not part of the shared input (only the host's are), so we
// detect the click locally and run the game's own "disconnect" action (00456150) on his PC only.

int cursor_hidden(void)
{
    int self = local_machine();
    return NET_GAME && CURSOR_OWNER != self;
}

static int in_lobby(void);
static int in_screen(const char *name)
{
    const uint8_t *s = (const uint8_t *)CUR_SCREEN;
    return s && !_strnicmp((const char *)s + 4, name, strlen(name) + 1);
}

// ---- each player his own side (Team Select: host left, the player who joined right)
// The menu cursor owner function (00441170) decides whose input the shared menus follow. We replace
// it: outside Team Select it does exactly what the original did; in Team Select of a network game a
// press of PC 1 on the right half makes PC 1 the owner while pressed, and a press of the host on the
// right half goes to an empty record (no effect). Every PC computes this from the same shared input
// records, so all PCs choose the same owner and the menus stay in sync.
#define INPUT_REC(i)      (*(volatile uint32_t *)(uintptr_t)(0x005E02C3 + (i) * 10))
#define REC_X(v)          ((v) & 0x3FF)
#define REC_Y(v)          (((v) << 13) >> 23)
#define REC_BUTTONS(v)    (((v) << 11) >> 30)
#define EMPTY_RECORD      7                    // nobody's input
#define OWNER_FUNC        0x00441170

static int net_players(void)
{
    if (!NET_GAME) return 1;
    // 5C4878: bit per other connected PC (set at 00436C90, cleared at 00436CB0); this PC is not in it
    return 1 + __builtin_popcount(*(volatile uint16_t *)0x005C4878 & 0xFF);
}

static int right_side(uint32_t v) { return REC_X(v) >= 320 && REC_Y(v) < 370; }   // above the bottom buttons

int menu_owner(void)
{
    static int joiner_turn;                   // PC 1 owns the cursor until the host's input changes
    static uint32_t host_seen;
    if (NET_GAME && in_screen("fteamsel")) {
        // A click counts on release, over the same button, so after a press on his side PC 1 stays
        // the owner until the host moves or presses. Only changes of the shared records drive this,
        // so every PC goes through the same states however often the game asks.
        uint32_t host = INPUT_REC(0), joiner = INPUT_REC(1);
        if (REC_BUTTONS(joiner) && right_side(joiner)) { joiner_turn = 1; host_seen = host; }
        if (joiner_turn && host != host_seen) joiner_turn = 0;
        if (joiner_turn) return REC_BUTTONS(joiner) && !right_side(joiner) ? EMPTY_RECORD : 1;
        if (REC_BUTTONS(host) && right_side(host)) return EMPTY_RECORD;
        return CURSOR_OWNER;
    }
    joiner_turn = 0;
    // original 00441170
    if (net_players() > 1 || in_lobby()) return CURSOR_OWNER;
    CURSOR_OWNER = NET_MASTER;
    return CURSOR_OWNER;
}

__attribute__((naked)) static void menu_owner_thunk(void)   // Watcom: result in eax, keep the rest
{
    __asm__("pushl %ecx\n\t"
            "pushl %edx\n\t"
            "call _menu_owner\n\t"
            "popl %edx\n\t"
            "popl %ecx\n\t"
            "ret");
}

static int in_lobby(void)
{
    const uint8_t *s = (const uint8_t *)CUR_SCREEN;
    return s && !_strnicmp((const char *)s + 4, "mnninit", 8);
}

static void lobby_disconnect(void *screen)
{
    __asm__ volatile("pushal\n\t"
                     "movl %0, %%eax\n\t"
                     "movl $0x00456150, %%ecx\n\t"
                     "call *%%ecx\n\t"
                     "popal" : : "r"(screen) : "memory");
}

// Called (on the game's main thread) before the menu cursor is drawn at *x, *y.
// Returns 1 to skip drawing; may move the cursor to this PC's own mouse.
// The own cursor of a player who joined is the normal Windows pointer (Windows draws it, so the
// game's menu drawing, which follows the host's cursor, is not disturbed).
// ---- multiplayer flow: choose the match type first, then host
// Host Game (game browser "mncon", button '   9') first opens Match Select. The type the host picks
// there is remembered; he is taken back to the browser where we press Host Game for him (the real
// one: session + lobby). When he starts from the lobby, every PC reaches Match Select of the network
// game; there we repeat his earlier click on the host's PC. That click travels as normal shared input,
// so every PC goes on to the same match type (Team Select etc.).
enum { FLOW_IDLE, FLOW_CHOOSING, FLOW_CHOSEN, FLOW_HOSTING };
static int g_flow = FLOW_IDLE;
static int g_flow_x, g_flow_y;                   // the host's match type click in Match Select
static struct { char screen[12]; int x, y, net, stage; DWORD at; } g_click;   // a click to make on this PC

static void cur_screen_name(char *out)
{
    const uint8_t *s = (const uint8_t *)CUR_SCREEN;
    out[0] = 0;
    if (s && !IsBadReadPtr(s + 4, 12)) { memcpy(out, s + 4, 11); out[11] = 0; }
}

static void plan_click(const char *screen, int x, int y, int net)
{
    snprintf(g_click.screen, sizeof g_click.screen, "%s", screen);
    g_click.x = x; g_click.y = y; g_click.net = net; g_click.stage = 0; g_click.at = 0;
}

static BOOL CALLBACK find_game_window(HWND w, LPARAM out)
{
    DWORD pid; GetWindowThreadProcessId(w, &pid);
    if (pid == GetCurrentProcessId() && IsWindowVisible(w) && !GetWindow(w, GW_OWNER)) { *(HWND *)out = w; return FALSE; }
    return TRUE;
}

static void post_mouse(UINT msg, WPARAM wp, int x, int y)   // x/y in the game's 640x480 menu coordinates
{
    HWND w = NULL; EnumWindows(find_game_window, (LPARAM)&w);
    if (!w) return;
    RECT r; GetClientRect(w, &r);
    PostMessageA(w, msg, wp, MAKELPARAM(x * r.right / 640, y * r.bottom / 480));
}

// ---- "Open to" button in the game browser
// The game disables its protocol button (there used to be only IPX) and ignores clicks on it. With our
// two transports ("Everyone", "Friends only") a click switches the chosen one (byte 555F28, read by
// Host Game / Join Game) and updates the label with the game's own functions.
#define NET_CHOICE        (*(volatile uint8_t *)0x00555F28)
static uint32_t watcom_call(uint32_t fn, uint32_t eax, uint32_t edx)   // Watcom register call, result in eax
{
    uint32_t r;
    __asm__ volatile("call *%3" : "=a"(r), "+d"(edx) : "a"(eax), "r"(fn) : "ecx", "ebx", "memory", "cc");
    return r;
}

static void browser_frame(void)
{
    static int was_down;
    static const void *enabled_on;                 // the browser screen we enabled the button on
    if (REG_COUNT >= 2 && in_screen("mncon") && enabled_on != (const void *)CUR_SCREEN) {
        enabled_on = (const void *)CUR_SCREEN;     // the game disabled it (one protocol): enable it again
        uint32_t widget = watcom_call(0x00445F50, (uint32_t)(uintptr_t)CUR_SCREEN, 0x32332020 /* '  23' */);
        if (widget) watcom_call(0x0044A250, widget, 0);
    }
    if (!in_screen("mncon")) enabled_on = NULL;
    int down = MOUSE_BUTTONS & 1, mx = MOUSE_X, my = MOUSE_Y;
    if (down && !was_down && REG_COUNT >= 2 && in_screen("mncon") && mx >= 385 && mx <= 535 && my >= 262 && my <= 294) {
        NET_CHOICE = (uint8_t)((NET_CHOICE + 1) % REG_COUNT);
        static char name[64];
        uint32_t text = watcom_call(0x004375B0, NET_CHOICE, (uint32_t)(uintptr_t)name);
        logf("browser: open to %s", (const char *)(uintptr_t)text);
        // the label is drawn once when the screen opens: open the browser again (it reads 555F28)
        watcom_call(0x0043F1A0, (uint32_t)(uintptr_t)"mncon", 0);
    }
    was_down = down;
}

// ---- lobby: "Invite Friend" (Steam)
// While the host waits alone in the lobby, the Kick Player button (id '   7', disabled then) becomes
// "Invite Friend" and opens the Steam overlay invite dialog for our lobby. As soon as a player has
// joined it is Kick Player again. The label is text 656 (an old modem text, see text.patch), drawn
// from the button's own text buffer (+72; empty = its normal text). The click goes through the
// game's own handler (00456290, all input devices), where we take over the call at 004562C0.
#define KICK_ID        0x37202020             // '   7'
#define TEXT_INVITE    656
#define BTN_TEXT(w)    ((char *)(w) + 0x72)   // 0x42 bytes, until +B4
#define GAME_TEXT(i)   ((*(const char *const **)0x00558F48)[i])
#define KICK_CLICK_CALL 0x004562C0            // call 00436C40, then: kick unless it is this PC
#define KICK_DISABLE_CALL 0x004563B3          // 00456390 (kick button state): call 0044A250 (disable)
#define W_FLAGS(w)     (*(volatile uint8_t *)((char *)(w) + 0x18))   // 0x80 disabled, 0x01 redraw
static int g_invite_shown;                    // the lobby's kick button shows "Invite Friend"

int invite_wanted(void)
{
    return st.ready && st.hosting && st.lobby && in_lobby() && net_players() == 1;
}

static void lobby_invite_frame(void)
{
    static const void *screen;
    if (screen != (const void *)CUR_SCREEN) { screen = (const void *)CUR_SCREEN; g_invite_shown = 0; }   // new screen, new widgets
    int want = invite_wanted();
    if (want == g_invite_shown) return;
    void *w = (void *)(uintptr_t)watcom_call(0x00445F50, (uint32_t)(uintptr_t)CUR_SCREEN, KICK_ID);
    if (!w) return;
    if (want) snprintf(BTN_TEXT(w), 0x42, "%s", GAME_TEXT(TEXT_INVITE));
    else BTN_TEXT(w)[0] = 0;
    W_FLAGS(w) |= 1;
    watcom_call(0x00456390, (uint32_t)(uintptr_t)CUR_SCREEN, 0);   // the game sets enabled/disabled (our hook below)
    g_invite_shown = want;
    logf("lobby: %s button", want ? "Invite Friend" : "Kick Player");
}

int kick_click(void)                          // 1 = handled here (invite), the game skips the kick
{
    if (!g_invite_shown || !invite_wanted()) return 0;
    logf("lobby: opening the Steam invite dialog (overlay %s)", st.OverlayEnabled(st.utils) ? "on" : "OFF");
    st.InviteDialog(st.friends, st.lobby);
    return 1;
}

// the game disables the kick button (fewer than 2 players or nobody chosen): enabled while it invites
__attribute__((naked)) static void kick_disable_thunk(void)   // eax = ecx = button, edx = 1
{
    __asm__("pushal\n\t"
            "call _invite_wanted\n\t"
            "movl %eax, 28(%esp)\n\t"
            "popal\n\t"
            "testl %eax, %eax\n\t"
            "movl %ecx, %eax\n\t"
            "jz 1f\n\t"
            "xorl %edx, %edx\n"
            "1:\n\t"
            "movl $0x0044A250, %ecx\n\t"         // ecx is restored by the caller (pop ecx)
            "jmp *%ecx");
}
__attribute__((naked)) static void kick_click_thunk(void)
{
    __asm__("pushal\n\t"
            "call _kick_click\n\t"
            "movl %eax, 28(%esp)\n\t"            // eax slot of pushal
            "popal\n\t"
            "testl %eax, %eax\n\t"
            "jnz 1f\n\t"
            "movl 0x005C4840, %eax\n\t"          // original 00436C40
            "ret\n"
            "1:\n\t"
            "addl $4, %esp\n\t"                  // drop our return address,
            "pushl $0x00456316\n\t"              // continue at the handler's end (pop ecx; ret)
            "ret");
}

// ---- -host / -join from the command line
// FIFA98.exe passes "-host lan|steam" (with "-who all|friends|private") or "-join lan:<ip>|steam:<id>" as
// FIFA98_HOST / FIFA98_JOIN / FIFA98_WHO. We walk the game's own menus as a player would, with the
// same clicks as mod/test/lan2.ps1: Multiplayer, then Host Game + Friendly, or the target's game + Join
// Game. While joining, the game browser lists only the target's game (auto_gate). If the target does
// not answer, or joining fails three times, the browser stays open with every game listed: the player
// carries on by hand, and the log says why.
#define AUTO_FIND_MS   20000            // join: wait this long for the target's game
#define AUTO_JOIN_MS   6000             // join: wait this long for the lobby after Join Game
enum { AS_MENU, AS_BROWSER, AS_MATCHSEL, AS_FIND, AS_SELECT, AS_JOIN, AS_WAIT_LOBBY, AS_DONE };

// 127.x.x.x or one of this PC's own addresses
static int ip_is_local(uint32_t ip)
{
    if ((ntohl(ip) >> 24) == 127) return 1;
    char name[256]; struct hostent *he;
    if (gethostname(name, sizeof name) || !(he = gethostbyname(name)) || he->h_length != 4) return 0;
    for (int i = 0; he->h_addr_list[i]; i++) if (*(uint32_t *)he->h_addr_list[i] == ip) return 1;
    return 0;
}

static int auto_is_target(const uint8_t *node)
{
    if (g_auto.steam) return g_auto.sid && st.ready && steam_find(node) == g_auto.sid;
    const struct sockaddr_in *a = peer_find(node);
    if (!a) return 0;
    if (a->sin_addr.s_addr == g_auto.ip) return 1;
    return ip_is_local(g_auto.ip) && ip_is_local(a->sin_addr.s_addr);   // a host on this PC (tests)
}

static void auto_give_up(const char *why)
{
    logf("auto: %s; the game list stays open, carry on by hand", why);
    g_auto.filter = 0;
    g_auto.stage = AS_DONE;
}

static void auto_init(void)
{
    char v[128];
    if (GetEnvironmentVariableA("FIFA98_HOST", v, sizeof v)) {
        g_auto.kind = AUTO_HOST;
        g_auto.lan_only = !_stricmp(v, "lan");
        char who[16] = "";
        if (!g_auto.lan_only) GetEnvironmentVariableA("FIFA98_WHO", who, sizeof who);
        g_private = !_stricmp(who, "private");
        g_auto.friends_only = !_stricmp(who, "friends") || g_private;
        logf("auto: host (%s), open to %s", v, g_auto.lan_only ? "LAN only" : g_private ? "invited players only (Steam)" : g_auto.friends_only ? "friends only" : "everyone");
        if (_stricmp(v, "lan") && _stricmp(v, "steam")) logf("auto: unknown -host value \"%s\", hosting anyway", v);
    } else if (GetEnvironmentVariableA("FIFA98_JOIN", v, sizeof v)) {
        g_auto.kind = AUTO_JOIN;
        if (!_strnicmp(v, "steam:", 6)) {
            uint64_t id = strtoull(v + 6, NULL, 10);
            g_auto.steam = 1;
            if (((id >> 52) & 0xF) == 8) g_auto.lobby = id;    // account type 8 = chat (lobby)
            else g_auto.sid = id;
        } else {
            const char *ip = !_strnicmp(v, "lan:", 4) ? v + 4 : v;
            char host[64]; snprintf(host, sizeof host, "%s", ip);
            char *colon = strchr(host, ':'); if (colon) *colon = 0;   // a port is not needed (always 21398)
            g_auto.ip = inet_addr(host);
            if (g_auto.ip == INADDR_NONE) {                          // a name instead of an address
                WSADATA wd; WSAStartup(MAKEWORD(2, 2), &wd);
                struct hostent *he = gethostbyname(host);
                g_auto.ip = he && he->h_length == 4 ? *(uint32_t *)he->h_addr_list[0] : 0;
            }
        }
        if (g_auto.steam ? !(g_auto.sid || g_auto.lobby) : !g_auto.ip) {
            logf("auto: cannot read the -join target \"%s\"; opening the game list", v);
            g_auto.kind = AUTO_JOIN; g_auto.stage = AS_MENU; g_auto.ip = 0; g_auto.steam = 0;
            g_auto.deadline = 1;                                     // AS_FIND gives up at once
        } else logf("auto: join %s", v);
    }
}

// The intro videos run before the menus: skip them like the player would (space, a click).
static DWORD WINAPI auto_intro_thread(void *arg)
{
    (void)arg;
    for (int k = 0; k < 240 && !CUR_SCREEN; k++) {                  // at most 60 s
        Sleep(250);
        HWND w = NULL; EnumWindows(find_game_window, (LPARAM)&w);
        if (!w || CUR_SCREEN) continue;
        PostMessageA(w, WM_KEYDOWN, VK_SPACE, 1 | (MapVirtualKeyA(VK_SPACE, 0) << 16));
        PostMessageA(w, WM_KEYUP, VK_SPACE, 1 | (MapVirtualKeyA(VK_SPACE, 0) << 16) | 0xC0000000u);
    }
    return 0;
}

static void auto_frame(void)                     // every menu frame (main thread), before flow_frame's click
{
    if (g_auto.kind == AUTO_OFF || g_auto.stage == AS_DONE || g_click.screen[0]) return;
    DWORD now = GetTickCount();
    if (g_auto.at && (int)(now - g_auto.at) < 0) return;
    switch (g_auto.stage) {
    case AS_MENU:                                // main menu: Multiplayer
        if (!in_screen("mainmenu")) return;
        logf("auto: main menu, opening Multiplayer");
        plan_click("mainmenu", 140, 104, 0);
        g_auto.stage = AS_BROWSER;
        return;
    case AS_BROWSER:                             // game browser
        if (!in_screen("mncon")) return;
        if (g_auto.kind == AUTO_HOST) {
            NET_CHOICE = (uint8_t)(g_auto.friends_only && REG_COUNT >= 2 ? 1 : 0);   // 0 Everyone / LAN, 1 Friends only
            logf("auto: Host Game");
            plan_click("mncon", 448, 326, 0);     // Host Game -> Match Select (host_game_divert)
            g_auto.stage = AS_MATCHSEL;
        } else {
            g_auto.filter = 1; g_auto.found = 0;
            g_auto.deadline = g_auto.deadline == 1 ? now : now + AUTO_FIND_MS;
            if (g_auto.steam && g_auto.sid) steam_add_target(g_auto.sid, "join target:");
            if (g_auto.steam && !st.ready) { auto_give_up("Steam is not running"); return; }
            g_auto.stage = AS_FIND;
        }
        return;
    case AS_MATCHSEL:                            // Match Select: Friendly (the mod then hosts the game)
        if (!in_screen("matchsel")) return;
        logf("auto: Friendly");
        plan_click("matchsel", 540, 142, 0);
        g_auto.stage = AS_DONE;
        return;
    case AS_FIND:
        if (!in_screen("mncon")) return;
        if (g_auto.found && now - g_auto.found_at >= 1000) { g_auto.stage = AS_SELECT; return; }
        if ((int)(now - g_auto.deadline) >= 0) auto_give_up("the game to join did not answer within 20 s");
        return;
    case AS_SELECT:                              // the only game in the list
        if (!in_screen("mncon")) return;
        plan_click("mncon", 210, 116, 0);
        g_auto.at = now + 700; g_auto.stage = AS_JOIN;
        return;
    case AS_JOIN:
        if (!in_screen("mncon")) return;
        logf("auto: Join Game (try %d)", g_auto.tries + 1);
        plan_click("mncon", 205, 326, 0);
        g_auto.deadline = now + AUTO_JOIN_MS; g_auto.stage = AS_WAIT_LOBBY;
        return;
    case AS_WAIT_LOBBY:
        if (in_lobby()) { logf("auto: in the lobby"); g_auto.filter = 0; g_auto.stage = AS_DONE; return; }
        if ((int)(now - g_auto.deadline) < 0) return;
        if (++g_auto.tries >= 3) { auto_give_up("joining failed 3 times"); return; }
        logf("auto: no lobby yet, trying again");
        if (in_screen("mncon")) plan_click("mncon", 465, 262, 0);   // OK of a possible error box
        g_auto.at = now + 1000; g_auto.stage = AS_SELECT;
        return;
    }
}

static void flow_frame(void)                     // every menu frame (main thread)
{
    browser_frame();
    lobby_invite_frame();
    auto_frame();
    if (!g_click.screen[0]) return;
    char now[12]; cur_screen_name(now);
    if (strcmp(now, g_click.screen) || (g_click.net && !NET_GAME)) return;
    DWORD now_ms = GetTickCount();
    if (!g_click.at) { g_click.at = now_ms + 600; return; }   // let the screen settle
    if ((int)(now_ms - g_click.at) < 0) return;
    // like a person: move there, a few frames later press, then release (the menu needs the hover first)
    if (g_click.stage == 0) { post_mouse(WM_MOUSEMOVE, 0, g_click.x, g_click.y); g_click.stage = 1; g_click.at = now_ms + 200; return; }
    if (g_click.stage == 1) { post_mouse(WM_LBUTTONDOWN, MK_LBUTTON, g_click.x, g_click.y); g_click.stage = 2; g_click.at = now_ms + 120; return; }
    post_mouse(WM_LBUTTONUP, 0, g_click.x, g_click.y);
    logf("flow: clicked %d,%d in %s", g_click.x, g_click.y, g_click.screen);
    g_click.screen[0] = 0;
}

// Host Game pressed in the browser: 1 = we open Match Select instead (handler must stop)
static const char SCREEN_MATCHSEL[] = "matchsel", SCREEN_MNCON[] = "mncon";
int host_game_divert(void)
{
    if (g_flow == FLOW_CHOSEN) { g_flow = FLOW_HOSTING; logf("flow: hosting"); return 0; }
    g_flow = FLOW_CHOOSING;
    logf("flow: choose the match type first");
    __asm__ volatile("pushal\n\t"
                     "movl %0, %%eax\n\t"
                     "movl $0x0043F1A0, %%ecx\n\t"
                     "call *%%ecx\n\t"
                     "popal" : : "r"(SCREEN_MATCHSEL) : "memory");
    return 1;
}

__attribute__((naked)) static void host_game_thunk(void)   // replaces "call 0044AB60" at 00455CF6
{
    __asm__("pushal\n\t"
            "call _host_game_divert\n\t"
            "testl %eax, %eax\n\t"
            "popal\n\t"
            "jnz 1f\n\t"
            "pushl $0x0044AB60\n\t"     // the original call; it returns to 00455CFB
            "ret\n"
            "1:\n\t"
            "addl $4, %esp\n\t"          // drop our return address
            "pushl $0x00455CBA\n\t"      // the browser handler's own epilogue
            "ret");
}

// Every screen change (0043F1A0, eax = screen name). Returns the screen to go to.
const char *goto_decide(const char *target)
{
    char now[12]; cur_screen_name(now);
    if (g_flow == FLOW_CHOOSING && !strcmp(now, "matchsel")) {
        if (!_stricmp(target, "mainmenu")) { g_flow = FLOW_IDLE; return SCREEN_MNCON; }   // back: to the browser
        g_flow = FLOW_CHOSEN; g_flow_x = MOUSE_X; g_flow_y = MOUSE_Y;
        snprintf(g_match_type, sizeof g_match_type, "%s", !_stricmp(target, "fteamsel") ? "Friendly" : !_strnicmp(target, "wc", 2) || !_stricmp(target, "worldcup") ? "Road to World Cup" : !_strnicmp(target, "l", 1) ? "League" : !_stricmp(target, "training") ? "Training" : !_strnicmp(target, "pen", 3) ? "Penalty Shootout" : target);
        logf("flow: match type chosen (%s), now hosting", target);
        plan_click("mncon", 448, 326, 0);                 // Host Game, the real one
        return SCREEN_MNCON;
    }
    if (g_flow == FLOW_HOSTING && !_stricmp(target, "matchsel") && NET_GAME) {
        plan_click("matchsel", g_flow_x, g_flow_y, 1);    // the same match type for everybody
        g_flow = FLOW_IDLE;
    }
    if (g_flow != FLOW_IDLE && (!_stricmp(target, "mainmenu") || (!_stricmp(target, "mncon") && g_flow == FLOW_HOSTING)))
        g_flow = FLOW_IDLE;                               // left the session / gave up
    return target;
}

#define GOTO_SCREEN   0x0043F1A0
#define HOST_GAME_CALL 0x00455CF6
__attribute__((naked)) static void goto_thunk(void)        // replaces the first 5 bytes of 0043F1A0
{
    __asm__("pushal\n\t"
            "pushl %eax\n\t"
            "call _goto_decide\n\t"
            "addl $4, %esp\n\t"
            "movl %eax, 28(%esp)\n\t"   // new eax for the original
            "popal\n\t"
            "pushl %ebx\n\t"            // the 5 instructions we replaced
            "pushl %ecx\n\t"
            "pushl %edx\n\t"
            "pushl %edi\n\t"
            "pushl %ebp\n\t"
            "pushl $0x0043F1A5\n\t"
            "ret");
}

static void system_pointer(int show)
{
    static int shown;
    if (show && !shown) { ShowCursor(TRUE); shown = 1; }
    else if (!show && shown) { ShowCursor(FALSE); shown = 0; }
    if (show) SetCursor(LoadCursor(NULL, IDC_ARROW));
}

int cursor_draw_decide(int *x, int *y)
{
    (void)x; (void)y;
    flow_frame();
    int teamsel = NET_GAME && in_screen("fteamsel");  // everybody works on his own side
    int hidden = cursor_hidden() || teamsel, lobby = cursor_hidden() && in_lobby();
    system_pointer(lobby || teamsel);
    if (!hidden) return 0;                           // this PC owns the menu cursor: draw it
    if (lobby) {                                     // lobby: the X button leaves the session on this PC
        static int was_down;
        int mx = MOUSE_X, my = MOUSE_Y, down = MOUSE_BUTTONS & 1;
        if (down && !was_down && mx >= 550 && mx <= 588 && my >= 377 && my <= 413) {
            logf("lobby: leaving the session (X on this PC)");
            was_down = down;
            system_pointer(0);
            lobby_disconnect((void *)CUR_SCREEN);
            return 1;
        }
        was_down = down;
    }
    return 1;                                        // the owner's cursor is not shown on this PC
}

// Watcom register arguments: eax = x, edx = y; they reach the original (possibly changed).
#define DRAW_THUNK(name, target)                                   \
    __attribute__((naked)) static void name(void)                  \
    {                                                              \
        __asm__("pushal\n\t"                                       \
                "leal 20(%esp), %ecx\n\t"   /* &saved edx */       \
                "leal 28(%esp), %ebx\n\t"   /* &saved eax */       \
                "pushl %ecx\n\t"                                   \
                "pushl %ebx\n\t"                                   \
                "call _cursor_draw_decide\n\t"                     \
                "addl $8, %esp\n\t"                                \
                "testl %eax, %eax\n\t"                             \
                "popal\n\t"                                        \
                "jnz 1f\n\t"                                       \
                "pushl $" #target "\n\t"                           \
                "ret\n"                                            \
                "1:\n\t"                                           \
                "ret");                                            \
    }
DRAW_THUNK(draw_cursor_thunk, 0x004436A0)
DRAW_THUNK(draw_cursor2_thunk, 0x004436F0)


static void patch_call(uintptr_t at, void *to, uintptr_t expect_target)
{
    int32_t rel; memcpy(&rel, (void *)(at + 1), 4);
    if (*(uint8_t *)at != 0xE8 || at + 5 + rel != expect_target) { logf("patch_call %08lX: unexpected code", (unsigned long)at); return; }
    uint8_t call[5] = { 0xE8 };
    rel = (int32_t)((uintptr_t)to - (at + 5)); memcpy(call + 1, &rel, 4);
    patch_bytes(at, call, 5);
}

// ---------------------------------------------------------------- desktop friendliness
// The game installs a keyboard hook (004754xx) that swallows Alt+Tab, Alt/Ctrl+Esc, the Windows keys,
// the menu key and PrintScreen; we accept the call but install nothing. And when the mouse is a
// controller the game puts the cursor back in the middle all the time; we only allow that while the
// game window is the active window, so Alt+Tab frees the mouse.
#define IAT_SETWINDOWSHOOKEXA   0x0053F40C
#define IAT_REGISTERCLASSA      0x0053F3EC
#define IAT_UNHOOKWINDOWSHOOKEX 0x0053F420
#define IAT_SETCURSORPOS        0x0053F3F8
#define FAKE_HOOK               ((HHOOK)(uintptr_t)0x7D000001)

// Steam starts when the game registers its window class (main thread, before DirectDraw/Direct3D):
// the Steam overlay (invites, Shift+Tab) only works when it is loaded before the game draws.
static int steam_start(void)
{
    static int tried;
    if (g_auto.lan_only) return 0;   // both window registration and network menu initialization
    if (!tried) { tried = 1; steam_init(); }
    return st.ready;
}

static ATOM WINAPI my_RegisterClassA(const WNDCLASSA *wc)
{
    steam_start();
    return RegisterClassA(wc);
}

static HHOOK WINAPI my_SetWindowsHookExA(int id, HOOKPROC proc, HINSTANCE mod, DWORD thread)
{
    if (id == WH_KEYBOARD) { logf("keyboard hook of the game (blocks Alt+Tab, Windows key) not installed"); return FAKE_HOOK; }
    return SetWindowsHookExA(id, proc, mod, thread);
}

static BOOL WINAPI my_UnhookWindowsHookEx(HHOOK h) { return h == FAKE_HOOK ? TRUE : UnhookWindowsHookEx(h); }

static int game_active(void)
{
    HWND fg = GetForegroundWindow(); DWORD pid = 0;
    if (fg) GetWindowThreadProcessId(fg, &pid);
    return pid == GetCurrentProcessId();
}

static BOOL WINAPI my_SetCursorPos(int x, int y)
{
    if (!game_active()) return TRUE;                 // game not active: leave the mouse alone
    return SetCursorPos(x, y);
}

// ---- quiet test window (FIFA98_QUIET=1, set by mod/test/fifa.ps1)
// Test instances run next to the person working at this PC: the window opens as a 640x480 window
// right away (at FIFA98_POS "x,y"), is never activated or brought to the front by the game or by
// dgVoodoo, and the game sees no keyboard state unless its window really is the active one.
// Test input arrives as window messages.

static HWND WINAPI q_CreateWindowExA(DWORD ex, LPCSTR cls, LPCSTR name, DWORD style, int x, int y, int w, int h, HWND parent, HMENU menu, HINSTANCE inst, LPVOID param)
{
    if (!parent) {
        char pos[32]; int px = 0, py = 0;
        if (GetEnvironmentVariableA("FIFA98_POS", pos, sizeof pos)) sscanf(pos, "%d,%d", &px, &py);
        RECT r = { 0, 0, 640, 480 };
        style = (style & ~(WS_POPUP | WS_MAXIMIZE)) | WS_OVERLAPPED | WS_CAPTION | WS_SYSMENU | WS_MINIMIZEBOX;
        ex = (ex & ~WS_EX_TOPMOST) | WS_EX_NOACTIVATE;
        AdjustWindowRectEx(&r, style, FALSE, ex);
        x = px; y = py; w = r.right - r.left; h = r.bottom - r.top;
        logf("quiet test window at %d,%d", x, y);
    }
    return CreateWindowExA(ex, cls, name, style, x, y, w, h, parent, menu, inst, param);
}
static BOOL WINAPI q_ShowWindow(HWND h, int cmd)
{
    if (cmd == SW_HIDE || cmd == SW_MINIMIZE || cmd == SW_SHOWMINNOACTIVE) return ShowWindow(h, cmd);
    return ShowWindow(h, SW_SHOWNOACTIVATE);
}
static BOOL WINAPI q_SetForegroundWindow(HWND h) { (void)h; return TRUE; }
static HWND WINAPI q_SetActiveWindow(HWND h) { (void)h; return NULL; }
static HWND WINAPI q_SetFocus(HWND h) { (void)h; return NULL; }
static BOOL WINAPI q_BringWindowToTop(HWND h) { (void)h; return TRUE; }
static BOOL WINAPI q_SetWindowPos(HWND h, HWND after, int x, int y, int cx, int cy, UINT f)
{
    f |= SWP_NOACTIVATE;
    if (after == HWND_TOPMOST || after == HWND_TOP) f |= SWP_NOZORDER;
    if (!GetParent(h)) f |= SWP_NOMOVE | SWP_NOSIZE;       // stays where the test put it, 640x480
    return SetWindowPos(h, after, x, y, cx, cy, f);
}
static LONG WINAPI q_SetWindowLongA(HWND h, int i, LONG v)
{
    if (i == GWL_STYLE && !GetParent(h)) return GetWindowLongA(h, i);   // no switch to a fullscreen popup
    if (i == GWL_EXSTYLE) v = (v & ~WS_EX_TOPMOST) | WS_EX_NOACTIVATE;
    return SetWindowLongA(h, i, v);
}
static BOOL WINAPI q_ClipCursor(const RECT *r) { (void)r; return TRUE; }
static HWND WINAPI q_SetCapture(HWND h) { (void)h; return NULL; }
static SHORT WINAPI q_GetAsyncKeyState(int vk) { return game_active() ? GetAsyncKeyState(vk) : 0; }
static void WINAPI q_keybd_event(BYTE vk, BYTE sc, DWORD f, ULONG_PTR x) { (void)vk; (void)sc; (void)f; (void)x; }

// replaces imports of user32 functions by name in one module (the game, dgVoodoo's DLLs)
static void quiet_module(HMODULE m)
{
    static const struct { const char *name; void *fn; } H[] = {
        { "CreateWindowExA", q_CreateWindowExA }, { "ShowWindow", q_ShowWindow },
        { "SetForegroundWindow", q_SetForegroundWindow }, { "SetActiveWindow", q_SetActiveWindow },
        { "SetFocus", q_SetFocus }, { "BringWindowToTop", q_BringWindowToTop }, { "SetWindowPos", q_SetWindowPos },
        { "SetWindowLongA", q_SetWindowLongA }, { "ClipCursor", q_ClipCursor }, { "SetCapture", q_SetCapture },
        { "GetAsyncKeyState", q_GetAsyncKeyState }, { "keybd_event", q_keybd_event },
    };
    uint8_t *b = (uint8_t *)m;
    IMAGE_NT_HEADERS *nt = (IMAGE_NT_HEADERS *)(b + ((IMAGE_DOS_HEADER *)b)->e_lfanew);
    IMAGE_DATA_DIRECTORY dir = nt->OptionalHeader.DataDirectory[IMAGE_DIRECTORY_ENTRY_IMPORT];
    if (!dir.VirtualAddress) return;
    for (IMAGE_IMPORT_DESCRIPTOR *d = (IMAGE_IMPORT_DESCRIPTOR *)(b + dir.VirtualAddress); d->Name; d++) {
        if (_stricmp((char *)b + d->Name, "user32.dll") || !d->OriginalFirstThunk) continue;
        IMAGE_THUNK_DATA *names = (IMAGE_THUNK_DATA *)(b + d->OriginalFirstThunk), *iat = (IMAGE_THUNK_DATA *)(b + d->FirstThunk);
        for (; names->u1.AddressOfData; names++, iat++) {
            if (IMAGE_SNAP_BY_ORDINAL(names->u1.Ordinal)) continue;
            const char *fn = (const char *)((IMAGE_IMPORT_BY_NAME *)(b + names->u1.AddressOfData))->Name;
            for (size_t i = 0; i < sizeof H / sizeof H[0]; i++)
                if (!strcmp(fn, H[i].name)) { void *p = H[i].fn; patch_bytes((uintptr_t)&iat->u1.Function, &p, 4); }
        }
    }
}

static void quiet_dll(const char *name) { HMODULE m = GetModuleHandleA(name); if (m) quiet_module(m); }

static HMODULE WINAPI q_LoadLibraryA(LPCSTR name)
{
    HMODULE m = LoadLibraryA(name);
    if (m && name && (StrStrIA(name, "glide") || StrStrIA(name, "ddraw") || StrStrIA(name, "d3dimm"))) quiet_module(m);
    return m;
}

static void quiet_install(void)
{
    char q[4];
    if (!GetEnvironmentVariableA("FIFA98_QUIET", q, sizeof q) || q[0] != '1') return;
    quiet_module(GetModuleHandleA(NULL));
    quiet_dll("ddraw.dll"); quiet_dll("d3dimm.dll"); quiet_dll("glide.dll"); quiet_dll("glide2x.dll"); quiet_dll("glide3x.dll");
    // the game loads Glide later itself: catch it
    HMODULE self = GetModuleHandleA(NULL); uint8_t *b = (uint8_t *)self;
    IMAGE_NT_HEADERS *nt = (IMAGE_NT_HEADERS *)(b + ((IMAGE_DOS_HEADER *)b)->e_lfanew);
    IMAGE_DATA_DIRECTORY dir = nt->OptionalHeader.DataDirectory[IMAGE_DIRECTORY_ENTRY_IMPORT];
    for (IMAGE_IMPORT_DESCRIPTOR *d = (IMAGE_IMPORT_DESCRIPTOR *)(b + dir.VirtualAddress); dir.VirtualAddress && d->Name; d++) {
        if (_stricmp((char *)b + d->Name, "kernel32.dll") || !d->OriginalFirstThunk) continue;
        IMAGE_THUNK_DATA *names = (IMAGE_THUNK_DATA *)(b + d->OriginalFirstThunk), *iat = (IMAGE_THUNK_DATA *)(b + d->FirstThunk);
        for (; names->u1.AddressOfData; names++, iat++)
            if (!IMAGE_SNAP_BY_ORDINAL(names->u1.Ordinal) && !strcmp((const char *)((IMAGE_IMPORT_BY_NAME *)(b + names->u1.AddressOfData))->Name, "LoadLibraryA")) {
                void *p = q_LoadLibraryA; patch_bytes((uintptr_t)&iat->u1.Function, &p, 4);
            }
    }
    logf("quiet test mode: no fullscreen, no focus, no keyboard/mouse capture");
}

// ---------------------------------------------------------------- frame rate limit
// The game renders as fast as it can (~2000 fps) through Glide/dgVoodoo. The display refresh of the
// monitor the game window is on is the wanted frame rate (100 Hz primary / 144 Hz secondary, 60 Hz on
// many screens). The game asks Glide for _grBufferSwap@4 once at startup through GetProcAddress; we
// hand it our wrapper, which calls dgVoodoo's swap and then waits for the next frame deadline.
// Every 500 ms we look at the monitor under the game window (MonitorFromWindow -> EnumDisplaySettings),
// so dragging the window to another monitor or a refresh change is followed while the game runs.
// Test hooks: FIFA98_REFRESH=<hz> (0 = unlimited) or <saves>\refresh.txt with a number; FIFA98_FPSLOG=1
// logs the measured fps once a second.

#define IAT_GETPROCADDRESS      0x0053F4E8

typedef void (__stdcall *gr_swap_fn)(int);

static gr_swap_fn g_swap_orig;
static LARGE_INTEGER g_qpf;
static int g_lim_hz;                     // target in Hz, 0 = unlimited
static char g_lim_desc[128];             // monitor / override description
static DWORD g_lim_probe_at;
static double g_deadline;
static int g_have_deadline;
static int g_fps_log, g_fps_log_init;
static uint64_t g_frames, g_stat_frames0;
static double g_stat_t0, g_last_frame_t, g_act_t;
static int g_act_n;
static char g_saves_dir[MAX_PATH];
static int g_limiter_cs_ok;

static int env_int(const char *name, int *val)
{
    char b[32];
    if (!GetEnvironmentVariableA(name, b, sizeof b) || !b[0]) return 0;
    *val = atoi(b);
    return 1;
}

static int clamp_hz(int hz) { return hz >= 24 && hz <= 500 ? hz : 0; }

static double qpc_sec(void)
{
    LARGE_INTEGER t; QueryPerformanceCounter(&t);
    return (double)t.QuadPart / (double)g_qpf.QuadPart;
}

static void probe_fps_target(int force)
{
    DWORD now = GetTickCount();
    if (!force && now - g_lim_probe_at < 500) return;
    g_lim_probe_at = now;
    int hz = 0; char desc[128] = "";
    int ov;
    if (env_int("FIFA98_REFRESH", &ov)) {
        hz = ov > 0 ? clamp_hz(ov) : 0;
        snprintf(desc, sizeof desc, "test override FIFA98_REFRESH=%d", ov);
    } else {
        char path[MAX_PATH]; FILE *f = NULL;
        if (g_saves_dir[0]) { snprintf(path, sizeof path, "%s\\refresh.txt", g_saves_dir); f = fopen(path, "r"); }
        if (f) {
            int v = 0;
            if (fscanf(f, "%d", &v) == 1) { hz = v > 0 ? clamp_hz(v) : 0; snprintf(desc, sizeof desc, "test override refresh.txt=%d", v); }
            fclose(f);
        } else {
            HWND w = NULL; EnumWindows(find_game_window, (LPARAM)&w);
            HMONITOR hm = w ? MonitorFromWindow(w, MONITOR_DEFAULTTONEAREST) : NULL;
            if (!hm) { POINT pt = { 0, 0 }; hm = MonitorFromPoint(pt, MONITOR_DEFAULTTOPRIMARY); }
            MONITORINFOEXA mi; memset(&mi, 0, sizeof mi); mi.cbSize = sizeof mi;
            DEVMODEA dm; memset(&dm, 0, sizeof dm); dm.dmSize = sizeof dm;
            if (hm && GetMonitorInfoA(hm, (MONITORINFO *)&mi) && EnumDisplaySettingsA(mi.szDevice, ENUM_CURRENT_SETTINGS, &dm)) {
                hz = clamp_hz((int)dm.dmDisplayFrequency);
                snprintf(desc, sizeof desc, "%s %lux%lu @ %lu Hz", mi.szDevice,
                         (unsigned long)dm.dmPelsWidth, (unsigned long)dm.dmPelsHeight, (unsigned long)dm.dmDisplayFrequency);
            }
        }
    }
    if (hz != g_lim_hz || strcmp(desc, g_lim_desc)) {
        int prev = g_lim_hz;
        g_lim_hz = hz; snprintf(g_lim_desc, sizeof g_lim_desc, "%s", desc);
        if (hz) logf("fps limit: %d fps (%s)%s", hz, desc, prev && prev != hz ? " [changed]" : "");
        else logf("fps limit: off (unlimited) (%s)", desc[0] ? desc : "no monitor info");
        g_have_deadline = 0;
    }
}

static void __stdcall my_grBufferSwap(int swap_interval)
{
    LARGE_INTEGER ta, tb;
    QueryPerformanceCounter(&ta);
    g_swap_orig(swap_interval);
    QueryPerformanceCounter(&tb);
    double now = (double)tb.QuadPart / (double)g_qpf.QuadPart;
    double swap_dur = (double)(tb.QuadPart - ta.QuadPart) / (double)g_qpf.QuadPart;
    g_frames++;
    // rate while frames are actually being produced (idle gaps between event-driven menu redraws excluded)
    if (g_last_frame_t > 0) { double dt = now - g_last_frame_t; if (dt > 0 && dt < 0.25) { g_act_t += dt; g_act_n++; } }
    g_last_frame_t = now;
    if (!g_fps_log_init) {
        char b[8]; g_fps_log_init = 1;
        if (GetEnvironmentVariableA("FIFA98_FPSLOG", b, sizeof b)) g_fps_log = atoi(b);
    }
    probe_fps_target(0);
    if (g_fps_log) {
        if (!g_stat_t0) { g_stat_t0 = now; g_stat_frames0 = g_frames; }
        else if (now - g_stat_t0 >= 1.0) {
            double el = now - g_stat_t0;
            double act = g_act_n ? g_act_n / g_act_t : 0;
            char scr[16] = "?";
            const uint8_t *sp = (const uint8_t *)CUR_SCREEN;
            if (sp && !IsBadReadPtr(sp + 4, 12)) { memcpy(scr, sp + 4, 12); scr[12] = 0; }
            logf("fps: active %.1f, frames %llu in %.2f s (target %d, %s, screen %s)",
                 act, (unsigned long long)(g_frames - g_stat_frames0), el, g_lim_hz,
                 g_lim_desc[0] ? g_lim_desc : "?", scr);
            g_stat_t0 = now; g_stat_frames0 = g_frames; g_act_t = 0; g_act_n = 0;
        }
    }
    if (!g_lim_hz) { g_have_deadline = 0; return; }
    double period = 1.0 / g_lim_hz;
    if (!g_have_deadline) { g_deadline = now + period; g_have_deadline = 1; }
    else g_deadline += period;
    if (swap_dur >= period * 0.9) { g_deadline = now; return; }   // dgVoodoo/vsync already paced this frame
    if (now - g_deadline > period) g_deadline = now + period;
    for (;;) {
        double rem = g_deadline - qpc_sec();
        if (rem <= 0) break;
        if (rem > 0.0025) Sleep((DWORD)((rem - 0.0015) * 1000.0));
        else Sleep(0);
    }
}

static FARPROC WINAPI my_GetProcAddress(HMODULE m, LPCSTR name)
{
    FARPROC p = GetProcAddress(m, name);
    if (p && name && (!_stricmp(name, "_grBufferSwap@4") || !_stricmp(name, "grBufferSwap"))) {
        if (!g_limiter_cs_ok) {
            g_limiter_cs_ok = 1;
            QueryPerformanceFrequency(&g_qpf);
            timeBeginPeriod(1);
            logf("fps limit: grBufferSwap hooked (follows the refresh of the game's monitor)");
        }
        g_swap_orig = (gr_swap_fn)p;
        return (FARPROC)my_grBufferSwap;
    }
    return p;
}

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
    patch_iat(IAT_SETWINDOWSHOOKEXA, (void *)my_SetWindowsHookExA);
    patch_iat(IAT_REGISTERCLASSA, (void *)my_RegisterClassA);
    patch_iat(IAT_UNHOOKWINDOWSHOOKEX, (void *)my_UnhookWindowsHookEx);
    patch_iat(IAT_SETCURSORPOS, (void *)my_SetCursorPos);
    patch_iat(IAT_GETPROCADDRESS, (void *)my_GetProcAddress);
    patch_call(CALL_DRAW_CURSOR, (void *)draw_cursor_thunk, 0x004436A0);
    patch_call(CALL_DRAW_CURSOR2, (void *)draw_cursor2_thunk, 0x004436F0);
    patch_call(HOST_GAME_CALL, (void *)host_game_thunk, 0x0044AB60);
    patch_call(KICK_CLICK_CALL, (void *)kick_click_thunk, 0x00436C40);
    patch_call(KICK_DISABLE_CALL, (void *)kick_disable_thunk, 0x0044A250);
    {   // jmp goto_thunk at the start of the screen change function
        static const uint8_t expect[5] = { 0x53, 0x51, 0x52, 0x57, 0x55 };
        if (!memcmp((void *)GOTO_SCREEN, expect, 5)) {
            uint8_t jmp[5] = { 0xE9 }; int32_t rel = (int32_t)((uintptr_t)goto_thunk - (GOTO_SCREEN + 5));
            memcpy(jmp + 1, &rel, 4); patch_bytes(GOTO_SCREEN, jmp, 5);
        } else logf("goto function: unexpected code");
    }
    {   // jmp menu_owner_thunk at the start of the cursor owner function
        static const uint8_t expect[5] = { 0xE8, 0x8B, 0x5B, 0xFF, 0xFF };
        if (!memcmp((void *)OWNER_FUNC, expect, 5)) {
            uint8_t jmp[5] = { 0xE9 }; int32_t rel = (int32_t)((uintptr_t)menu_owner_thunk - (OWNER_FUNC + 5));
            memcpy(jmp + 1, &rel, 4); patch_bytes(OWNER_FUNC, jmp, 5);
        } else logf("owner function: unexpected code");
    }

    // Test aid: FIFA98_MULTI=1 allows a second game instance on this PC (LAN tests).
    // The game creates a mutex and quits if it already exists ("cmp eax,0B7h; jne" -> "jmp").
    char multi[4];
    if (GetEnvironmentVariableA("FIFA98_MULTI", multi, sizeof multi) && multi[0] == '1') {
        static const uint8_t jne[2] = { 0x75, 0x36 }, jmp[2] = { 0xEB, 0x36 };
        if (!memcmp((void *)SINGLE_INSTANCE_JNE, jne, 2)) { patch_bytes(SINGLE_INSTANCE_JNE, jmp, 2); logf("multiple instances allowed"); }
    }
    logf("installed");
}

// ---------------------------------------------------------------- player name
// USER\network.dat holds the network player name (0x46 bytes) + "FCRC" + CRC.
// Every start picks a random star of the 1998 era. A name typed in the game browser holds for that
// session only (the game saves it, the next start replaces it). The last pick is remembered in
// USER/fifa98net.ini so the next start picks a different one.

#define NAME_SIZE   0x46
#define CRC_TABLE   ((const uint16_t *)0x0055D0F0)   // the game's CRC16 table (static data)

static const char *const STARS[] = {
    "Ronaldo", "Zinedine Zidane", "Dennis Bergkamp", "Gabriel Batistuta", "Alessandro Del Piero",
    "Alan Shearer", "Michael Owen", "David Beckham", "Patrick Kluivert", "Edgar Davids",
    "Clarence Seedorf", "Marc Overmars", "Paolo Maldini", "Roberto Baggio", "Christian Vieri",
    "Raul", "Fernando Hierro", "Luis Figo", "Rivaldo", "Roberto Carlos", "Romario", "Bebeto",
    "Jurgen Klinsmann", "Oliver Bierhoff", "Lothar Matthaus", "Brian Laudrup", "Michael Laudrup",
    "Peter Schmeichel", "Davor Suker", "Zvonimir Boban", "Gheorghe Hagi", "Marcelo Salas",
    "Ivan Zamorano", "Jay-Jay Okocha", "Nwankwo Kanu", "Carlos Valderrama", "Jose Luis Chilavert",
    "Hidetoshi Nakata", "Hristo Stoichkov", "Lilian Thuram", "Marcel Desailly", "Didier Deschamps",
    "Emmanuel Petit", "Thierry Henry", "George Weah", "Pavel Nedved", "Andriy Shevchenko",
    "Henrik Larsson", "Jorge Campos", "Ariel Ortega", "Hernan Crespo", "Jari Litmanen",
    "Gianfranco Zola", "Ryan Giggs", "Paul Scholes", "Jaap Stam", "Edwin van der Sar",
    "Frank de Boer", "Ronald de Boer", "Phillip Cocu", "Cafu", "Denilson", "Fabien Barthez",
    "Youri Djorkaeff", "Alessandro Nesta", "Fabio Cannavaro", "Kasey Keller", "Cobi Jones",
};

static uint32_t name_crc(const uint8_t *p, int n)
{
    uint32_t c = 0xFBEA;
    while (n--) c = (c >> 8) ^ CRC_TABLE[(c ^ *p++) & 0xFF];
    return c;
}

// a file of the game folder; when running from FIFA98.exe, USER\... is in My Games\FIFA 98
static void game_path(char *out, size_t n, const char *rel)
{
    char saves[MAX_PATH];
    if (!_strnicmp(rel, "USER\\", 5) && GetEnvironmentVariableA("FIFA98_SAVES", saves, sizeof saves)) {
        snprintf(out, n, "%s\\%s", saves, rel + 5);
        return;
    }
    char exe[MAX_PATH]; GetModuleFileNameA(NULL, exe, sizeof exe);
    char *slash = strrchr(exe, '\\'); if (slash) slash[1] = 0;
    snprintf(out, n, "%s%s", exe, rel);
}

// "Name" or "Name 3" (the game numbers duplicates)
static int same_or_numbered(const char *name, const char *base)
{
    size_t n = strlen(base);
    if (!n || strncmp(name, base, n)) return 0;
    if (!name[n]) return 1;
    if (name[n] != ' ' || !name[n + 1]) return 0;
    for (const char *p = name + n + 1; *p; p++) if (*p < '0' || *p > '9') return 0;
    return 1;
}

static char g_auto_name[NAME_SIZE];             // the name we chose (star or Steam name), not typed

static void save_player_name(const char *name)   // USER\network.dat, read by the game
{
    char dat[MAX_PATH]; game_path(dat, sizeof dat, "USER\\network.dat");
    uint8_t buf[NAME_SIZE + 8] = { 0 };
    strncpy((char *)buf, name, NAME_SIZE - 1);
    memcpy(buf + NAME_SIZE, "FCRC", 4);
    uint32_t crc = name_crc(buf, NAME_SIZE);
    memcpy(buf + NAME_SIZE + 4, &crc, 4);
    FILE *f = fopen(dat, "wb");
    if (f) { fwrite(buf, 1, sizeof buf, f); fclose(f); }
}

#define NAME_MAX_CHARS  20
static int game_name(const WCHAR *w, int n, char *a);
static int g_name_given;                         // -name on the command line: that name for this session
static char g_given_name[NAME_MAX_CHARS + 1];

static void choose_player_name(void)
{
    char dat[MAX_PATH], ini[MAX_PATH], gen[NAME_SIZE] = "";
    game_path(dat, sizeof dat, "USER\\network.dat");
    game_path(ini, sizeof ini, "USER\\fifa98net.ini");
    GetPrivateProfileStringA("player", "generated_name", "", gen, sizeof gen, ini);

    uint8_t buf[NAME_SIZE + 8] = { 0 };
    char name[NAME_SIZE + 1] = "";
    FILE *f = fopen(dat, "rb");
    if (f) {
        if (fread(buf, 1, sizeof buf, f) == sizeof buf && !memcmp(buf + NAME_SIZE, "FCRC", 4) &&
            *(uint32_t *)(buf + NAME_SIZE + 4) == name_crc(buf, NAME_SIZE))
            memcpy(name, buf, NAME_SIZE);
        else logf("network.dat: missing or bad checksum");
        fclose(f);
    }
    (void)same_or_numbered;


    {   // -name <name> (FIFA98_NAME): that name for this session
        WCHAR w[128]; char a[NAME_MAX_CHARS + 1];
        DWORD wn = GetEnvironmentVariableW(L"FIFA98_NAME", w, 128);
        if (wn && wn < 128 && game_name(w, (int)wn, a)) {
            save_player_name(a);
            g_auto_name[0] = 0; g_name_given = 1;
            snprintf(g_given_name, sizeof g_given_name, "%s", a);
            logf("player name \"%s\" (command line)", a);
            return;
        }
    }

    LARGE_INTEGER t; QueryPerformanceCounter(&t);
    uint32_t r = (uint32_t)t.QuadPart * 2654435761u ^ GetCurrentProcessId();
    const int n = sizeof STARS / sizeof STARS[0];
    const char *pick = STARS[r % n];
    if (!strcmp(pick, gen)) pick = STARS[(r + 1) % n];

    save_player_name(pick);
    snprintf(g_auto_name, sizeof g_auto_name, "%s", pick);
    WritePrivateProfileStringA("player", "generated_name", pick, ini);
    logf("player name \"%s\" (random star; was \"%s\")", pick, name);
}

// With Steam the player name is the Steam name instead of the random star (called once, when the
// network menu opens and Steam is ready). A name the player typed is kept. The game font knows
// Windows-1252 only: other characters are left out.
#define PLAYER_NAME     ((char *)0x005E8F38)

// a name the game font can show: Windows-1252 characters only, single spaces, at most 20 characters
static int game_name(const WCHAR *w, int n, char *a)
{
    int k = 0;
    for (int i = 0; i < n && w[i] && k < NAME_MAX_CHARS; i++) {
        char c; BOOL bad = FALSE;
        if (WideCharToMultiByte(1252, WC_NO_BEST_FIT_CHARS, &w[i], 1, &c, 1, NULL, &bad) == 1 && !bad && (unsigned char)c >= 32 && c != 127)
            if (c != ' ' || (k && a[k - 1] != ' ')) a[k++] = c;
    }
    while (k && a[k - 1] == ' ') k--;
    a[k] = 0;
    return k;
}


void use_steam_name(void)
{
    const char *u8 = st.PersonaName(st.friends);
    if (!u8 || !*u8) return;
    if (g_name_given) { logf("player name: \"%s\" from the command line kept (not the Steam name)", g_given_name); return; }
    if (PLAYER_NAME[0] && strcmp(PLAYER_NAME, g_auto_name)) { logf("player name: typed name \"%s\" kept", PLAYER_NAME); return; }
    WCHAR w[128]; char a[NAME_MAX_CHARS + 1];
    int n = MultiByteToWideChar(CP_UTF8, 0, u8, -1, w, 128);
    int k = game_name(w, n, a);
    if (!k) { logf("player name: Steam name \"%s\" has no usable characters, keeping \"%s\"", u8, PLAYER_NAME); return; }
    memset(PLAYER_NAME, 0, NAME_SIZE);
    memcpy(PLAYER_NAME, a, k);
    save_player_name(a);
    snprintf(g_auto_name, sizeof g_auto_name, "%s", a);
    logf("player name \"%s\" (Steam name)", a);
}

#include "vfs.c"

// Logs access violations (EIP, registers, stack) to fifa98net.log; does not handle them.
static const char *modoff(uintptr_t a)
{
    static char buf[4][80]; static int k; char *b = buf[k++ & 3];
    HMODULE m; char p[MAX_PATH];
    if (GetModuleHandleExA(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT, (LPCSTR)a, &m) && GetModuleFileNameA(m, p, sizeof p))
        snprintf(b, 80, "%s+%lX", strrchr(p, '\\') ? strrchr(p, '\\') + 1 : p, (unsigned long)(a - (uintptr_t)m));
    else snprintf(b, 80, "%08lX", (unsigned long)a);
    return b;
}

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
    logf("  at %s", modoff(c->Eip));
    uint32_t *sp = (uint32_t *)c->Esp;
    for (int i = 0; i < 64; i++) if (!IsBadReadPtr(sp + i, 4)) { const char *s = modoff(sp[i]); if (strchr(s, '+') && !strstr(s, "ntdll")) logf("  stack+%02X: %s", i * 4, s); }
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
        // always in Documents\My Games\FIFA 98\logs (FIFA98.exe passes it; fifartwc.exe on its own: same place)
        const char *file = GetLastError() == ERROR_ALREADY_EXISTS ? "fifa98net-2.log" : "fifa98net.log";
        char logs[MAX_PATH] = "", logname[MAX_PATH];
        if (!GetEnvironmentVariableA("FIFA98_SAVES", g_saves_dir, sizeof g_saves_dir)) {
            char docs[MAX_PATH];
            if (SHGetFolderPathA(NULL, CSIDL_PERSONAL | CSIDL_FLAG_CREATE, NULL, 0, docs) == S_OK)
                snprintf(g_saves_dir, sizeof g_saves_dir, "%s\\My Games\\FIFA 98", docs);
        }
        if (!GetEnvironmentVariableA("FIFA98_LOGS", logs, sizeof logs)) {
            char docs[MAX_PATH];
            if (SHGetFolderPathA(NULL, CSIDL_PERSONAL | CSIDL_FLAG_CREATE, NULL, 0, docs) == S_OK) {
                snprintf(logs, sizeof logs, "%s\\My Games", docs); CreateDirectoryA(logs, NULL);
                snprintf(logs, sizeof logs, "%s\\My Games\\FIFA 98", docs); CreateDirectoryA(logs, NULL);
                snprintf(logs, sizeof logs, "%s\\My Games\\FIFA 98\\logs", docs);
            }
        }
        if (logs[0]) { CreateDirectoryA(logs, NULL); snprintf(logname, sizeof logname, "%s\\%s", logs, file); }
        else game_path(logname, sizeof logname, file);              // no Documents folder: next to the exe
        g_log = fopen(logname, "w");
        (void)mx;
        logf("fifa98net loaded");
        AddVectoredExceptionHandler(1, crash_logger);
        vfs_init();
        { char tv[16]; if (GetEnvironmentVariableA("FIFA98_TRACE", tv, sizeof tv)) g_trace = atoi(tv); }   // packet trace length (debug)
        // random node id for this game instance (never the broadcast address)
        LARGE_INTEGER t; QueryPerformanceCounter(&t);
        uint32_t seed = (uint32_t)t.QuadPart ^ GetCurrentProcessId() * 2654435761u ^ GetTickCount();
        for (int i = 0; i < 6; i++) { seed = seed * 1103515245u + 12345u; g_node[i] = (uint8_t)(seed >> 16); }
        g_node[0] = (g_node[0] & 0xFE) | 0x02;   // locally administered, never all-FF
        install();
        quiet_install();
        choose_player_name();
        auto_init();
        if (g_auto.kind != AUTO_OFF) CloseHandle(CreateThread(NULL, 0, auto_intro_thread, NULL, 0, NULL));
    }
    return TRUE;
}
