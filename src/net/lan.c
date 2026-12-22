#include "net/lan.h"

#include <SDL3/SDL.h>
#include <arpa/inet.h>
#include <errno.h>
#include <fcntl.h>
#include <ifaddrs.h>
#include <net/if.h>
#include <netinet/in.h>
#include <poll.h>
#include <string.h>
#include <sys/socket.h>
#include <unistd.h>

#define LAN_PORT 47123
#define LAN_MAGIC 0x4E574C4Eu /* "NWLN" */
#define LAN_VERSION 1
enum { PKT_HELLO = 1, PKT_STATE = 2 };

typedef struct Packet {
    uint32_t magic;
    uint8_t version, type;
    uint16_t size;
    uint32_t id, seq;
    NwLanState state;
} Packet;

static struct {
    SDL_Mutex *lock;
    SDL_Thread *thread;
    SDL_AtomicInt enabled; /* the thread runs while this is 1 */
    NwLanState local, remote;
    bool have_local, connected;
    Uint64 remote_time;
    struct sockaddr_in peer;
    uint32_t my_id, peer_id;
    unsigned rx, tx;
    char error[80];
} net;

static void broadcast_hello(int fd, uint32_t seq)
{
    Packet p = { LAN_MAGIC, LAN_VERSION, PKT_HELLO, sizeof(p), net.my_id, seq, { 0 } };
    struct sockaddr_in to = { 0 };
    to.sin_family = AF_INET;
    to.sin_port = htons(LAN_PORT);
    struct ifaddrs *list = NULL;
    bool sent = false;
    if (getifaddrs(&list) == 0) {
        for (struct ifaddrs *a = list; a; a = a->ifa_next) {
            if (!a->ifa_addr || a->ifa_addr->sa_family != AF_INET || !(a->ifa_flags & IFF_UP) ||
                !(a->ifa_flags & IFF_BROADCAST) || (a->ifa_flags & IFF_LOOPBACK) || !a->ifa_broadaddr) {
                continue;
            }
            to.sin_addr = ((struct sockaddr_in *)a->ifa_broadaddr)->sin_addr;
            sendto(fd, &p, sizeof(p), 0, (struct sockaddr *)&to, sizeof(to));
            sent = true;
        }
        freeifaddrs(list);
    }
    if (!sent) {
        to.sin_addr.s_addr = htonl(INADDR_BROADCAST);
        sendto(fd, &p, sizeof(p), 0, (struct sockaddr *)&to, sizeof(to));
    }
}

static void receive_all(int fd)
{
    for (;;) {
        Packet p;
        struct sockaddr_in from;
        socklen_t length = sizeof(from);
        ssize_t n = recvfrom(fd, &p, sizeof(p), 0, (struct sockaddr *)&from, &length);
        if (n < 0) return;
        if ((size_t)n != sizeof(p) || p.magic != LAN_MAGIC || p.version != LAN_VERSION || p.id == net.my_id) continue;
        SDL_LockMutex(net.lock);
        if (p.type == PKT_HELLO && !net.connected) {
            net.peer = from;
            net.peer.sin_port = htons(LAN_PORT);
            net.peer_id = p.id;
            net.connected = true;
            net.remote_time = SDL_GetTicks();
            net.rx = net.tx = 0;
        } else if (net.connected && p.id == net.peer_id) {
            net.remote_time = SDL_GetTicks();
            net.rx++;
            if (p.type == PKT_STATE) net.remote = p.state;
        }
        SDL_UnlockMutex(net.lock);
    }
}

