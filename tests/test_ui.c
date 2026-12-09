/* Drives the real window without a person at the controls: opens trees,
 * selects people through the list, and reads back what the window shows. */

#include <glib/gstdio.h>
#include <gtk/gtk.h>
#include <string.h>

#include "personcell.h"
#include "session.h"
#include "window.h"

#define FIXTURE FIXTURE_DIR "/family.ged"

static GtkApplication *application;

static gboolean
stop_waiting (gpointer user_data)
{
  *(gboolean *) user_data = TRUE;
  return G_SOURCE_REMOVE;
}

/* Lets the window lay itself out, draw, and run anything it deferred. */
static void
settle (void)
{
  gboolean done = FALSE;
  g_timeout_add (150, stop_waiting, &done);
  while (!done)
    g_main_context_iteration (NULL, TRUE);
}

/* Starts the viewer as if nothing had been open before. */
static void
forget_session (void)
{
  char *file = ka_session_file ();
  g_remove (file);
  g_free (file);
}

static KaWindow *
open_window (const char *path)
{
  forget_session ();
  KaWindow *window = ka_window_new (application);
  gtk_widget_show (GTK_WIDGET (ka_window_get_window (window)));
  if (path != NULL)
    g_assert_true (ka_window_open_path (window, path));
  settle ();
  return window;
}

static void
close_window (KaWindow *window)
{
  gtk_widget_destroy (GTK_WIDGET (ka_window_get_window (window)));
  settle ();
}

static char *
write_temp (const char *contents)
{
  GError *error = NULL;
  char *path = NULL;
  int fd = g_file_open_tmp ("kinship-atlas-XXXXXX.ged", &path, &error);
  g_assert_no_error (error);
  g_close (fd, NULL);
  g_file_set_contents (path, contents, -1, &error);
  g_assert_no_error (error);
  return path;
}

/* The visible people list, one "ID Name year" entry per row. */
static char *
people_shown (KaWindow *window)
{
  GtkTreeModel *model = gtk_tree_view_get_model (ka_window_get_people_view (window));
  GString *out = g_string_new (NULL);
  GtkTreeIter iter;

  for (gboolean ok = gtk_tree_model_get_iter_first (model, &iter); ok;
       ok = gtk_tree_model_iter_next (model, &iter))
    {
      char *name, *year, *id;
      gtk_tree_model_get (model, &iter, KA_PEOPLE_NAME, &name, KA_PEOPLE_YEAR, &year,
                          KA_PEOPLE_ID, &id, -1);
      g_string_append_printf (out, "%s%s %s %s", out->len > 0 ? "; " : "", id, name, year);
      g_free (name);
      g_free (year);
      g_free (id);
    }
  return g_string_free (out, FALSE);
}

/* The relatives panel: "Group: ID Name year (relationship), ...; Group: ...". */
static char *
relatives_shown (KaWindow *window)
{
  GtkTreeModel *model = gtk_tree_view_get_model (ka_window_get_relatives_view (window));
  GString *out = g_string_new (NULL);
  GtkTreeIter group, row;

  for (gboolean ok = gtk_tree_model_get_iter_first (model, &group); ok;
       ok = gtk_tree_model_iter_next (model, &group))
    {
      char *title;
      gtk_tree_model_get (model, &group, KA_RELATIVES_LABEL, &title, -1);
      g_string_append_printf (out, "%s%s:", out->len > 0 ? "; " : "", title);
      g_free (title);

      gboolean first = TRUE;
      for (gboolean more = gtk_tree_model_iter_children (model, &row, &group); more;
           more = gtk_tree_model_iter_next (model, &row))
        {
          char *name, *year, *id, *label;
          gtk_tree_model_get (model, &row, KA_RELATIVES_NAME, &name, KA_RELATIVES_YEAR, &year,
                              KA_RELATIVES_ID, &id, KA_RELATIVES_LABEL, &label, -1);
          g_string_append_printf (out, "%s %s %s %s (%s)", first ? "" : ",", id, name, year, label);
          first = FALSE;
          g_free (name);
          g_free (year);
          g_free (id);
          g_free (label);
        }
    }
  return g_string_free (out, FALSE);
}

static void
assert_people_shown (KaWindow *window, const char *expected)
{
  char *actual = people_shown (window);
  g_assert_cmpstr (actual, ==, expected);
  g_free (actual);
}

static void
assert_relatives_shown (KaWindow *window, const char *expected)
{
  char *actual = relatives_shown (window);
  g_assert_cmpstr (actual, ==, expected);
  g_free (actual);
}

/* Selects the list row with this record ID, as a click on it would. */
static void
click_person (KaWindow *window, const char *id)
{
  GtkTreeView *view = ka_window_get_people_view (window);
  GtkTreeModel *model = gtk_tree_view_get_model (view);
  GtkTreeIter iter;

  for (gboolean ok = gtk_tree_model_get_iter_first (model, &iter); ok;
       ok = gtk_tree_model_iter_next (model, &iter))
    {
      char *row_id;
      gtk_tree_model_get (model, &iter, KA_PEOPLE_ID, &row_id, -1);
      gboolean match = strcmp (row_id, id) == 0;
      g_free (row_id);
      if (match)
        {
          gtk_tree_selection_select_iter (gtk_tree_view_get_selection (view), &iter);
          settle ();
          return;
        }
    }
  g_error ("person %s is not in the list", id);
}

