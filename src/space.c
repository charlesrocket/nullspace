#include "space.h"

#include "log.h"
#include "manager.h"
#include "output.h"
#include "server.h"

#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <wayland-protocols/ext-workspace-v1-enum.h>
#include <wayland-server-core.h>
#include <wayland-util.h>
#include <wlr/types/wlr_ext_workspace_v1.h>
#include <wlr/types/wlr_output.h>

#define LOG_TOPIC "spaces"

struct ext_workspace_handle_ref {
    struct ext_workspace_output* owner;
    int space;
};

struct ext_workspace_output {
    struct wl_list link; // ext_workspace_outputs
    struct Output* output;
    struct wlr_ext_workspace_group_handle_v1* group;
    struct wlr_ext_workspace_handle_v1* handles[SPACE_COUNT];
    struct ext_workspace_handle_ref refs[SPACE_COUNT];
};

static struct wlr_ext_workspace_manager_v1* workspace_manager;
static struct wl_listener workspace_commit_listener, workspace_destroy_listener;
static struct wl_list ext_workspace_outputs; // struct ext_workspace_output.link

static struct ext_workspace_output* find_output_state(struct Output* out) {
    struct ext_workspace_output* state = NULL;
    wl_list_for_each(state, &ext_workspace_outputs, link) {
        if (state->output == out) return state;
    }

    return NULL;
}

void ext_workspace_update_states(void) {
    if (workspace_manager == NULL) return;

    struct ext_workspace_output* state = NULL;
    wl_list_for_each(state, &ext_workspace_outputs, link) {
        struct Output* out = state->output;
        if (out == NULL || out->removed) continue;

        for (int i = 0; i < SPACE_COUNT; i++) {
            struct wlr_ext_workspace_handle_v1* handle = state->handles[i];
            if (handle == NULL) continue;

            bool active = (i == out->current_space);
            wlr_ext_workspace_handle_v1_set_active(handle, active);
            // All nullspace workspaces are visible
            wlr_ext_workspace_handle_v1_set_hidden(handle, false);
            wlr_ext_workspace_handle_v1_set_urgent(
                handle, out->space_urgent[i]
            );
        }
    }
}

static void handle_commit(struct wl_listener* l, void* data) {
    (void)l;

    struct wlr_ext_workspace_v1_commit_event* ev = data;
    struct wlr_ext_workspace_v1_request *req = NULL, *tmp = NULL;
    wl_list_for_each_safe(req, tmp, ev->requests, link) {
        switch (req->type) {
            case WLR_EXT_WORKSPACE_V1_REQUEST_ACTIVATE:
                if (server.locked) break;
                if (req->activate.workspace != NULL) {
                    struct ext_workspace_handle_ref* ref =
                        req->activate.workspace->data;
                    if (ref != NULL && ref->owner != NULL
                        && ref->owner->output != NULL
                        && !ref->owner->output->removed) {
                        wm_switch_space_on(ref->owner->output, ref->space);
                    }
                }

                break;

            case WLR_EXT_WORKSPACE_V1_REQUEST_DEACTIVATE:
                // We keep exactly one active workspace per output.
            case WLR_EXT_WORKSPACE_V1_REQUEST_CREATE_WORKSPACE:
            case WLR_EXT_WORKSPACE_V1_REQUEST_ASSIGN:
            case WLR_EXT_WORKSPACE_V1_REQUEST_REMOVE: break;
        }
    }
}

static void handle_manager_destroy(struct wl_listener* l, void* data) {
    (void)l;
    (void)data;

    wl_list_remove(&workspace_commit_listener.link);
    wl_list_remove(&workspace_destroy_listener.link);

    struct ext_workspace_output *state = NULL, *tmp = NULL;
    wl_list_for_each_safe(state, tmp, &ext_workspace_outputs, link) {
        wl_list_remove(&state->link);
        free(state);
    }

    workspace_manager = NULL;
    server.workspace_manager = NULL;
}

