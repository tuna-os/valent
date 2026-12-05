// SPDX-License-Identifier: GPL-3.0-or-later
// SPDX-FileCopyrightText: Tuna OS contributors

#define G_LOG_DOMAIN "valent-xdp-clipboard"

#include "config.h"

#include <gio/gio.h>
#include <gio/gunixinputstream.h>
#include <gio/gunixoutputstream.h>
#include <libportal/portal.h>
#include <valent.h>

#include "valent-xdp-clipboard.h"
#include "valent-xdp-utils.h"

/*
 * A clipboard adapter over the XDG desktop portals: a RemoteDesktop session
 * with no input devices, with the Clipboard portal enabled on it. It works
 * on any desktop whose portal backend implements the Clipboard portal, with
 * the user's consent, where Mutter's private RemoteDesktop API is not
 * available to applications (other compositors, or compositors that grant
 * it only to their portal backend). It follows ValentMutterClipboard.
 */

#define CLIPBOARD_MAXSIZE (16 * 1024)

struct _ValentXdpClipboard
{
  ValentClipboardAdapter  parent_instance;

  GSettings              *settings;
  XdpSession             *session;
  gboolean                starting;

  GBytes                 *content;
  GStrv                   mimetypes;
  int64_t                 timestamp;
  gboolean                is_owner;
};

G_DEFINE_FINAL_TYPE (ValentXdpClipboard, valent_xdp_clipboard, VALENT_TYPE_CLIPBOARD_ADAPTER)


/*
 * Read
 */
static void
g_input_stream_read_bytes_cb (GInputStream *stream,
                              GAsyncResult *result,
                              gpointer      user_data)
{
  g_autoptr (GTask) task = G_TASK (user_data);
  g_autoptr (GBytes) bytes = NULL;
  g_autoptr (GError) error = NULL;

  bytes = g_input_stream_read_bytes_finish (stream, result, &error);
  if (bytes == NULL)
    {
      g_task_return_error (task, g_steal_pointer (&error));
      return;
    }

  g_task_return_pointer (task,
                         g_steal_pointer (&bytes),
                         (GDestroyNotify)g_bytes_unref);
}

/*
 * Write
 */
typedef struct
{
  XdpSession *session;
  unsigned int serial;
} TransferData;

static void
transfer_data_free (gpointer data)
{
  TransferData *transfer = data;

  g_clear_object (&transfer->session);
  g_free (transfer);
}

static void
g_output_stream_write_bytes_cb (GOutputStream *stream,
                                GAsyncResult  *result,
                                gpointer       user_data)
{
  TransferData *transfer = user_data;
  g_autoptr (GError) error = NULL;
  gboolean success;

  success = g_output_stream_write_bytes_finish (stream, result, &error) != -1;
  if (!success && !g_error_matches (error, G_IO_ERROR, G_IO_ERROR_CANCELLED))
    g_warning ("%s(): %s", G_STRFUNC, error->message);

  xdp_session_selection_write_done (transfer->session, transfer->serial, success);
  transfer_data_free (transfer);
}

static void
on_selection_transfer (XdpSession         *session,
                       const char         *mimetype,
                       unsigned int        serial,
                       ValentXdpClipboard *self)
{
  g_autoptr (GOutputStream) stream = NULL;
  g_autoptr (GCancellable) cancellable = NULL;
  TransferData *transfer;
  int fd;

  g_assert (VALENT_IS_XDP_CLIPBOARD (self));

  if (self->content == NULL ||
      self->mimetypes == NULL ||
      !g_strv_contains ((const char * const *)self->mimetypes, mimetype))
    {
      xdp_session_selection_write_done (session, serial, FALSE);
      return;
    }

  fd = xdp_session_selection_write (session, serial);
  if (fd == -1)
    {
      xdp_session_selection_write_done (session, serial, FALSE);
      return;
    }

  transfer = g_new0 (TransferData, 1);
  transfer->session = g_object_ref (session);
  transfer->serial = serial;

  cancellable = valent_object_ref_cancellable (VALENT_OBJECT (self));
  stream = g_unix_output_stream_new (fd, TRUE);
  g_output_stream_write_bytes_async (stream,
                                     self->content,
                                     G_PRIORITY_DEFAULT,
                                     cancellable,
                                     (GAsyncReadyCallback)g_output_stream_write_bytes_cb,
                                     transfer);
}

