#ifndef KNOBWM_IPC_H
#define KNOBWM_IPC_H

#include <poll.h>
#include <stdbool.h>
#include <stddef.h>

/*
 * A Unix socket for status bars. Each client receives one JSON line whenever
 * the status changes (and once on connecting):
 *   {"workspace":2,"occupied":[1,2,5],"fullscreen":false}
 * and may send "workspace N" lines to switch workspaces.
 */

#define IPC_WORKSPACES 9
#define IPC_MAX_CLIENTS 16
#define IPC_MAX_FDS (1 + IPC_MAX_CLIENTS)

struct ipc_status {
    unsigned int workspace;
    bool occupied[IPC_WORKSPACES]; /* Index 0 is workspace 1. */
    bool fullscreen;               /* The current workspace shows a fullscreen window. */
};

/* Listen on path, replacing a socket left behind by an earlier run. */
bool ipc_start(const char *path);
void ipc_stop(void);

/* Fill fds (room for IPC_MAX_FDS) for poll; returns how many were filled. */
size_t ipc_poll_fds(struct pollfd *fds);
/* Handle poll results for those fds; true when a command awaits a manage sequence. */
bool ipc_dispatch(const struct pollfd *fds, size_t count);
/* The workspace a client asked for, cleared once taken; 0 if none. */
unsigned int ipc_take_workspace(void);

/* Send status to every client, unless it matches what they already have. */
void ipc_publish(const struct ipc_status *status);

#endif