static int lan_thread(void *unused)
{
    (void)unused;
    int fd = socket(AF_INET, SOCK_DGRAM, 0);
    if (fd < 0) {
        SDL_snprintf(net.error, sizeof(net.error), "no socket (%d)", errno);
        return 1;
    }
    int on = 1;
    setsockopt(fd, SOL_SOCKET, SO_REUSEADDR, &on, sizeof(on));
    setsockopt(fd, SOL_SOCKET, SO_BROADCAST, &on, sizeof(on));
    fcntl(fd, F_SETFL, fcntl(fd, F_GETFL, 0) | O_NONBLOCK);
    struct sockaddr_in any = { 0 };
    any.sin_family = AF_INET;
    any.sin_port = htons(LAN_PORT);
    any.sin_addr.s_addr = htonl(INADDR_ANY);
    if (bind(fd, (struct sockaddr *)&any, sizeof(any)) != 0) {
        SDL_snprintf(net.error, sizeof(net.error), "cannot listen (%d)", errno);
        close(fd);
        return 1;
    }
    net.error[0] = 0;
    Uint64 last_hello = 0, last_state = 0;
    uint32_t seq = 0;
    while (SDL_GetAtomicInt(&net.enabled)) {
        struct pollfd pfd = { fd, POLLIN, 0 };
        poll(&pfd, 1, 20);
        receive_all(fd);
        Uint64 now = SDL_GetTicks();
        SDL_LockMutex(net.lock);
        bool connected = net.connected;
        if (connected && now - net.remote_time > 3000) { /* the other phone went quiet */
            net.connected = connected = false;
            net.remote.valid = 0;
        }
        struct sockaddr_in peer = net.peer;
        Packet p = { LAN_MAGIC, LAN_VERSION, PKT_STATE, sizeof(p), net.my_id, ++seq, net.have_local ? net.local : (NwLanState){ 0 } };
        SDL_UnlockMutex(net.lock);
        if (!connected && now - last_hello >= 1000) {
            broadcast_hello(fd, seq);
            last_hello = now;
        } else if (connected && now - last_state >= 50) {
            if (sendto(fd, &p, sizeof(p), 0, (struct sockaddr *)&peer, sizeof(peer)) == (ssize_t)sizeof(p)) net.tx++;
            last_state = now;
            if (now - last_hello >= 1000) { /* keep saying hello so a restarted peer finds us */
                broadcast_hello(fd, seq);
                last_hello = now;
            }
        }
    }
    close(fd);
    SDL_LockMutex(net.lock);
    net.connected = false;
    net.remote.valid = 0;
    SDL_UnlockMutex(net.lock);
    return 0;
}

void nw_lan_set_enabled(bool want)
{
    if (!net.lock) {
        net.lock = SDL_CreateMutex();
        net.my_id = (uint32_t)SDL_GetTicksNS() ^ 0x9E3779B9u;
    }
    if (want && !SDL_GetAtomicInt(&net.enabled)) {
        SDL_SetAtomicInt(&net.enabled, 1);
        net.thread = SDL_CreateThread(lan_thread, "lan", NULL);
    } else if (!want && SDL_GetAtomicInt(&net.enabled)) {
        SDL_SetAtomicInt(&net.enabled, 0);
        if (net.thread) SDL_WaitThread(net.thread, NULL);
        net.thread = NULL;
    }
}

bool nw_lan_enabled(void) { return SDL_GetAtomicInt(&net.enabled) != 0; }

void nw_lan_publish(const NwLanState *state)
{
    if (!net.lock) return;
    SDL_LockMutex(net.lock);
    net.local = *state;
    net.have_local = true;
    SDL_UnlockMutex(net.lock);
}

bool nw_lan_remote(NwLanState *out, float *age_ms)
{
    if (!net.lock) return false;
    SDL_LockMutex(net.lock);
    bool ok = net.connected && net.remote.valid;
    float age = (float)(SDL_GetTicks() - net.remote_time);
    if (ok && age < 1000.0f) {
        *out = net.remote;
        if (age_ms) *age_ms = age;
    } else {
        ok = false;
    }
    SDL_UnlockMutex(net.lock);
    return ok;
}

void nw_lan_status(char *text, size_t size)
{
    if (!net.lock || !nw_lan_enabled()) {
        SDL_snprintf(text, size, "LAN off");
        return;
    }
    SDL_LockMutex(net.lock);
    if (net.error[0]) {
        SDL_snprintf(text, size, "LAN error: %s", net.error);
    } else if (!net.connected) {
        SDL_snprintf(text, size, "LAN: searching this Wi-Fi for another player...");
    } else {
        char ip[32];
        inet_ntop(AF_INET, &net.peer.sin_addr, ip, sizeof(ip));
        if (net.remote.valid) {
            SDL_snprintf(text, size, "LAN: player 2 at %s   level %d   pos %.0f %.0f %.0f   %u in, %u out", ip,
                         (int)net.remote.level, net.remote.pos[0], net.remote.pos[1], net.remote.pos[2], net.rx, net.tx);
        } else {
            SDL_snprintf(text, size, "LAN: connected to %s (the other player is not in a level yet)", ip);
        }
    }
    SDL_UnlockMutex(net.lock);
}
