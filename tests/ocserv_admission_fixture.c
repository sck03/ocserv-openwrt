#include <assert.h>
#include <stddef.h>
#include <stdio.h>

#define EV_P_ struct ev_loop *loop,
#define GETRCONFIG(s) (&(s)->config)
#define LOG_DEBUG 0
#define LOG_INFO 1
#define mslog(...) ((void)0)
typedef double ev_tstamp;
typedef struct { int active; } ev_io;
typedef struct { double repeat; int active; } ev_timer;
struct listener_st { ev_io io; ev_timer resume_accept; };
typedef struct {
    struct { unsigned int max_clients, rate_limit_ms; } config;
    struct { unsigned int active_clients; } stats;
    struct { struct { char sun_path[8]; } secmod_addr; } sec_mod_instances[1];
} main_server_st;
struct ev_loop { main_server_st *server; };
static void *ev_userdata(struct ev_loop *loop) { return loop->server; }
static void ev_timer_stop(struct ev_loop *loop, ev_timer *w) { w->active = 0; }
static void ev_timer_again(struct ev_loop *loop, ev_timer *w) { w->active = 1; }
static void ev_io_start(struct ev_loop *loop, ev_io *w) { w->active = 1; }
static void ev_io_stop(struct ev_loop *loop, ev_io *w) { w->active = 0; }
static int sockdiag_query_unix_domain_socket_queue_length(const char *p, int *r, int *w) { return -1; }
static unsigned int packets;
static void forward_udp_to_owner(main_server_st *s, struct listener_st *l) { packets++; }

/* @RESUME@ */

static void listener_tail(struct ev_loop *loop, main_server_st *s, struct listener_st *ltmp, int udp)
{
    if (udp) {
/* @ADMISSION_TAIL@ */

int main(void)
{
    unsigned int checks = 0;
    for (unsigned int limit = 1; limit <= 4096; limit++) {
        main_server_st server = {0};
        struct ev_loop loop = { &server };
        struct listener_st listener = {0};
        server.config.max_clients = limit;
        server.config.rate_limit_ms = 100;
        server.stats.active_clients = limit - 1;
        listener_tail(&loop, &server, &listener, 0);
        assert(listener.resume_accept.active && !listener.io.active);
        resume_accept_cb(&loop, &listener.resume_accept, 0);
        assert(listener.io.active && !listener.resume_accept.active);
        server.stats.active_clients = limit;
        listener_tail(&loop, &server, &listener, 0);
        resume_accept_cb(&loop, &listener.resume_accept, 0);
        assert(!listener.io.active && listener.resume_accept.active);
        listener.io.active = 1;
        listener.resume_accept.active = 0;
        listener_tail(&loop, &server, &listener, 1);
        assert(listener.io.active && !listener.resume_accept.active);
        checks += 3;
    }
    main_server_st server = {0};
    struct ev_loop loop = { &server };
    struct listener_st listener = {0};
    server.config.rate_limit_ms = 100;
    server.stats.active_clients = 10000;
    listener_tail(&loop, &server, &listener, 0);
    resume_accept_cb(&loop, &listener.resume_accept, 0);
    assert(listener.io.active && !listener.resume_accept.active);
    assert(packets == 4096);
    printf("ocserv admission: %u capacity, rate-limit and DTLS checks passed\n", checks + 1);
    return 0;
}
