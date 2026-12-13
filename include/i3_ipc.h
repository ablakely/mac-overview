#ifndef MAC_OVERVIEW_I3_IPC_H
#define MAC_OVERVIEW_I3_IPC_H

#include <glib.h>
#include <gio/gio.h>
#include <stddef.h>
#include <stdint.h>

#define I3_IPC_MAGIC "i3-ipc"
#define I3_IPC_MAGIC_SIZE 6U
#define I3_IPC_HEADER_SIZE 14U
#define I3_IPC_MAX_PAYLOAD (8U * 1024U * 1024U)
#define I3_IPC_EVENT_MASK 0x80000000U
#define I3_IPC_GET_WORKSPACES 1U
#define I3_IPC_SUBSCRIBE 2U
#define I3_IPC_RUN_COMMAND 0U
#define I3_IPC_GET_TREE 4U
#define I3_IPC_RETRY_INITIAL_MS 250U
#define I3_IPC_RETRY_MAX_MS 30000U

struct i3_ipc_frame
{
    uint32_t message_type;
    uint32_t payload_length;
    const uint8_t *payload;
    size_t frame_length;
};

struct i3_ipc_stream {
    GByteArray *buffer;
    gboolean failed;
};

struct i3_ipc_message {
    uint32_t message_type;
    GBytes *payload;
};

gboolean i3_ipc_message_is_event(const struct i3_ipc_message *message);
gboolean i3_ipc_subscription_succeeded(const uint8_t *json, size_t length,
                                        GError **error);

/* 1: complete valid header, 0: more bytes are needed, -1: invalid header. */
int i3_ipc_decode_header(const uint8_t *bytes, size_t length,
                         uint32_t *message_type, uint32_t *payload_length);

/* 1: complete frame, 0: more bytes are needed, -1: invalid frame. */
int i3_ipc_decode_frame(const uint8_t *bytes, size_t length,
                        struct i3_ipc_frame *frame);

/* i3 specifies host-native integer byte order in IPC headers. */
GBytes *i3_ipc_encode_request(uint32_t message_type,
                              const uint8_t *payload, size_t payload_length);

void i3_ipc_stream_init(struct i3_ipc_stream *stream);
void i3_ipc_stream_clear(struct i3_ipc_stream *stream);
gboolean i3_ipc_stream_feed(struct i3_ipc_stream *stream,
                            const uint8_t *bytes, size_t length, GError **error);
/* 1: message returned, 0: incomplete input, -1: malformed/failed stream. */
int i3_ipc_stream_next(struct i3_ipc_stream *stream,
                       struct i3_ipc_message **message, GError **error);
void i3_ipc_message_free(struct i3_ipc_message *message);

void i3_ipc_read_message_async(GInputStream *input, int priority,
                              GCancellable *cancellable,
                              GAsyncReadyCallback callback, gpointer user_data);
struct i3_ipc_message *i3_ipc_read_message_finish(GInputStream *input,
                                                 GAsyncResult *result,
                                                 GError **error);
void i3_ipc_write_request_async(GOutputStream *output, uint32_t message_type,
                                const uint8_t *payload, size_t payload_length,
                                int priority, GCancellable *cancellable,
                                GAsyncReadyCallback callback, gpointer user_data);
gboolean i3_ipc_write_request_finish(GOutputStream *output,
                                    GAsyncResult *result, GError **error);
void i3_ipc_connect_unix_async(const gchar *path, GCancellable *cancellable,
                               GAsyncReadyCallback callback, gpointer user_data);
GSocketConnection *i3_ipc_connect_unix_finish(GAsyncResult *result, GError **error);
guint i3_ipc_retry_delay_ms(guint retry_index);
/* One outstanding query is allowed per stream; events use a separate stream. */
void i3_ipc_query_async(GIOStream *connection, uint32_t message_type,
                        const uint8_t *payload, size_t payload_length,
                        GCancellable *cancellable, GAsyncReadyCallback callback,
                        gpointer user_data);
struct i3_ipc_message *i3_ipc_query_finish(GIOStream *connection,
                                         GAsyncResult *result, GError **error);
void i3_ipc_subscribe_events_async(GIOStream *event_connection,
                                   GCancellable *cancellable,
                                   GAsyncReadyCallback callback, gpointer user_data);
gboolean i3_ipc_subscribe_events_finish(GIOStream *event_connection,
                                        GAsyncResult *result, GError **error);
struct i3_ipc_event_watch;
typedef void (*i3_ipc_event_callback)(const struct i3_ipc_message *message,
                                      gpointer user_data);
typedef void (*i3_ipc_event_error_callback)(const GError *error,
                                           gpointer user_data);
struct i3_ipc_event_watch *i3_ipc_event_watch_start(
    GIOStream *event_connection, i3_ipc_event_callback event_callback,
    i3_ipc_event_error_callback error_callback, gpointer user_data);
struct i3_ipc_event_watch *i3_ipc_event_watch_start_full(
    GIOStream *event_connection, i3_ipc_event_callback event_callback,
    i3_ipc_event_error_callback error_callback, gpointer user_data,
    GDestroyNotify user_data_destroy);
void i3_ipc_event_watch_stop(struct i3_ipc_event_watch *watch);
void i3_ipc_event_watch_free(struct i3_ipc_event_watch *watch);

struct i3_ipc_event_session;
enum i3_ipc_event_session_state {
    I3_IPC_EVENT_SESSION_OFFLINE,
    I3_IPC_EVENT_SESSION_READY
};
typedef void (*i3_ipc_event_session_state_callback)(
    enum i3_ipc_event_session_state state, gpointer user_data);
/* Session callbacks and stop/free run on the thread-default GMainContext used at start. */
struct i3_ipc_event_session *i3_ipc_event_session_start(
    const gchar *socket_path, i3_ipc_event_callback event_callback,
    i3_ipc_event_error_callback error_callback, gpointer user_data);
struct i3_ipc_event_session *i3_ipc_event_session_start_full(
    const gchar *socket_path, i3_ipc_event_callback event_callback,
    i3_ipc_event_error_callback error_callback,
    i3_ipc_event_session_state_callback state_callback, gpointer user_data);
void i3_ipc_event_session_stop(struct i3_ipc_event_session *session);
void i3_ipc_event_session_free(struct i3_ipc_event_session *session);

#endif