static const char *
listed_selection (KaWindow *window)
{
  static char id_buffer[64];
  GtkTreeModel *model;
  GtkTreeIter iter;
  char *id;

  if (!gtk_tree_selection_get_selected (
        gtk_tree_view_get_selection (ka_window_get_people_view (window)), &model, &iter))
    return NULL;
  gtk_tree_model_get (model, &iter, KA_PEOPLE_ID, &id, -1);
  g_strlcpy (id_buffer, id, sizeof id_buffer);
  g_free (id);
  return id_buffer;
}

static char *
chart_shown (KaWindow *window)
{
  GPtrArray *people = ka_chart_get_people (ka_window_get_chart (window));
  GString *out = g_string_new (NULL);
  for (guint i = 0; i < people->len; i++)
    g_string_append_printf (out, "%s%s", i > 0 ? " " : "",
                            ((KaPerson *) g_ptr_array_index (people, i))->id);
  g_ptr_array_unref (people);
  return g_string_free (out, FALSE);
}

static void
assert_chart_shown (KaWindow *window, const char *expected)
{
  char *actual = chart_shown (window);
  g_assert_cmpstr (actual, ==, expected);
  g_free (actual);
}

/* ---- tests ------------------------------------------------------------- */

static void
test_empty_window (void)
{
  KaWindow *window = open_window (NULL);
  g_assert_null (ka_window_get_tree (window));
  g_assert_null (ka_window_get_selected (window));
  g_assert_null (ka_window_get_notice (window));
  g_assert_cmpstr (gtk_window_get_title (ka_window_get_window (window)), ==, "Kinship Atlas");
  close_window (window);
}

static void
test_open_lists_both_adas (void)
{
  KaWindow *window = open_window (FIXTURE);

  assert_people_shown (window,
                       "I1 Ada Moss b. 1850; I5 Ada Moss b. 1904; I4 Clara Lane b. 1880; "
                       "I2 Ellis Reed b. 1847; I3 Robin Moss b. 1876");
  g_assert_null (ka_window_get_selected (window));
  g_assert_null (listed_selection (window));
  g_assert_null (ka_window_get_notice (window));
  g_assert_cmpstr (gtk_window_get_title (ka_window_get_window (window)), ==,
                   "family.ged - Kinship Atlas");
  close_window (window);
}

static void
test_select_each_ada (void)
{
  KaWindow *window = open_window (FIXTURE);

  click_person (window, "I1");
  g_assert_cmpstr (ka_window_get_selected (window)->id, ==, "I1");
  g_assert_cmpstr (gtk_window_get_title (ka_window_get_window (window)), ==,
                   "Ada Moss (b. 1850) - family.ged - Kinship Atlas");
  assert_relatives_shown (window,
                          "Partners: I2 Ellis Reed b. 1847 (Husband); "
                          "Children: I3 Robin Moss b. 1876 (Son); "
                          "Grandchildren: I5 Ada Moss b. 1904 (Grandchild); "
                          "Family by marriage: I4 Clara Lane b. 1880 (Daughter-in-law)");
  assert_chart_shown (window, "I1 I2 I3 I5");

  click_person (window, "I5");
  g_assert_cmpstr (ka_window_get_selected (window)->id, ==, "I5");
  g_assert_cmpstr (gtk_window_get_title (ka_window_get_window (window)), ==,
                   "Ada Moss (b. 1904) - family.ged - Kinship Atlas");
  assert_relatives_shown (window,
                          "Parents: I3 Robin Moss b. 1876 (Father), "
                          "I4 Clara Lane b. 1880 (Mother); "
                          "Grandparents: I2 Ellis Reed b. 1847 (Grandfather), "
                          "I1 Ada Moss b. 1850 (Grandmother)");
  assert_chart_shown (window, "I5 I3 I2 I1 I4");
  close_window (window);
}

static void
test_relatives_keep_both_adas_apart (void)
{
  KaWindow *window = open_window (FIXTURE);

  click_person (window, "I3");
  assert_relatives_shown (window,
                          "Parents: I2 Ellis Reed b. 1847 (Father), "
                          "I1 Ada Moss b. 1850 (Mother); "
                          "Partners: I4 Clara Lane b. 1880 (Wife); "
                          "Children: I5 Ada Moss b. 1904 (Child)");
  assert_chart_shown (window, "I3 I2 I1 I4 I5");

  click_person (window, "I4");
  assert_relatives_shown (window,
                          "Partners: I3 Robin Moss b. 1876 (Husband); "
                          "Children: I5 Ada Moss b. 1904 (Child); "
                          "Family by marriage: I2 Ellis Reed b. 1847 (Father-in-law), "
                          "I1 Ada Moss b. 1850 (Mother-in-law)");
  close_window (window);
}

