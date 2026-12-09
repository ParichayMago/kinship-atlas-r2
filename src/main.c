#include <gtk/gtk.h>

#include "window.h"

static KaWindow *
main_window (GtkApplication *application, gboolean *created)
{
  GtkWindow *existing = gtk_application_get_active_window (application);
  if (created != NULL)
    *created = existing == NULL;
  if (existing != NULL)
    return g_object_get_data (G_OBJECT (existing), "ka-window");
  return ka_window_new (application);
}

/* Started without a file: carry on from where the last run stopped. */
static void
on_activate (GApplication *application, gpointer user_data)
{
  (void) user_data;
  gboolean created;
  KaWindow *window = main_window (GTK_APPLICATION (application), &created);

  gtk_window_present (ka_window_get_window (window));
  if (created)
    ka_window_restore_session (window);
}

static void
on_open (GApplication *application, GFile **files, int n_files, const char *hint,
         gpointer user_data)
{
  (void) hint;
  (void) user_data;
  KaWindow *window = main_window (GTK_APPLICATION (application), NULL);

  gtk_window_present (ka_window_get_window (window));
  if (n_files > 0)
    {
      char *path = g_file_get_path (files[0]);
      if (path != NULL)
        ka_window_open_path (window, path);
      g_free (path);
    }
}

static void
quit_action (GSimpleAction *action, GVariant *parameter, gpointer user_data)
{
  (void) action;
  (void) parameter;
  GtkApplication *application = user_data;

  /* Close the windows rather than dropping them, so each one finishes
   * writing down what was open. */
  GList *windows = g_list_copy (gtk_application_get_windows (application));
  for (GList *l = windows; l != NULL; l = l->next)
    gtk_widget_destroy (l->data);
  g_list_free (windows);
  g_application_quit (G_APPLICATION (application));
}

static void
on_startup (GApplication *application, gpointer user_data)
{
  (void) user_data;
  static const GActionEntry actions[] = {
    { .name = "quit", .activate = quit_action },
  };
  static const char *open_accels[] = { "<Primary>o", NULL };
  static const char *find_accels[] = { "<Primary>f", NULL };
  static const char *quit_accels[] = { "<Primary>q", NULL };
  GtkApplication *app = GTK_APPLICATION (application);

  g_action_map_add_action_entries (G_ACTION_MAP (application), actions,
                                   G_N_ELEMENTS (actions), application);
  gtk_application_set_accels_for_action (app, "win.open", open_accels);
  gtk_application_set_accels_for_action (app, "win.find", find_accels);
  gtk_application_set_accels_for_action (app, "app.quit", quit_accels);
}

int
main (int argc, char **argv)
{
  GtkApplication *application = gtk_application_new (
    "org.kinshipatlas.Viewer", G_APPLICATION_HANDLES_OPEN | G_APPLICATION_NON_UNIQUE);

  g_set_application_name ("Kinship Atlas");
  g_signal_connect (application, "startup", G_CALLBACK (on_startup), NULL);
  g_signal_connect (application, "activate", G_CALLBACK (on_activate), NULL);
  g_signal_connect (application, "open", G_CALLBACK (on_open), NULL);

  int status = g_application_run (G_APPLICATION (application), argc, argv);
  g_object_unref (application);
  return status;
}
