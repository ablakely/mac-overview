#ifndef MAC_OVERVIEW_I3_SESSION_H
#define MAC_OVERVIEW_I3_SESSION_H

#include "i3_tree.h"
#include "i3_workspaces.h"
#include "i3_ipc.h"

struct i3_workspace_session;

/* Snapshot objects are borrowed for the duration of the callback. */
typedef void (*i3_workspace_snapshot_callback)(
    const struct i3_tree_node *tree, const GPtrArray *workspaces,
    gpointer user_data);
typedef void (*i3_workspace_session_error_callback)(
    const GError *error, gpointer user_data);
enum i3_workspace_session_state {
    I3_WORKSPACE_SESSION_SYNCING,
    I3_WORKSPACE_SESSION_ONLINE,
    I3_WORKSPACE_SESSION_OFFLINE
};
typedef void (*i3_workspace_session_state_callback)(
    enum i3_workspace_session_state state, gpointer user_data);
typedef void (*i3_workspace_command_callback)(gboolean success,
    const GError *error, gpointer user_data);

/* All callbacks and stop/free calls run on the captured thread-default context. */
struct i3_workspace_session *i3_workspace_session_start(
    const gchar *socket_path, i3_workspace_snapshot_callback snapshot_callback,
    i3_workspace_session_error_callback error_callback,
    i3_workspace_session_state_callback state_callback, gpointer user_data);
void i3_workspace_session_stop(struct i3_workspace_session *session);
void i3_workspace_session_free(struct i3_workspace_session *session);
/* Focus an existing workspace by its exact name; input is quoted and bounded. */
void i3_workspace_session_focus_async(struct i3_workspace_session *session,
    const gchar *workspace_name, i3_workspace_command_callback callback,
    gpointer user_data);
/* Focus a name, creating the workspace in i3 when it does not exist. */
void i3_workspace_session_create_async(struct i3_workspace_session *session,
    const gchar *workspace_name, i3_workspace_command_callback callback,
    gpointer user_data);
/* Rename the currently focused workspace; i3 remains the source of truth. */
void i3_workspace_session_rename_current_async(
    struct i3_workspace_session *session, const gchar *workspace_name,
    i3_workspace_command_callback callback, gpointer user_data);
/* Focus a runtime i3 container by its positive con_id. */
void i3_workspace_session_focus_node_async(struct i3_workspace_session *session,
    gint64 node_id, i3_workspace_command_callback callback, gpointer user_data);
/* Float a runtime container by its positive con_id. The command is
 * idempotent when the container is already floating. */
void i3_workspace_session_float_node_async(struct i3_workspace_session *session,
    gint64 node_id, i3_workspace_command_callback callback, gpointer user_data);
void i3_workspace_session_tile_node_async(struct i3_workspace_session *session,
    gint64 node_id, i3_workspace_command_callback callback, gpointer user_data);
void i3_workspace_session_move_node_async(struct i3_workspace_session *session,
    gint64 node_id, const gchar *workspace_name,
    i3_workspace_command_callback callback, gpointer user_data);

#endif