static void
on_selection_owner_changed (XdpSession          *session,
                            const char * const  *mimetypes,
                            gboolean             session_is_owner,
                            ValentXdpClipboard  *self)
{
  g_assert (VALENT_IS_XDP_CLIPBOARD (self));

  g_clear_pointer (&self->mimetypes, g_strfreev);
  self->mimetypes = g_strdupv ((char **)mimetypes);
  self->is_owner = session_is_owner;

  /* Free the cache if ownership of the selection has been lost */
  if (!self->is_owner)
    {
      g_clear_pointer (&self->content, g_bytes_unref);
      self->timestamp = valent_timestamp_ms ();
    }

  valent_clipboard_adapter_changed (VALENT_CLIPBOARD_ADAPTER (self));
}

/*
 * Session
 */
static void
on_session_closed (ValentXdpClipboard *self)
{
  if (self->session != NULL)
    g_signal_handlers_disconnect_by_data (self->session, self);

  g_clear_object (&self->session);
  self->starting = FALSE;
  valent_extension_plugin_state_changed (VALENT_EXTENSION (self),
                                         VALENT_PLUGIN_STATE_INACTIVE,
                                         NULL);
}

static void
on_session_started (XdpSession   *session,
                    GAsyncResult *result,
                    gpointer      user_data)
{
  g_autoptr (ValentXdpClipboard) self = VALENT_XDP_CLIPBOARD (user_data);
  g_autofree char *restore_token = NULL;
  g_autoptr (GError) error = NULL;

  self->starting = FALSE;

  if (!xdp_session_start_finish (session, result, &error))
    {
      if (!g_error_matches (error, G_IO_ERROR, G_IO_ERROR_CANCELLED))
        {
          valent_extension_plugin_state_changed (VALENT_EXTENSION (self),
                                                 VALENT_PLUGIN_STATE_ERROR,
                                                 error);
        }
      g_clear_object (&self->session);
      return;
    }

  if (!xdp_session_is_clipboard_enabled (session))
    {
      g_autoptr (GError) denied = NULL;

      denied = g_error_new_literal (G_IO_ERROR,
                                    G_IO_ERROR_PERMISSION_DENIED,
                                    "Clipboard access was not granted");
      valent_extension_plugin_state_changed (VALENT_EXTENSION (self),
                                             VALENT_PLUGIN_STATE_ERROR,
                                             denied);
      xdp_session_close (session);
      return;
    }

  restore_token = xdp_session_get_restore_token (session);
  g_settings_set_string (self->settings,
                         "clipboard-session-token",
                         restore_token != NULL ? restore_token : "");

  valent_extension_plugin_state_changed (VALENT_EXTENSION (self),
                                         VALENT_PLUGIN_STATE_ACTIVE,
                                         NULL);
}

static void
on_session_created (XdpPortal    *portal,
                    GAsyncResult *result,
                    gpointer      user_data)
{
  g_autoptr (ValentXdpClipboard) self = VALENT_XDP_CLIPBOARD (user_data);
  g_autoptr (XdpParent) parent = NULL;
  g_autoptr (GCancellable) cancellable = NULL;
  g_autoptr (GError) error = NULL;

  self->session = xdp_portal_create_remote_desktop_session_finish (portal,
                                                                   result,
                                                                   &error);
  if (self->session == NULL)
    {
      self->starting = FALSE;
      if (!g_error_matches (error, G_IO_ERROR, G_IO_ERROR_CANCELLED))
        {
          valent_extension_plugin_state_changed (VALENT_EXTENSION (self),
                                                 VALENT_PLUGIN_STATE_ERROR,
                                                 error);
        }
      return;
    }

  g_signal_connect_object (self->session,
                           "closed",
                           G_CALLBACK (on_session_closed),
                           self,
                           G_CONNECT_SWAPPED);
  g_signal_connect_object (self->session,
                           "selection-owner-changed",
                           G_CALLBACK (on_selection_owner_changed),
                           self,
                           G_CONNECT_DEFAULT);
  g_signal_connect_object (self->session,
                           "selection-transfer",
                           G_CALLBACK (on_selection_transfer),
                           self,
                           G_CONNECT_DEFAULT);

  /* The Clipboard portal must be enabled before the session starts */
  xdp_session_request_clipboard (self->session);

  parent = valent_xdp_get_parent ();
  cancellable = valent_object_ref_cancellable (VALENT_OBJECT (self));
  xdp_session_start (self->session,
                     parent,
                     cancellable,
                     (GAsyncReadyCallback)on_session_started,
                     g_object_ref (self));
}

