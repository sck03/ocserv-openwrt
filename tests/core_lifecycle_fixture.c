/* Execute initialization and cleanup from the patched upstream library. */
#include <assert.h>
#include <stddef.h>
#include <stdio.h>
#define DEFAULT_EXTERNAL_BROWSER "open"
struct openconnect_info {
    int need_poll_cmd_fd, cmd_fd, cmd_fd_write;
    const char *external_browser;
};
static int closed[2], count;
static void closesocket(int fd) { assert(count < 2); closed[count++] = fd; }
static void initialize(struct openconnect_info *vpninfo) {
    /* @COMMAND_INIT@ */
    /* @BROWSER_INIT@ */
}
static void cleanup(struct openconnect_info *vpninfo) {
    /* @COMMAND_FREE@ */
}
int main(void) {
    struct openconnect_info info = {0};
    initialize(&info);
    assert(info.external_browser == NULL);
    cleanup(&info); /* No pipe, or pipe setup failed: stdin remains open. */
    assert(count == 0);
    info.cmd_fd = 40; info.cmd_fd_write = 41;
    cleanup(&info);
    assert(count == 2 && closed[0] == 40 && closed[1] == 41);
    puts("Core lifecycle: implicit browser disabled; command descriptors owned correctly");
    return 0;
}