static void
test_search (void)
{
  KaWindow *window = open_window (FIXTURE);

  ka_window_set_search (window, "ada");
  assert_people_shown (window, "I1 Ada Moss b. 1850; I5 Ada Moss b. 1904");
  ka_window_set_search (window, "  MOSS   1904 ");
  assert_people_shown (window, "I5 Ada Moss b. 1904");
  ka_window_set_search (window, "i4");
  assert_people_shown (window, "I4 Clara Lane b. 1880");
  ka_window_set_search (window, "nobody");
  assert_people_shown (window, "");
  g_assert_null (ka_window_get_selected (window));

  /* A search that hides the selected person leaves them on show, and they
   * are selected in the list again once they are back in it. */
  ka_window_set_search (window, "");
  click_person (window, "I3");
  ka_window_set_search (window, "ada");
  g_assert_cmpstr (ka_window_get_selected (window)->id, ==, "I3");
  g_assert_null (listed_selection (window));
  ka_window_set_search (window, "mo");
  g_assert_cmpstr (listed_selection (window), ==, "I3");

  /* Moving to a relative the search is hiding clears the search. */
  ka_window_set_search (window, "robin");
  ka_window_select_person (window, ka_tree_find (ka_window_get_tree (window), "I5"));
  settle ();
  g_assert_cmpstr (ka_window_get_selected (window)->id, ==, "I5");
  g_assert_cmpstr (listed_selection (window), ==, "I5");
  assert_people_shown (window,
                       "I1 Ada Moss b. 1850; I5 Ada Moss b. 1904; I4 Clara Lane b. 1880; "
                       "I2 Ellis Reed b. 1847; I3 Robin Moss b. 1876");
  close_window (window);
}

static void
test_clicking_a_relative_shows_them (void)
{
  KaWindow *window = open_window (FIXTURE);
  GtkTreeView *relatives = ka_window_get_relatives_view (window);

  click_person (window, "I5");
  /* Second group (grandparents), second row: the elder Ada. */
  GtkTreePath *path = gtk_tree_path_new_from_indices (1, 1, -1);
  gtk_tree_view_row_activated (relatives, path, gtk_tree_view_get_column (relatives, 0));
  gtk_tree_path_free (path);
  settle ();

  g_assert_cmpstr (ka_window_get_selected (window)->id, ==, "I1");
  g_assert_cmpstr (listed_selection (window), ==, "I1");

  /* Group headings are not people. */
  path = gtk_tree_path_new_from_indices (0, -1);
  gtk_tree_view_row_activated (relatives, path, gtk_tree_view_get_column (relatives, 0));
  gtk_tree_path_free (path);
  settle ();
  g_assert_cmpstr (ka_window_get_selected (window)->id, ==, "I1");
  close_window (window);
}

/* Presses and releases the mouse on a row of the relatives panel. The
 * pointer is only moved when it is not already there, so a second click on
 * the same row arrives the way it does from a hand that has not moved. */
static void
click_relative_row (KaWindow *window, int group, int row)
{
  GtkTreeView *view = ka_window_get_relatives_view (window);
  GtkTreePath *path = gtk_tree_path_new_from_indices (group, row, -1);
  GdkRectangle area;

  gtk_tree_view_get_cell_area (view, path, gtk_tree_view_get_column (view, 0), &area);
  gtk_tree_path_free (path);
  g_assert_cmpint (area.height, >, 0);

  GdkWindow *rows = gtk_tree_view_get_bin_window (view);
  int x = area.x + area.width / 2, y = area.y + area.height / 2;
  g_assert_true (gdk_test_simulate_button (rows, x, y, 1, 0, GDK_BUTTON_PRESS));
  settle ();
  g_assert_true (gdk_test_simulate_button (rows, x, y, 1, 0, GDK_BUTTON_RELEASE));
  settle ();
}

/* Simulated clicks carry no timestamps, so GDK cannot tell how far apart
 * they were. Say outright whether a repeated click counts as a double-click:
 * 0 means never, a long time means always. */
static void
set_double_click_time (int milliseconds)
{
  g_object_set (gtk_settings_get_default (), "gtk-double-click-time", milliseconds, NULL);
}