static void
valent_xdp_clipboard_start (ValentXdpClipboard *self)
{
  g_autoptr (GCancellable) cancellable = NULL;
  g_autofree char *restore_token = NULL;

  if (self->starting || self->session != NULL)
    return;

  self->starting = TRUE;
  cancellable = valent_object_ref_cancellable (VALENT_OBJECT (self));
  restore_token = g_settings_get_string (self->settings, "clipboard-session-token");
  if (!g_uuid_string_is_valid (restore_token))
    g_clear_pointer (&restore_token, g_free);

  xdp_portal_create_remote_desktop_session_full (valent_xdp_get_default (),
                                                 XDP_DEVICE_NONE,
                                                 XDP_OUTPUT_NONE,
                                                 XDP_REMOTE_DESKTOP_FLAG_NONE,
                                                 XDP_CURSOR_MODE_HIDDEN,
                                                 XDP_PERSIST_MODE_PERSISTENT,
                                                 restore_token,
                                                 cancellable,
                                                 (GAsyncReadyCallback)on_session_created,
                                                 g_object_ref (self));
}

/*
 * ValentClipboardAdapter
 */
static GStrv
valent_xdp_clipboard_get_mimetypes (ValentClipboardAdapter *adapter)
{
  ValentXdpClipboard *self = VALENT_XDP_CLIPBOARD (adapter);

  g_assert (VALENT_IS_XDP_CLIPBOARD (self));

  return g_strdupv (self->mimetypes);
}

static int64_t
valent_xdp_clipboard_get_timestamp (ValentClipboardAdapter *adapter)
{
  ValentXdpClipboard *self = VALENT_XDP_CLIPBOARD (adapter);

  g_assert (VALENT_IS_XDP_CLIPBOARD (self));

  return self->timestamp;
}

static void
valent_xdp_clipboard_read_bytes (ValentClipboardAdapter *adapter,
                                 const char             *mimetype,
                                 GCancellable           *cancellable,
                                 GAsyncReadyCallback     callback,
                                 gpointer                user_data)
{
  ValentXdpClipboard *self = VALENT_XDP_CLIPBOARD (adapter);
  g_autoptr (GTask) task = NULL;
  g_autoptr (GInputStream) stream = NULL;
  int fd;

  g_assert (VALENT_IS_XDP_CLIPBOARD (self));
  g_assert (mimetype != NULL && *mimetype != '\0');

  if (self->session == NULL || !xdp_session_is_clipboard_enabled (self->session))
    {
      g_task_report_new_error (adapter, callback, user_data,
                               valent_xdp_clipboard_read_bytes,
                               G_IO_ERROR,
                               G_IO_ERROR_NOT_CONNECTED,
                               "Clipboard portal not available.");
      return;
    }

  if (self->mimetypes == NULL ||
      !g_strv_contains ((const char * const *)self->mimetypes, mimetype))
    {
      g_task_report_new_error (adapter, callback, user_data,
                               valent_xdp_clipboard_read_bytes,
                               G_IO_ERROR,
                               G_IO_ERROR_NOT_SUPPORTED,
                               "%s format not available.",
                               mimetype);
      return;
    }

  task = g_task_new (adapter, cancellable, callback, user_data);
  g_task_set_source_tag (task, valent_xdp_clipboard_read_bytes);

  if (self->is_owner && self->content != NULL)
    {
      g_task_return_pointer (task,
                             g_bytes_ref (self->content),
                             (GDestroyNotify)g_bytes_unref);
      return;
    }

  fd = xdp_session_selection_read (self->session, mimetype);
  if (fd == -1)
    {
      g_task_return_new_error (task,
                               G_IO_ERROR,
                               G_IO_ERROR_FAILED,
                               "Failed to read the %s selection",
                               mimetype);
      return;
    }

  stream = g_unix_input_stream_new (fd, TRUE);
  g_input_stream_read_bytes_async (stream,
                                   CLIPBOARD_MAXSIZE,
                                   G_PRIORITY_DEFAULT,
                                   cancellable,
                                   (GAsyncReadyCallback)g_input_stream_read_bytes_cb,
                                   g_steal_pointer (&task));
}

