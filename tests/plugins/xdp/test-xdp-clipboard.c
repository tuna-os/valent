// SPDX-License-Identifier: GPL-3.0-or-later
// SPDX-FileCopyrightText: Tuna OS contributors

#include <gio/gio.h>
#include <valent.h>
#include <libvalent-test.h>

#include "valent-xdp-clipboard.h"

#define PORTAL_NAME "org.freedesktop.portal.Desktop"
#define PORTAL_PATH "/org/freedesktop/portal/desktop"
#define CONTROL_IFACE "ca.andyholmes.Valent.Test.Portal"

#define await_condition(condition)               \
  G_STMT_START {                                 \
    while (!(condition))                         \
      g_main_context_iteration (NULL, TRUE);     \
  } G_STMT_END

static GVariant *
control (const char *method,
         GVariant   *args)
{
  g_autoptr (GDBusConnection) connection = NULL;
  g_autoptr (GError) error = NULL;
  GVariant *reply;

  connection = g_bus_get_sync (G_BUS_TYPE_SESSION, NULL, &error);
  g_assert_no_error (error);
  reply = g_dbus_connection_call_sync (connection, PORTAL_NAME, PORTAL_PATH,
                                       CONTROL_IFACE, method, args, NULL,
                                       G_DBUS_CALL_FLAGS_NONE, -1, NULL, &error);
  g_assert_no_error (error);
  return reply;
}

static void
read_bytes_cb (ValentClipboardAdapter  *adapter,
               GAsyncResult            *result,
               GBytes                 **bytes)
{
  g_autoptr (GError) error = NULL;

  *bytes = valent_clipboard_adapter_read_bytes_finish (adapter, result, &error);
  g_assert_no_error (error);
}

static void
write_bytes_cb (ValentClipboardAdapter *adapter,
                GAsyncResult           *result,
                gboolean               *done)
{
  g_autoptr (GError) error = NULL;

  *done = valent_clipboard_adapter_write_bytes_finish (adapter, result, &error);
  g_assert_no_error (error);
}

static void
on_changed (ValentClipboardAdapter *adapter,
            unsigned int           *n_changed)
{
  *n_changed += 1;
}

static void
test_xdp_clipboard (void)
{
  ValentClipboardAdapter *adapter = NULL;
  PeasPluginInfo *plugin_info;
  g_autoptr (GBytes) bytes = NULL;
  g_autoptr (GBytes) content = NULL;
  g_auto (GStrv) mimetypes = NULL;
  g_autoptr (GVariant) reply = NULL;
  g_autoptr (GVariant) written = NULL;
  unsigned int n_changed = 0;
  unsigned int serial = 0;
  gboolean done = FALSE;
  const char *data;
  size_t len;

  plugin_info = peas_engine_get_plugin_info (valent_get_plugin_engine (), "xdp");

  VALENT_TEST_CHECK ("Adapter starts a portal session with the clipboard");
  adapter = g_object_new (VALENT_TYPE_XDP_CLIPBOARD,
                          "iri",         "urn:valent:clipboard:xdp",
                          "plugin-info", plugin_info,
                          NULL);
  g_signal_connect (adapter, "changed", G_CALLBACK (on_changed), &n_changed);
  await_condition (
    valent_extension_plugin_state_check (VALENT_EXTENSION (adapter), NULL) == VALENT_PLUGIN_STATE_ACTIVE);

  VALENT_TEST_CHECK ("Adapter follows the host selection");
  g_variant_unref (control ("SetHostSelection", g_variant_new ("(s)", "from the desktop")));
  await_condition (n_changed == 1);
  mimetypes = valent_clipboard_adapter_get_mimetypes (adapter);
  g_assert_true (g_strv_contains ((const char * const *)mimetypes, "text/plain;charset=utf-8"));
  g_assert_cmpint (valent_clipboard_adapter_get_timestamp (adapter), >, 0);

  VALENT_TEST_CHECK ("Adapter reads the host selection through the portal");
  valent_clipboard_adapter_read_bytes (adapter, "text/plain;charset=utf-8", NULL,
                                       (GAsyncReadyCallback)read_bytes_cb, &bytes);
  valent_test_await_pointer (&bytes);
  data = g_bytes_get_data (bytes, &len);
  g_assert_cmpmem (data, len, "from the desktop", strlen ("from the desktop"));

  VALENT_TEST_CHECK ("Adapter takes the selection and serves it on transfer");
  content = g_bytes_new_static ("from the phone", strlen ("from the phone"));
  valent_clipboard_adapter_write_bytes (adapter, "text/plain;charset=utf-8", content, NULL,
                                        (GAsyncReadyCallback)write_bytes_cb, &done);
  valent_test_await_boolean (&done);
  await_condition (n_changed == 2);

  reply = control ("RequestTransfer", g_variant_new ("(s)", "text/plain;charset=utf-8"));
  g_variant_get (reply, "(u)", &serial);
  for (;;)
    {
      g_clear_pointer (&written, g_variant_unref);
      written = control ("Written", g_variant_new ("(u)", serial));
      g_autoptr (GVariant) bytes_value = g_variant_get_child_value (written, 0);

      if (g_variant_n_children (bytes_value) > 0)
        {
          data = g_variant_get_fixed_array (bytes_value, &len, sizeof (char));
          g_assert_cmpmem (data, len, "from the phone", strlen ("from the phone"));
          break;
        }
      g_main_context_iteration (NULL, FALSE);
      g_usleep (10000);
    }

  VALENT_TEST_CHECK ("Adapter closes its session when destroyed");
  valent_object_destroy (VALENT_OBJECT (adapter));
  v_await_finalize_object (adapter);
}

int
main (int   argc,
      char *argv[])
{
  valent_test_init (&argc, &argv, NULL);

  g_test_add_func ("/plugins/xdp/clipboard",
                   test_xdp_clipboard);

  return g_test_run ();
}