static void
test_following_relatives_with_the_mouse (void)
{
  KaWindow *window = open_window (FIXTURE);
  set_double_click_time (0);

  /* From the younger Ada to a parent, then to that parent's own parents,
   * who appear where the pointer already is. */
  click_person (window, "I5");
  click_relative_row (window, 0, 0);
  g_assert_cmpstr (ka_window_get_selected (window)->id, ==, "I3");
  g_assert_cmpstr (listed_selection (window), ==, "I3");
  assert_relatives_shown (window,
                          "Parents: I2 Ellis Reed b. 1847 (Father), "
                          "I1 Ada Moss b. 1850 (Mother); "
                          "Partners: I4 Clara Lane b. 1880 (Wife); "
                          "Children: I5 Ada Moss b. 1904 (Child)");

  click_relative_row (window, 0, 1);
  g_assert_cmpstr (ka_window_get_selected (window)->id, ==, "I1");
  g_assert_cmpstr (listed_selection (window), ==, "I1");

  /* The elder Ada's first relative is her husband, in the same place as her
   * own row was a moment ago: the pointer has not moved since. */
  click_relative_row (window, 0, 0);
  g_assert_cmpstr (ka_window_get_selected (window)->id, ==, "I2");

  /* And his first relative, again without moving, is the elder Ada. */
  click_relative_row (window, 0, 0);
  g_assert_cmpstr (ka_window_get_selected (window)->id, ==, "I1");
  set_double_click_time (400);
  close_window (window);
}

static void
test_double_click_opens_one_relative (void)
{
  KaWindow *window = open_window (FIXTURE);
  set_double_click_time (60000);

  /* The second click of a double-click lands on whoever is in that place in
   * the new list. It must not carry on to them. */
  click_person (window, "I1");
  click_relative_row (window, 0, 0);
  click_relative_row (window, 0, 0);
  g_assert_cmpstr (ka_window_get_selected (window)->id, ==, "I2");
  set_double_click_time (0);

  /* Headings do nothing when clicked. */
  GtkTreeView *view = ka_window_get_relatives_view (window);
  GtkTreePath *heading = gtk_tree_path_new_from_indices (1, -1);
  GdkRectangle area;
  gtk_tree_view_get_cell_area (view, heading, gtk_tree_view_get_column (view, 0), &area);
  gtk_tree_path_free (heading);
  GdkWindow *rows = gtk_tree_view_get_bin_window (view);
  gdk_test_simulate_button (rows, area.x + 40, area.y + area.height / 2, 1, 0, GDK_BUTTON_PRESS);
  settle ();
  gdk_test_simulate_button (rows, area.x + 40, area.y + area.height / 2, 1, 0, GDK_BUTTON_RELEASE);
  settle ();
  g_assert_cmpstr (ka_window_get_selected (window)->id, ==, "I2");
  set_double_click_time (400);
  close_window (window);
}

static void
test_file_that_cannot_be_opened (void)
{
  KaWindow *window = open_window (FIXTURE);
  char *letter = write_temp ("Dear Ada,\nthank you for the letter.\n");

  click_person (window, "I5");
  g_assert_false (ka_window_open_path (window, letter));
  settle ();
  g_assert_nonnull (strstr (ka_window_get_notice (window), "does not look like a GEDCOM"));

  /* The tree that was open is still there, with its selection. */
  g_assert_cmpuint (ka_window_get_tree (window)->people->len, ==, 5);
  g_assert_cmpstr (ka_window_get_selected (window)->id, ==, "I5");

  g_assert_false (ka_window_open_path (window, FIXTURE_DIR "/no-such-file.ged"));
  g_assert_cmpstr (ka_window_get_notice (window), ==,
                   "\u201cno-such-file.ged\u201d could not be opened: No such file or directory.");

  g_assert_true (ka_window_open_path (window, FIXTURE));
  g_assert_null (ka_window_get_notice (window));

  g_remove (letter);
  g_free (letter);
  close_window (window);
}

static void
test_opening_another_tree_replaces_everything (void)
{
  KaWindow *window = open_window (FIXTURE);
  char *other = write_temp (
    "0 HEAD\n"
    "0 @X1@ INDI\n1 NAME Ada /Moss/\n1 FAMS @F9@\n"
    "0 @X2@ INDI\n"
    "0 TRLR\n");

  click_person (window, "I3");
  ka_window_set_search (window, "robin");
  g_assert_true (ka_window_open_path (window, other));
  settle ();

  g_assert_null (ka_window_get_selected (window));
  assert_people_shown (window, "X1 Ada Moss no dates; X2 Unnamed person no dates");
  assert_relatives_shown (window, "");
  assert_chart_shown (window, "");
  g_assert_nonnull (strstr (ka_window_get_notice (window), "family F9 that is not in the file"));

  click_person (window, "X2");
  assert_relatives_shown (window, "");
  assert_chart_shown (window, "X2");
  g_assert_true (g_str_has_prefix (gtk_window_get_title (ka_window_get_window (window)),
                                   "Unnamed person (X2) - "));

  g_remove (other);
  g_free (other);
  close_window (window);
}

/* Draws one row of the relatives panel at the given width and returns its
 * pixels. */
static cairo_surface_t *
draw_relative_row (GtkWidget *view, int width, const char *name, const char *year,
                   const char *id)
{
  GtkCellRenderer *cell = g_object_ref_sink (ka_person_cell_new (TRUE));
  int height;
  gtk_cell_renderer_get_preferred_height (cell, view, NULL, &height);

  cairo_surface_t *surface = cairo_image_surface_create (CAIRO_FORMAT_ARGB32, width, height);
  cairo_t *cr = cairo_create (surface);
  GdkRectangle area = { 0, 0, width, height };

  g_object_set (cell, "name", name, "year", year, "detail", "Daughter", "record-id", id, NULL);
  gtk_cell_renderer_render (cell, cr, view, &area, &area, 0);
  cairo_destroy (cr);
  cairo_surface_flush (surface);
  g_object_unref (cell);
  return surface;
}

