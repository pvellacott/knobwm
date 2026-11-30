#define _POSIX_C_SOURCE 200809L
#include "ipc.h"

#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/un.h>
#include <unistd.h>

#define COMMAND_MAX 64 /* Longest line a client may send. */
#define STATUS_MAX 128 /* Fits every workspace occupied, with room to spare. */

struct client {
    int fd;
    char buffer[COMMAND_MAX];
    size_t length;
};

static int listen_fd = -1;
static char socket_path[sizeof ((struct sockaddr_un *)0)->sun_path];
static struct client clients[IPC_MAX_CLIENTS];
static size_t client_count;
static char status_line[STATUS_MAX];
static size_t status_length; /* 0 until the first publish. */
static unsigned int requested_workspace;

static bool make_nonblocking(int fd) {
    return fcntl(fd, F_SETFL, O_NONBLOCK) != -1 && fcntl(fd, F_SETFD, FD_CLOEXEC) != -1;
}

bool ipc_start(const char *path) {
    struct sockaddr_un address = {.sun_family = AF_UNIX};
    if (strlen(path) >= sizeof address.sun_path) {
        fprintf(stderr, "knobwm: IPC disabled: socket path too long: %s\n", path);
        return false;
    }
    strcpy(address.sun_path, path);

    listen_fd = socket(AF_UNIX, SOCK_STREAM, 0);
    if (listen_fd == -1 || !make_nonblocking(listen_fd)) {
        goto fail;
    }
    /* River allows one window manager per display, so an existing socket is stale. */
    unlink(path);
    if (bind(listen_fd, (struct sockaddr *)&address, sizeof address) == -1 ||
        listen(listen_fd, 4) == -1) {
        goto fail;
    }
    strcpy(socket_path, path);
    return true;

fail:
    perror("knobwm: IPC disabled");
    if (listen_fd != -1) {
        close(listen_fd);
        listen_fd = -1;
    }
    return false;
}

static void remove_client(size_t index) {
    close(clients[index].fd);
    clients[index] = clients[--client_count];
}

void ipc_stop(void) {
    while (client_count > 0) {
        remove_client(client_count - 1);
    }
    if (listen_fd != -1) {
        close(listen_fd);
        unlink(socket_path);
        listen_fd = -1;
    }
}

/* Status lines are tiny, so a client that can't take one whole has stopped reading. */
static bool send_status(int fd) {
    return send(fd, status_line, status_length, MSG_NOSIGNAL) == (ssize_t)status_length;
}

static void accept_clients(void) {
    int fd;
    while ((fd = accept(listen_fd, NULL, NULL)) != -1) {
        if (client_count == IPC_MAX_CLIENTS || !make_nonblocking(fd) ||
            (status_length > 0 && !send_status(fd))) {
            close(fd);
            continue;
        }
        clients[client_count++] = (struct client){.fd = fd};
    }
}

static void handle_command(const char *command) {
    unsigned int workspace;
    char extra;
    if (sscanf(command, "workspace %u %c", &workspace, &extra) == 1 &&
        workspace >= 1 && workspace <= IPC_WORKSPACES) {
        requested_workspace = workspace;
    } else {
        fprintf(stderr, "knobwm: ignoring IPC command: %s\n", command);
    }
}

/* Run every complete line the client sent; false when it should be dropped. */
static bool read_client(struct client *client) {
    ssize_t received = recv(client->fd, client->buffer + client->length,
        sizeof client->buffer - client->length, 0);
    if (received == 0) {
        return false;
    }
    if (received == -1) {
        return errno == EAGAIN || errno == EWOULDBLOCK || errno == EINTR;
    }
    client->length += (size_t)received;

    char *newline;
    while ((newline = memchr(client->buffer, '\n', client->length)) != NULL) {
        *newline = '\0';
        handle_command(client->buffer);
        client->length -= (size_t)(newline + 1 - client->buffer);
        memmove(client->buffer, newline + 1, client->length);
    }
    /* A full buffer without a newline can never become a valid command. */
    return client->length < sizeof client->buffer;
}

size_t ipc_poll_fds(struct pollfd *fds) {
    if (listen_fd == -1) {
        return 0;
    }
    /* The listening socket goes first so new clients never reuse a fd still to be handled. */
    fds[0] = (struct pollfd){.fd = listen_fd, .events = POLLIN};
    for (size_t i = 0; i < client_count; i++) {
        fds[i + 1] = (struct pollfd){.fd = clients[i].fd, .events = POLLIN};
    }
    return client_count + 1;
}

bool ipc_dispatch(const struct pollfd *fds, size_t count) {
    for (size_t i = 0; i < count; i++) {
        if (fds[i].revents == 0) {
            continue;
        }
        if (fds[i].fd == listen_fd) {
            accept_clients();
            continue;
        }
        for (size_t j = 0; j < client_count; j++) {
            if (clients[j].fd == fds[i].fd) {
                if (!(fds[i].revents & POLLIN) || !read_client(&clients[j])) {
                    remove_client(j);
                }
                break;
            }
        }
    }
    return requested_workspace != 0;
}

unsigned int ipc_take_workspace(void) {
    unsigned int workspace = requested_workspace;
    requested_workspace = 0;
    return workspace;
}

void ipc_publish(const struct ipc_status *status) {
    char line[STATUS_MAX];
    size_t length = (size_t)snprintf(line, sizeof line,
        "{\"workspace\":%u,\"occupied\":[", status->workspace);
    const char *separator = "";
    for (int i = 0; i < IPC_WORKSPACES; i++) {
        if (status->occupied[i]) {
            length += (size_t)snprintf(line + length, sizeof line - length,
                "%s%d", separator, i + 1);
            separator = ",";
        }
    }
    length += (size_t)snprintf(line + length, sizeof line - length,
        "],\"fullscreen\":%s}\n", status->fullscreen ? "true" : "false");

    if (length == status_length && memcmp(line, status_line, length) == 0) {
        return;
    }
    memcpy(status_line, line, length);
    status_length = length;
    /* Backwards, because removing a client moves the last one into its place. */
    for (size_t i = client_count; i-- > 0;) {
        if (!send_status(clients[i].fd)) {
            remove_client(i);
        }
    }
}