bool ext_workspace_init(struct wl_display* display) {
    if (workspace_manager != NULL) return true;

    wl_list_init(&ext_workspace_outputs);

    workspace_manager = wlr_ext_workspace_manager_v1_create(display, 1);
    if (workspace_manager == NULL) {
        log_err("Failed to create ext-workspace manager");
        return false;
    }

    server.workspace_manager = workspace_manager;

    workspace_commit_listener.notify = handle_commit;
    wl_signal_add(
        &workspace_manager->events.commit, &workspace_commit_listener
    );

    workspace_destroy_listener.notify = handle_manager_destroy;
    wl_signal_add(
        &workspace_manager->events.destroy, &workspace_destroy_listener
    );

    struct Output* out = NULL;
    wl_list_for_each(out, &server.outputs, link) {
        if (!out->removed && out->wlr_output != NULL) {
            ext_workspace_output_enter(out);
        }
    }

    ext_workspace_update_states();
    return true;
}

void ext_workspace_output_enter(struct Output* out) {
    if (workspace_manager == NULL || out == NULL || out->wlr_output == NULL) {
        return;
    }

    if (find_output_state(out) != NULL) return;

    struct ext_workspace_output* state = calloc(1, sizeof(*state));
    if (state == NULL) {
        log_err("Failed to allocate ext-workspace output state");
        return;
    }

    state->output = out;
    state->group =
        wlr_ext_workspace_group_handle_v1_create(workspace_manager, 0);

    if (state->group == NULL) {
        log_err("Failed to create ext-workspace group for output");
        free(state);
        return;
    }

    const uint32_t caps =
        EXT_WORKSPACE_HANDLE_V1_WORKSPACE_CAPABILITIES_ACTIVATE;

    for (int i = 0; i < SPACE_COUNT; i++) {
        char id[16];
        (void)snprintf(id, sizeof(id), "%d", i);

        struct wlr_ext_workspace_handle_v1* handle =
            wlr_ext_workspace_handle_v1_create(workspace_manager, id, caps);

        if (handle == NULL) {
            log_err("Failed to create ext-workspace handle %d", i);
            for (int f = 0; f < i; f++) {
                if (state->handles[f] != NULL) {
                    wlr_ext_workspace_handle_v1_destroy(state->handles[f]);
                }
            }

            wlr_ext_workspace_group_handle_v1_destroy(state->group);
            free(state);
            return;
        }

        state->refs[i].owner = state;
        state->refs[i].space = i;
        handle->data = &state->refs[i];
        state->handles[i] = handle;

        wlr_ext_workspace_handle_v1_set_group(handle, state->group);

        char name[16];
        (void)snprintf(name, sizeof(name), "%d", i);
        wlr_ext_workspace_handle_v1_set_name(handle, name);

        uint32_t coord = (uint32_t)i;
        wlr_ext_workspace_handle_v1_set_coordinates(handle, &coord, 1);
    }

    wl_list_insert(&ext_workspace_outputs, &state->link);
    wlr_ext_workspace_group_handle_v1_output_enter(
        state->group, out->wlr_output
    );

    ext_workspace_update_states();
}

void ext_workspace_output_leave(struct Output* out) {
    if (workspace_manager == NULL || out == NULL) return;

    struct ext_workspace_output* state = find_output_state(out);
    if (state == NULL) return;

    if (out->wlr_output != NULL)
        wlr_ext_workspace_group_handle_v1_output_leave(
            state->group, out->wlr_output
        );

    for (int i = 0; i < SPACE_COUNT; i++) {
        if (state->handles[i] != NULL) {
            wlr_ext_workspace_handle_v1_destroy(state->handles[i]);
            state->handles[i] = NULL;
        }
    }

    wlr_ext_workspace_group_handle_v1_destroy(state->group);
    state->group = NULL;

    wl_list_remove(&state->link);
    free(state);
}
