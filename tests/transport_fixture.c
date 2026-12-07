/* Runs actual patched OpenConnect functions with deterministic socket/command I/O. */
#ifdef _WIN32
#include <winsock2.h>
#include <ws2tcpip.h>
#undef _WIN32
#else
#include <sys/socket.h>
#include <sys/select.h>
#include <netinet/in.h>
#include <unistd.h>
#endif
#include <assert.h>
#include <errno.h>
#include <limits.h>
#include <stdlib.h>
#include <string.h>
#include <stdio.h>
#define _(s) s
#define PRG_ERR 0
#define PRG_INFO 1
#define PRG_DEBUG 2
#define PRG_TRACE 3
#define DTLS_DISABLED 0
#define NO_DELAY_CLOSE 0
#define DELAY_CLOSE_IMMEDIATE_CALLBACK 1
#define OC_CMD_CANCEL 1
struct openconnect_info;
struct protocol {
    int (*tcp_mainloop)(struct openconnect_info *,int *,int);
    int (*udp_mainloop)(struct openconnect_info *,int *,int);
    void (*udp_close)(struct openconnect_info *);
    void (*vpn_close_session)(struct openconnect_info *,const char *);
};
struct openconnect_info {
    struct sockaddr *peer_addr, *dtls_addr;
    socklen_t peer_addrlen;
    int dtls_tos_proto, dtls_tos_optname, dtls_pass_tos, dtls_local_port, dtls_attempt_period;
    struct { int mtu; } ip_info;
    int max_qlen;
    void (*protect_socket)(void *,int); void *cbdata;
    int reconnect_timeout, reconnect_interval, cmd_fd, tun_fd, dtls_fd, ssl_fd;
    int need_poll_cmd_fd, got_cancel_cmd, got_pause_cmd, cancel_type, dtls_state;
    int delay_close, new_dtls_started, _select_nfds;
    fd_set _select_rfds, _select_wfds, _select_efds;
    const char *quit_reason, *delay_tunnel_reason;
    struct protocol *proto;
    int incoming_queue;
};
struct pkt { int unused; };
static int socket_calls, connect_length, socket_family, bind_family;
static int tcp_calls, udp_calls, shutdown_calls, setup_calls, scenario, pending_cancel;
static int fake_socket(int family,int kind,int protocol) { socket_calls++; socket_family=family; return 42; }
static int fake_connect(int fd,const struct sockaddr *addr,socklen_t length) { connect_length=length; return 0; }
static int fake_bind(int fd,const struct sockaddr *addr,socklen_t length) { bind_family=addr->sa_family; return 0; }
static int fake_setsockopt(int fd,int level,int opt,const void *value,socklen_t length) { return 0; }
static int fake_getsockopt(int fd,int level,int opt,void *value,socklen_t *length) { return 0; }
static int fake_close(int fd) { return 0; }
static int fake_select(int n,fd_set *r,fd_set *w,fd_set *e,struct timeval *t) { assert(!"unexpected wait"); return -1; }
#define socket fake_socket
#define connect fake_connect
#define bind fake_bind
#define setsockopt fake_setsockopt
#define getsockopt fake_getsockopt
#define closesocket fake_close
#define select fake_select
#define vpn_perror(...) ((void)0)
#define vpn_progress(...) ((void)0)
#define set_fd_cloexec(fd) ((void)0)
#define monitor_fd_new(...) ((void)0)
#define monitor_read_fd(...) ((void)0)
#define unmonitor_fd(...) ((void)0)
static int set_sock_nonblock(int fd) { return 0; }
static int tun_is_up(struct openconnect_info *v) { return v->tun_fd >= 0; }
static int setup_tun_device(struct openconnect_info *v) { setup_calls++; v->tun_fd=1; return 0; }
static void poll_cmd_fd(struct openconnect_info *v,int timeout) { if(pending_cancel) v->got_cancel_cmd=1; }
static void openconnect_close_https(struct openconnect_info *v,int final) { v->ssl_fd=-1; }
static int tun_mainloop(struct openconnect_info *v,int *timeout,int ready,int work) { return 0; }
static struct pkt *dequeue_packet(int *queue) { return NULL; }
static void free_pkt(struct openconnect_info *v,struct pkt *p) { free(p); }
static void os_shutdown_tun(struct openconnect_info *v) { shutdown_calls++; v->tun_fd=-1; }
static void close_udp(struct openconnect_info *v) { v->dtls_fd=-1; }
static int tcp(struct openconnect_info *v,int *timeout,int ready) {
    tcp_calls++;
    if (scenario==1) { free(v->peer_addr); v->peer_addr=NULL; v->peer_addrlen=0; v->got_pause_cmd=1; }
    else v->ssl_fd=7;
    return 1;
}
static int udp(struct openconnect_info *v,int *timeout,int ready) {
    udp_calls++; assert(v->ssl_fd==7); v->quit_reason="done"; return 1;
}
/* @UDP_FUNCTIONS@ */
/* @MAINLOOP_FUNCTION@ */
int main(void) {
    struct openconnect_info v={0};
    assert(udp_connect(&v)==-EINVAL && socket_calls==0);
    assert(udp_sockaddr(&v,10443)==-EINVAL && v.dtls_addr==NULL);
    struct sockaddr_in peer={0}; peer.sin_family=AF_INET;
    v.peer_addr=(void *)&peer; v.peer_addrlen=sizeof(peer);
    assert(udp_sockaddr(&v,10443)==0);
    v.peer_addr=NULL; v.peer_addrlen=0; /* failed DDNS reconnect */
    v.dtls_local_port=10444;
    assert(udp_connect(&v)==42 && socket_family==AF_INET && bind_family==AF_INET && connect_length==sizeof(peer));
    assert(udp_sockaddr(&v,10443)==-EINVAL && v.dtls_addr==NULL);
    struct sockaddr_in6 peer6={0}; peer6.sin6_family=AF_INET6;
    v.peer_addr=(void *)&peer6; v.peer_addrlen=sizeof(peer6);
    assert(udp_sockaddr(&v,10443)==0);
    v.peer_addr=(void *)&peer; v.peer_addrlen=sizeof(peer); /* TCP changed family */
    assert(udp_connect(&v)==42 && socket_family==AF_INET6 && bind_family==AF_INET6 && connect_length==sizeof(peer6));
    free(v.dtls_addr);
    memset(&v,0,sizeof(v));
    struct protocol proto={tcp,udp,close_udp,NULL};
    v.proto=&proto; v.tun_fd=1; v.cmd_fd=1; v.dtls_state=1; v.need_poll_cmd_fd=0; v.cancel_type=OC_CMD_CANCEL;
    pending_cancel=1;
    assert(openconnect_mainloop(&v,10,1)==-EINTR);
    assert(tcp_calls==0 && udp_calls==0 && setup_calls==0 && shutdown_calls==1);
    pending_cancel=0; v.quit_reason=NULL; v.tun_fd=1; scenario=1;
    v.peer_addr=malloc(sizeof(peer)); memcpy(v.peer_addr,&peer,sizeof(peer)); v.peer_addrlen=sizeof(peer);
    assert(openconnect_mainloop(&v,10,1)==0);
    assert(tcp_calls==1 && udp_calls==0 && !v.peer_addr && shutdown_calls==1);
    scenario=0;
    assert(openconnect_mainloop(&v,10,1)<0);
    assert(tcp_calls==2 && udp_calls==1 && shutdown_calls==2);
    puts("Transport regression: null peer, endpoint family, cancel before I/O, reconnect pause/resume passed");
    return 0;
}
