// SPDX-License-Identifier: GPL-3.0-or-later
// SPDX-FileCopyrightText: Andy Holmes <andrew.g.r.holmes@gmail.com>

#include <gio/gio.h>
#include <valent.h>
#include <libvalent-test.h>

#include "test-gnome-common.h"

static void
test_gnome_application (void)
{
  GApplication *application = NULL;
  GObject *extension = NULL;
  PeasEngine *engine;
  PeasPluginInfo *plugin_info;
  g_autoptr (ValentContext) context = NULL;

  engine = valent_get_plugin_engine ();
  plugin_info = peas_engine_get_plugin_info (engine, "gnome");
  context = valent_context_new (NULL, "plugin", "gnome");

  VALENT_TEST_CHECK ("Application can be constructed");
  application = g_application_new ("ca.andyholmes.Valent.Tests",
                                   G_APPLICATION_DEFAULT_FLAGS);

  VALENT_TEST_CHECK ("Application plugin can be constructed");
  extension = peas_engine_create_extension (engine,
                                            plugin_info,
                                            VALENT_TYPE_APPLICATION_PLUGIN,
                                            "iri",     "urn:valent:application:gnome",
                                            // FIXME: root source
                                            "parent",  NULL,
                                            "context", context,
                                            NULL);

  v_await_finalize_object (extension);
  v_await_finalize_object (valent_device_manager_get_default ());
  v_await_finalize_object (application);
}

static void
test_gnome_application_actions (void)
{
  GApplication *application = NULL;
  GObject *extension = NULL;
  PeasEngine *engine;
  PeasPluginInfo *plugin_info;
  g_autoptr (ValentContext) context = NULL;
  g_autoptr (GError) error = NULL;
  const char *actions[] = {
    "input-remote",
    "media-window",
    "messages-window",
    "preferences",
    "share-dialog",
    "window",
  };

  engine = valent_get_plugin_engine ();
  plugin_info = peas_engine_get_plugin_info (engine, "gnome");
  context = valent_context_new (NULL, "plugin", "gnome");
  application = g_application_new ("ca.andyholmes.Valent.Tests",
                                   G_APPLICATION_NON_UNIQUE);
  g_application_register (application, NULL, &error);
  g_assert_no_error (error);
  g_application_set_default (application);

  extension = peas_engine_create_extension (engine,
                                            plugin_info,
                                            VALENT_TYPE_APPLICATION_PLUGIN,
                                            "iri",     "urn:valent:application:gnome",
                                            "parent",  NULL,
                                            "context", context,
                                            NULL);

  VALENT_TEST_CHECK ("Plugin exports its application actions on startup");
  valent_application_plugin_startup (VALENT_APPLICATION_PLUGIN (extension));
  for (size_t i = 0; i < G_N_ELEMENTS (actions); i++)
    g_assert_true (g_action_group_has_action (G_ACTION_GROUP (application), actions[i]));

  VALENT_TEST_CHECK ("Plugin removes its application actions when destroyed");
  valent_object_destroy (VALENT_OBJECT (extension));
  for (size_t i = 0; i < G_N_ELEMENTS (actions); i++)
    g_assert_false (g_action_group_has_action (G_ACTION_GROUP (application), actions[i]));

  g_application_set_default (NULL);
  v_await_finalize_object (extension);
  v_await_finalize_object (valent_device_manager_get_default ());
  v_await_finalize_object (application);
}

int
main (int   argc,
      char *argv[])
{
  valent_test_gnome_init (&argc, &argv, NULL);

  g_test_add_func ("/plugins/gnome/application",
                   test_gnome_application);
  g_test_add_func ("/plugins/gnome/application/actions",
                   test_gnome_application_actions);

  return g_test_run ();
}