/* Draws one list row at the given width and returns its pixels. */
static cairo_surface_t *
draw_row (GtkWidget *view, int width, const char *name, const char *year)
{
  GtkCellRenderer *cell = g_object_ref_sink (ka_person_cell_new (FALSE));
  int height;
  gtk_cell_renderer_get_preferred_height (cell, view, NULL, &height);

  cairo_surface_t *surface = cairo_image_surface_create (CAIRO_FORMAT_ARGB32, width, height);
  cairo_t *cr = cairo_create (surface);
  GdkRectangle area = { 0, 0, width, height };

  g_object_set (cell, "name", name, "year", year, "record-id", "I1", NULL);
  gtk_cell_renderer_render (cell, cr, view, &area, &area, 0);
  cairo_destroy (cr);
  cairo_surface_flush (surface);
  g_object_unref (cell);
  return surface;
}

static gboolean
same_pixels (cairo_surface_t *a, cairo_surface_t *b)
{
  gsize size = (gsize) cairo_image_surface_get_stride (a) * cairo_image_surface_get_height (a);
  return memcmp (cairo_image_surface_get_data (a), cairo_image_surface_get_data (b), size) == 0;
}

static void
test_year_stays_visible_beside_a_long_name (void)
{
  KaWindow *window = open_window (FIXTURE);
  GtkWidget *view = GTK_WIDGET (ka_window_get_people_view (window));
  const char *name = "Wilhelmina Bartholomea Featherstonehaugh Vanderbilt-Montgomery";

  /* Two namesakes whose name is far too long for the row still look
   * different, because the name is cut short and the year is not. */
  cairo_surface_t *elder = draw_row (view, 260, name, "b. 1850");
  cairo_surface_t *younger = draw_row (view, 260, name, "b. 1904");
  cairo_surface_t *elder_again = draw_row (view, 260, name, "b. 1850");
  g_assert_true (same_pixels (elder, elder_again));
  g_assert_false (same_pixels (elder, younger));
  cairo_surface_destroy (elder);
  cairo_surface_destroy (younger);
  cairo_surface_destroy (elder_again);

  /* Screen readers are told the year along with the name. */
  GtkCellRenderer *cell = g_object_ref_sink (ka_person_cell_new (TRUE));
  char *spoken;
  g_object_set (cell, "name", "Ada Moss", "year", "b. 1904", "detail", "Grandchild",
                "record-id", "I5", NULL);
  g_object_get (cell, "text", &spoken, NULL);
  g_assert_cmpstr (spoken, ==, "Ada Moss, b. 1904, Grandchild, I5");
  g_free (spoken);
  g_object_unref (cell);
  close_window (window);
}

static gboolean
rows_look_different (GtkWidget *view, int width, const char *name, const char *id_a,
                     const char *id_b)
{
  cairo_surface_t *a = draw_relative_row (view, width, name, "b. 1904", id_a);
  cairo_surface_t *b = draw_relative_row (view, width, name, "b. 1904", id_b);
  gboolean different = !same_pixels (a, b);
  cairo_surface_destroy (a);
  cairo_surface_destroy (b);
  return different;
}

static void
test_namesakes_in_one_group_show_their_record_ids (void)
{
  /* Twins: the same name, the same year, the same relationship, one group. */
  char *path = write_temp (
    "0 HEAD\n"
    "0 @I1@ INDI\n1 NAME Clara /Lane/\n1 SEX F\n1 FAMS @F1@\n"
    "0 @I5@ INDI\n1 NAME Ada /Moss/\n1 SEX F\n1 BIRT\n2 DATE 1904\n1 FAMC @F1@\n"
    "0 @I6@ INDI\n1 NAME Ada /Moss/\n1 SEX F\n1 BIRT\n2 DATE 1904\n1 FAMC @F1@\n"
    "0 @F1@ FAM\n1 WIFE @I1@\n1 CHIL @I5@\n1 CHIL @I6@\n"
    "0 TRLR\n");
  KaWindow *window = open_window (path);
  GtkWidget *view = GTK_WIDGET (ka_window_get_relatives_view (window));

  click_person (window, "I1");
  assert_relatives_shown (window,
                          "Children: I5 Ada Moss b. 1904 (Daughter), "
                          "I6 Ada Moss b. 1904 (Daughter)");

  /* Each row opens its own record. */
  set_double_click_time (0);
  click_relative_row (window, 0, 1);
  g_assert_cmpstr (ka_window_get_selected (window)->id, ==, "I6");
  assert_relatives_shown (window,
                          "Parents: I1 Clara Lane no dates (Mother); "
                          "Siblings: I5 Ada Moss b. 1904 (Sister)");
  set_double_click_time (400);

  /* The two rows are drawn differently, and only the ID can be the reason.
   * That holds at the panel's narrowest, for IDs that differ only in their
   * last character, and for long IDs that start the same way. */
  int narrowest;
  gtk_widget_get_preferred_width (gtk_widget_get_parent (view), &narrowest, NULL);
  g_assert_cmpint (narrowest, <=, 300);
  g_assert_true (rows_look_different (view, 300, "Ada Moss", "I5", "I6"));
  g_assert_true (rows_look_different (view, 300, "Ada Moss", "I100234", "I100235"));
  g_assert_true (rows_look_different (view, 300, "Ada Moss", "PERSON-3F2A9C0E-0001",
                                      "PERSON-3F2A9C0E-0002"));
  g_assert_true (rows_look_different (view, 300, "Ada Moss", "0001-PERSON-3F2A9C0E",
                                      "0002-PERSON-3F2A9C0E"));
  g_assert_true (rows_look_different (
    view, 300, "Wilhelmina Bartholomea Featherstonehaugh Vanderbilt-Montgomery", "I100234",
    "I100235"));

  g_remove (path);
  g_free (path);
  close_window (window);
}

