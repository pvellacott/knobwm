#include "../src/ipc.c"

#include <assert.h>
#include <stdlib.h>

static const char *path = "build/ipc-test.sock";

/* Run one round of the event loop's IPC handling. */
static bool pump(void) {
    struct pollfd fds[IPC_MAX_FDS];
    size_t count = ipc_poll_fds(fds);
    assert(poll(fds, count, 200) >= 0);
    return ipc_dispatch(fds, count);
}

static int connect_client(void) {
    int fd = socket(AF_UNIX, SOCK_STREAM, 0);
    struct sockaddr_un address = {.sun_family = AF_UNIX};
    strcpy(address.sun_path, path);
    assert(fd != -1 && connect(fd, (struct sockaddr *)&address, sizeof address) == 0);
    size_t before = client_count;
    pump();
    assert(client_count == before + 1);
    return fd;
}

static void send_text(int fd, const char *text) {
    assert(send(fd, text, strlen(text), MSG_NOSIGNAL) == (ssize_t)strlen(text));
}

/* The next line from knobwm, or "" if nothing arrives. */
static const char *receive_line(int fd) {
    static char line[STATUS_MAX + 1];
    struct pollfd readable = {.fd = fd, .events = POLLIN};
    if (poll(&readable, 1, 200) != 1) {
        return "";
    }
    ssize_t length = recv(fd, line, sizeof line - 1, 0);
    assert(length >= 0);
    line[length] = '\0';
    return line;
}

int main(void) {
    /* A socket file left behind by a crashed run is replaced. */
    int stale = socket(AF_UNIX, SOCK_STREAM, 0);
    struct sockaddr_un address = {.sun_family = AF_UNIX};
    strcpy(address.sun_path, path);
    unlink(path);
    assert(bind(stale, (struct sockaddr *)&address, sizeof address) == 0);
    close(stale);
    assert(access(path, F_OK) == 0);
    assert(ipc_start(path));
    ipc_stop();
    assert(access(path, F_OK) == -1); /* Stopping removes the socket file. */
    assert(ipc_start(path));

    int bar = connect_client();
    assert(strcmp(receive_line(bar), "") == 0); /* Nothing published yet. */

    struct ipc_status status = {.workspace = 2, .occupied = {[0] = true, [1] = true, [4] = true}};
    ipc_publish(&status);
    assert(strcmp(receive_line(bar),
        "{\"workspace\":2,\"occupied\":[1,2,5],\"fullscreen\":false}\n") == 0);
    ipc_publish(&status); /* Unchanged: not sent again. */
    assert(strcmp(receive_line(bar), "") == 0);

    status.fullscreen = true;
    status.occupied[1] = false;
    ipc_publish(&status);
    assert(strcmp(receive_line(bar),
        "{\"workspace\":2,\"occupied\":[1,5],\"fullscreen\":true}\n") == 0);

    /* A late client gets the current status straight away. */
    int late = connect_client();
    assert(strcmp(receive_line(late),
        "{\"workspace\":2,\"occupied\":[1,5],\"fullscreen\":true}\n") == 0);
    struct ipc_status empty = {.workspace = 9};
    ipc_publish(&empty);
    assert(strcmp(receive_line(late), "{\"workspace\":9,\"occupied\":[],\"fullscreen\":false}\n") == 0);
    assert(strcmp(receive_line(bar), "{\"workspace\":9,\"occupied\":[],\"fullscreen\":false}\n") == 0);

    /* Commands may arrive split across reads; only valid ones are kept. */
    puts("Checking invalid IPC commands; the following diagnostics are expected:");
    assert(fflush(stdout) == 0);
    send_text(bar, "works");
    assert(!pump());
    send_text(bar, "pace 3\n");
    assert(pump());
    assert(ipc_take_workspace() == 3);
    assert(ipc_take_workspace() == 0);
    send_text(bar, "workspace 0\nworkspace 10\nworkspace 4 now\nfocus 1\n\n");
    assert(!pump());
    send_text(late, "workspace 1\nworkspace 7\n");
    assert(pump());
    assert(ipc_take_workspace() == 7); /* The latest request wins. */

    /* A line too long to be a command drops the client. */
    char flood[COMMAND_MAX];
    memset(flood, 'x', sizeof flood);
    assert(send(late, flood, sizeof flood, MSG_NOSIGNAL) == (ssize_t)sizeof flood);
    pump();
    assert(client_count == 1);
    close(late);

    /* Disconnected clients are removed. */
    close(bar);
    pump();
    assert(client_count == 0);

    ipc_stop();
    assert(access(path, F_OK) == -1);
    puts("ipc tests passed");
    return 0;
}