static void
valent_xdp_clipboard_write_bytes (ValentClipboardAdapter *adapter,
                                  const char             *mimetype,
                                  GBytes                 *bytes,
                                  GCancellable           *cancellable,
                                  GAsyncReadyCallback     callback,
                                  gpointer                user_data)
{
  ValentXdpClipboard *self = VALENT_XDP_CLIPBOARD (adapter);
  g_autoptr (GTask) task = NULL;

  g_assert (VALENT_IS_XDP_CLIPBOARD (self));
  g_assert (bytes != NULL || (mimetype != NULL && *mimetype != '\0'));

  if (self->session == NULL || !xdp_session_is_clipboard_enabled (self->session))
    {
      g_task_report_new_error (adapter, callback, user_data,
                               valent_xdp_clipboard_write_bytes,
                               G_IO_ERROR,
                               G_IO_ERROR_NOT_CONNECTED,
                               "Clipboard portal not available.");
      return;
    }

  /* Update the local content, served on SelectionTransfer */
  g_clear_pointer (&self->content, g_bytes_unref);
  self->content = g_bytes_ref (bytes);
  g_clear_pointer (&self->mimetypes, g_strfreev);
  self->mimetypes = g_strdupv ((char **)VALENT_STRV_INIT (mimetype));
  self->timestamp = valent_timestamp_ms ();

  xdp_session_set_selection (self->session, (const char **)self->mimetypes);

  task = g_task_new (adapter, cancellable, callback, user_data);
  g_task_set_source_tag (task, valent_xdp_clipboard_write_bytes);
  g_task_return_boolean (task, TRUE);
}

/*
 * ValentObject
 */
static void
valent_xdp_clipboard_destroy (ValentObject *object)
{
  ValentXdpClipboard *self = VALENT_XDP_CLIPBOARD (object);

  if (self->session != NULL)
    {
      g_signal_handlers_disconnect_by_data (self->session, self);
      xdp_session_close (self->session);
      g_clear_object (&self->session);
    }

  VALENT_OBJECT_CLASS (valent_xdp_clipboard_parent_class)->destroy (object);
}

/*
 * GObject
 */
static void
valent_xdp_clipboard_constructed (GObject *object)
{
  ValentXdpClipboard *self = VALENT_XDP_CLIPBOARD (object);

  G_OBJECT_CLASS (valent_xdp_clipboard_parent_class)->constructed (object);

  self->settings = g_settings_new ("ca.andyholmes.Valent.Plugin.xdp");

  /* Not usable until the portal session has started with the clipboard */
  valent_extension_plugin_state_changed (VALENT_EXTENSION (self),
                                         VALENT_PLUGIN_STATE_INACTIVE,
                                         NULL);
  valent_xdp_clipboard_start (self);
}

static void
valent_xdp_clipboard_finalize (GObject *object)
{
  ValentXdpClipboard *self = VALENT_XDP_CLIPBOARD (object);

  g_clear_object (&self->settings);
  g_clear_pointer (&self->content, g_bytes_unref);
  g_clear_pointer (&self->mimetypes, g_strfreev);

  G_OBJECT_CLASS (valent_xdp_clipboard_parent_class)->finalize (object);
}

static void
valent_xdp_clipboard_class_init (ValentXdpClipboardClass *klass)
{
  GObjectClass *object_class = G_OBJECT_CLASS (klass);
  ValentObjectClass *vobject_class = VALENT_OBJECT_CLASS (klass);
  ValentClipboardAdapterClass *clipboard_class = VALENT_CLIPBOARD_ADAPTER_CLASS (klass);

  object_class->constructed = valent_xdp_clipboard_constructed;
  object_class->finalize = valent_xdp_clipboard_finalize;

  vobject_class->destroy = valent_xdp_clipboard_destroy;

  clipboard_class->get_mimetypes = valent_xdp_clipboard_get_mimetypes;
  clipboard_class->get_timestamp = valent_xdp_clipboard_get_timestamp;
  clipboard_class->read_bytes = valent_xdp_clipboard_read_bytes;
  clipboard_class->write_bytes = valent_xdp_clipboard_write_bytes;
}

static void
valent_xdp_clipboard_init (ValentXdpClipboard *self)
{
}