static void
test_every_row_has_a_year (void)
{
  char *path = write_temp (
    "0 HEAD\n"
    "0 @I1@ INDI\n1 NAME Ada /Moss/\n1 BIRT\n2 DATE 1850\n1 DEAT\n2 DATE 1912\n1 FAMS @F1@\n"
    "0 @I2@ INDI\n1 NAME Ada /Moss/\n1 BIRT\n2 DATE ABT 1876\n1 FAMC @F1@\n"
    "0 @I3@ INDI\n1 NAME Ada /Moss/\n1 DEAT\n2 DATE 1940\n1 FAMC @F1@\n"
    "0 @I4@ INDI\n1 NAME Ada /Moss/\n1 FAMC @F1@\n"
    "0 @F1@ FAM\n1 WIFE @I1@\n1 CHIL @I2@\n1 CHIL @I3@\n1 CHIL @I4@\n"
    "0 TRLR\n");
  KaWindow *window = open_window (path);

  assert_people_shown (window,
                       "I1 Ada Moss 1850\u20131912; I2 Ada Moss b. c. 1876; "
                       "I3 Ada Moss d. 1940; I4 Ada Moss no dates");
  click_person (window, "I1");
  assert_relatives_shown (window,
                          "Children: I2 Ada Moss b. c. 1876 (Child), "
                          "I3 Ada Moss d. 1940 (Child), I4 Ada Moss no dates (Child)");
  click_person (window, "I4");
  assert_relatives_shown (window,
                          "Parents: I1 Ada Moss 1850\u20131912 (Mother); "
                          "Siblings: I2 Ada Moss b. c. 1876 (Sibling), "
                          "I3 Ada Moss d. 1940 (Sibling)");

  g_remove (path);
  g_free (path);
  close_window (window);
}

/* Closes the viewer and starts it again the way a launch with no file does. */
static KaWindow *
relaunch (KaWindow *window, gboolean *restored)
{
  if (window != NULL)
    close_window (window);
  window = ka_window_new (application);
  gtk_widget_show (GTK_WIDGET (ka_window_get_window (window)));
  gboolean ok = ka_window_restore_session (window);
  if (restored != NULL)
    *restored = ok;
  settle ();
  return window;
}

static void
test_relaunch_brings_back_tree_and_person (void)
{
  gboolean restored;
  KaWindow *window = open_window (FIXTURE);

  /* The younger Ada comes back as the younger Ada. */
  click_person (window, "I5");
  window = relaunch (window, &restored);
  g_assert_true (restored);
  g_assert_cmpuint (ka_window_get_tree (window)->people->len, ==, 5);
  g_assert_cmpstr (ka_window_get_selected (window)->id, ==, "I5");
  g_assert_cmpint (ka_window_get_selected (window)->birth_year, ==, 1904);
  g_assert_cmpstr (listed_selection (window), ==, "I5");
  g_assert_cmpstr (gtk_window_get_title (ka_window_get_window (window)), ==,
                   "Ada Moss (b. 1904) - family.ged - Kinship Atlas");
  assert_relatives_shown (window,
                          "Parents: I3 Robin Moss b. 1876 (Father), "
                          "I4 Clara Lane b. 1880 (Mother); "
                          "Grandparents: I2 Ellis Reed b. 1847 (Grandfather), "
                          "I1 Ada Moss b. 1850 (Grandmother)");
  g_assert_null (ka_window_get_notice (window));

  /* And the elder Ada as the elder Ada, reached here through the panel. */
  ka_window_select_person (window, ka_tree_find (ka_window_get_tree (window), "I1"));
  window = relaunch (window, &restored);
  g_assert_true (restored);
  g_assert_cmpstr (ka_window_get_selected (window)->id, ==, "I1");
  g_assert_cmpint (ka_window_get_selected (window)->birth_year, ==, 1850);
  g_assert_cmpstr (listed_selection (window), ==, "I1");

  /* It keeps coming back on later launches without being touched. */
  window = relaunch (window, &restored);
  g_assert_true (restored);
  g_assert_cmpstr (ka_window_get_selected (window)->id, ==, "I1");
  close_window (window);
}

static void
test_relaunch_with_nothing_selected_or_nothing_open (void)
{
  gboolean restored;

  /* A first launch has nothing to go back to and says nothing about it. */
  forget_session ();
  KaWindow *window = relaunch (NULL, &restored);
  g_assert_false (restored);
  g_assert_null (ka_window_get_tree (window));
  g_assert_null (ka_window_get_notice (window));
  close_window (window);

  /* A tree with nobody selected comes back the same way. */
  window = open_window (FIXTURE);
  window = relaunch (window, &restored);
  g_assert_true (restored);
  g_assert_cmpuint (ka_window_get_tree (window)->people->len, ==, 5);
  g_assert_null (ka_window_get_selected (window));
  g_assert_null (listed_selection (window));
  g_assert_null (ka_window_get_notice (window));
  close_window (window);
}

#define TWO_ADAS(elder_id, younger_id) \
  "0 HEAD\n" \
  "0 @" elder_id "@ INDI\n1 NAME Ada /Moss/\n1 BIRT\n2 DATE 1850\n1 FAMS @F1@\n" \
  "0 @" younger_id "@ INDI\n1 NAME Ada /Moss/\n1 BIRT\n2 DATE 1904\n1 FAMC @F1@\n" \
  "0 @F1@ FAM\n1 WIFE @" elder_id "@\n1 CHIL @" younger_id "@\n" \
  "0 TRLR\n"

static void
test_relaunch_after_the_file_was_renumbered (void)
{
  GError *error = NULL;
  gboolean restored;
  char *path = write_temp (TWO_ADAS ("I1", "I5"));
  KaWindow *window = open_window (path);

  click_person (window, "I5");
  g_assert_cmpint (ka_window_get_selected (window)->birth_year, ==, 1904);
  close_window (window);

  /* Another program rewrites the file and hands the two Adas each other's
   * record IDs. The younger Ada must still come back as the younger Ada. */
  g_file_set_contents (path, TWO_ADAS ("I5", "I1"), -1, &error);
  g_assert_no_error (error);
  window = relaunch (NULL, &restored);
  g_assert_true (restored);
  g_assert_cmpstr (ka_window_get_selected (window)->id, ==, "I1");
  g_assert_cmpint (ka_window_get_selected (window)->birth_year, ==, 1904);
  g_assert_cmpstr (listed_selection (window), ==, "I1");
  g_assert_null (ka_window_get_notice (window));
  close_window (window);

  /* If she is no longer in the file, nobody is picked in her place. */
  g_file_set_contents (path, "0 HEAD\n0 @I1@ INDI\n1 NAME Ada /Moss/\n1 BIRT\n2 DATE 1850\n"
                             "0 @I5@ INDI\n1 NAME Kit /Moss/\n0 TRLR\n", -1, &error);
  g_assert_no_error (error);
  window = relaunch (NULL, &restored);
  g_assert_true (restored);
  g_assert_cmpuint (ka_window_get_tree (window)->people->len, ==, 2);
  g_assert_null (ka_window_get_selected (window));
  g_assert_cmpstr (ka_window_get_notice (window), ==,
                   "Ada Moss (record I1) was open last time but could not be found in this tree.");
  close_window (window);

  g_remove (path);
  g_free (path);
}

static void
test_relaunch_when_the_tree_is_gone (void)
{
  gboolean restored;
  char *path = write_temp (TWO_ADAS ("I1", "I5"));
  KaWindow *window = open_window (path);

  click_person (window, "I5");
  close_window (window);
  g_remove (path);

  window = relaunch (NULL, &restored);
  g_assert_false (restored);
  g_assert_null (ka_window_get_tree (window));
  g_assert_null (ka_window_get_selected (window));
  char *expected = g_strdup_printf ("The tree that was open last time, \u201c%s\u201d, could not "
                                    "be opened: No such file or directory.", path);
  g_assert_cmpstr (ka_window_get_notice (window), ==, expected);
  g_free (expected);

  /* The file coming back (a drive plugged in again) restores everything. */
  GError *error = NULL;
  g_file_set_contents (path, TWO_ADAS ("I1", "I5"), -1, &error);
  g_assert_no_error (error);
  window = relaunch (window, &restored);
  g_assert_true (restored);
  g_assert_cmpstr (ka_window_get_selected (window)->id, ==, "I5");
  close_window (window);

  g_remove (path);
  g_free (path);
}

static void
test_relaunch_scrolls_the_list_to_the_person (void)
{
  GString *text = g_string_new ("0 HEAD\n");
  for (int i = 0; i < 400; i++)
    g_string_append_printf (text, "0 @I%d@ INDI\n1 NAME Ada /Moss/\n1 BIRT\n2 DATE %d\n",
                            i, 1500 + i);
  char *path = write_temp (text->str);
  g_string_free (text, TRUE);

  gboolean restored;
  KaWindow *window = open_window (path);
  ka_window_select_person (window, ka_tree_find (ka_window_get_tree (window), "I250"));
  window = relaunch (window, &restored);
  g_assert_true (restored);
  g_assert_cmpstr (ka_window_get_selected (window)->id, ==, "I250");

  /* Her row, the 251st of 400 Ada Mosses, is on screen. */
  GtkTreeView *view = ka_window_get_people_view (window);
  GtkTreePath *first = NULL, *last = NULL;
  g_assert_true (gtk_tree_view_get_visible_range (view, &first, &last));
  g_assert_cmpint (gtk_tree_path_get_indices (first)[0], <=, 250);
  g_assert_cmpint (gtk_tree_path_get_indices (last)[0], >=, 250);
  g_assert_cmpint (gtk_tree_path_get_indices (last)[0] - gtk_tree_path_get_indices (first)[0], <, 100);
  gtk_tree_path_free (first);
  gtk_tree_path_free (last);
  close_window (window);

  g_remove (path);
  g_free (path);
}

static void
test_another_tree_does_not_inherit_the_person (void)
{
  gboolean restored;
  char *other = write_temp (TWO_ADAS ("I1", "I5"));
  KaWindow *window = open_window (FIXTURE);

  /* The other tree also has a record I5 named Ada Moss. */
  click_person (window, "I5");
  g_assert_true (ka_window_open_path (window, other));
  settle ();
  g_assert_null (ka_window_get_selected (window));
  g_assert_null (ka_window_get_notice (window));

  /* The tree opened most recently is the one that comes back. */
  window = relaunch (window, &restored);
  g_assert_true (restored);
  g_assert_cmpuint (ka_window_get_tree (window)->people->len, ==, 2);
  g_assert_null (ka_window_get_selected (window));

  /* Opening the tree already open, to pick up changes, keeps the person. */
  click_person (window, "I1");
  g_assert_true (ka_window_open_path (window, other));
  settle ();
  g_assert_cmpstr (ka_window_get_selected (window)->id, ==, "I1");
  close_window (window);

  g_remove (other);
  g_free (other);
}

int
main (int argc, char **argv)
{
  /* Keep the remembered session of these tests away from the user's own. */
  char *state = g_dir_make_tmp ("kinship-atlas-test-XXXXXX", NULL);
  g_assert_nonnull (state);
  g_setenv ("XDG_STATE_HOME", state, TRUE);

  gtk_test_init (&argc, &argv, NULL);

  GError *error = NULL;
  application = gtk_application_new ("org.kinshipatlas.ViewerTest", G_APPLICATION_NON_UNIQUE);
  g_application_register (G_APPLICATION (application), NULL, &error);
  g_assert_no_error (error);

  g_test_add_func ("/window/empty", test_empty_window);
  g_test_add_func ("/window/open-lists-both-adas", test_open_lists_both_adas);
  g_test_add_func ("/window/select-each-ada", test_select_each_ada);
  g_test_add_func ("/window/relatives-keep-both-adas-apart", test_relatives_keep_both_adas_apart);
  g_test_add_func ("/window/search", test_search);
  g_test_add_func ("/window/clicking-a-relative", test_clicking_a_relative_shows_them);
  g_test_add_func ("/window/following-relatives", test_following_relatives_with_the_mouse);
  g_test_add_func ("/window/double-click-relative", test_double_click_opens_one_relative);
  g_test_add_func ("/window/unreadable-file", test_file_that_cannot_be_opened);
  g_test_add_func ("/window/another-tree", test_opening_another_tree_replaces_everything);
  g_test_add_func ("/window/year-beside-long-name", test_year_stays_visible_beside_a_long_name);
  g_test_add_func ("/window/every-row-has-a-year", test_every_row_has_a_year);
  g_test_add_func ("/window/namesakes-in-one-group", test_namesakes_in_one_group_show_their_record_ids);

  g_test_add_func ("/session/tree-and-person", test_relaunch_brings_back_tree_and_person);
  g_test_add_func ("/session/nothing-to-restore", test_relaunch_with_nothing_selected_or_nothing_open);
  g_test_add_func ("/session/renumbered-file", test_relaunch_after_the_file_was_renumbered);
  g_test_add_func ("/session/missing-file", test_relaunch_when_the_tree_is_gone);
  g_test_add_func ("/session/list-scrolled-to-person", test_relaunch_scrolls_the_list_to_the_person);
  g_test_add_func ("/session/another-tree", test_another_tree_does_not_inherit_the_person);

  int status = g_test_run ();
  g_object_unref (application);

  forget_session ();
  char *folder = g_build_filename (state, "kinship-atlas", NULL);
  g_rmdir (folder);
  g_rmdir (state);
  g_free (folder);
  g_free (state);
  return status;
}
