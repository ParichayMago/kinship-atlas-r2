/* Drives the real window without a person at the controls: opens trees,
 * selects people through the list, and reads back what the window shows. */

#include <glib/gstdio.h>
#include <gtk/gtk.h>
#include <string.h>

#include "lineup.h"
#include "personcell.h"
#include "session.h"
#include "source.h"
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

/* Opens a tree as if nobody in it had ever been marked as uncertain. */
static void
forget_lineups (const char *path)
{
  char *file = ka_lineups_file (path);
  g_remove (file);
  g_free (file);
}

/* And as if no source had ever been attached to anyone in it. */
static void
forget_sources (const char *path)
{
  char *file = ka_sources_file (path);
  g_remove (file);
  g_free (file);
}

static KaWindow *
open_window (const char *path)
{
  forget_session ();
  if (path != NULL)
    {
      forget_lineups (path);
      forget_sources (path);
    }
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

/* A list of relatives: "Group: ID Name year (relationship), ...; Group: ...". */
static char *
relatives_listed (GtkTreeView *view)
{
  GtkTreeModel *model = gtk_tree_view_get_model (view);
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

/* The relatives panel. */
static char *
relatives_shown (KaWindow *window)
{
  return relatives_listed (ka_window_get_relatives_view (window));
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

/* ---- line-ups ---------------------------------------------------------- */

static void
find_named_in (GtkWidget *widget, gpointer user_data)
{
  gpointer *search = user_data;   /* { name, found } */

  if (search[1] != NULL)
    return;
  if (strcmp (gtk_widget_get_name (widget), search[0]) == 0)
    search[1] = widget;
  else if (GTK_IS_CONTAINER (widget))
    gtk_container_foreach (GTK_CONTAINER (widget), find_named_in, search);
}

/* The first widget with this name inside `root`, or NULL. */
static GtkWidget *
find_named (GtkWidget *root, const char *name)
{
  gpointer search[2] = { (gpointer) name, NULL };
  if (root != NULL)
    find_named_in (root, search);
  return search[1];
}

/* The line-up about the person with this record ID, as shown for whoever is
 * selected, or NULL. */
static GtkWidget *
lineup_widget (KaWindow *window, const char *place_id)
{
  char *name = g_strdup_printf ("lineup-%s", place_id);
  GtkWidget *lineup = find_named (ka_window_get_person_heading (window), name);
  g_free (name);
  return lineup != NULL && gtk_widget_get_mapped (lineup) ? lineup : NULL;
}

static GtkWidget *
card_widget (KaWindow *window, const char *place_id, const char *id)
{
  char *name = g_strdup_printf ("candidate-%s", id);
  GtkWidget *card = find_named (lineup_widget (window, place_id), name);
  g_free (name);
  return card;
}

/* Waits for a record to appear in a line-up. Adding one closes the list it
 * was picked from first, which takes a moment longer than settle () allows
 * for on a slow machine. */
static void
wait_for_card (KaWindow *window, const char *place_id, const char *id)
{
  for (int i = 0; i < 40 && card_widget (window, place_id, id) == NULL; i++)
    settle ();
  g_assert_nonnull (card_widget (window, place_id, id));
  settle ();
}

static const char *
label_text (GtkWidget *root, const char *name)
{
  GtkWidget *label = find_named (root, name);
  g_assert_nonnull (label);
  g_assert_true (gtk_widget_get_mapped (label));
  return gtk_label_get_text (GTK_LABEL (label));
}

/* Presses a button the way a click does, which only works on a button that
 * is on screen and enabled. */
static void
press (GtkWidget *button)
{
  g_assert_nonnull (button);
  g_assert_true (gtk_widget_get_mapped (button));
  g_assert_true (gtk_widget_is_sensitive (button));
  gtk_button_clicked (GTK_BUTTON (button));
  settle ();
}

static GtkWidget *
mark_button (KaWindow *window)
{
  GtkWidget *button = find_named (ka_window_get_person_heading (window), "mark-uncertain");
  g_assert_nonnull (button);
  return button;
}

static void
press_in_lineup (KaWindow *window, const char *place_id, const char *button)
{
  press (find_named (lineup_widget (window, place_id), button));
}

static void
press_on_card (KaWindow *window, const char *place_id, const char *id, const char *button)
{
  press (find_named (card_widget (window, place_id, id), button));
}

static void
append_card (GtkWidget *card, gpointer user_data)
{
  GString *out = user_data;
  if (!gtk_widget_get_visible (card))
    return;
  g_string_append_printf (out, "%s%s, %s, %s [%s]", out->len > 0 ? "; " : "",
                          label_text (card, "candidate-name"),
                          label_text (card, "candidate-year"),
                          label_text (card, "candidate-record"),
                          label_text (card, "candidate-status"));
}

/* The line that the cards which were not chosen fold into, or NULL when the
 * line-up has none. */
static GtkWidget *
ruled_out_line (KaWindow *window, const char *place_id)
{
  GtkWidget *line = find_named (lineup_widget (window, place_id), "lineup-ruled-out");
  g_assert_true (line == NULL || gtk_widget_get_mapped (line));
  return line;
}

/* The cards of a line-up that are on show, left to right, as "Name, year,
 * Record ID [status]"; then, after " | ", the line the others are folded
 * into when there is one. */
static char *
cards_shown (KaWindow *window, const char *place_id)
{
  GtkWidget *cards = find_named (lineup_widget (window, place_id), "lineup-cards");
  GtkWidget *line = ruled_out_line (window, place_id);
  GString *out = g_string_new (NULL);
  g_assert_nonnull (cards);
  gtk_container_foreach (GTK_CONTAINER (cards), append_card, out);
  if (line != NULL)
    g_string_append_printf (out, " | %s",
                            gtk_label_get_text (GTK_LABEL (gtk_bin_get_child (GTK_BIN (line)))));
  return g_string_free (out, FALSE);
}

static void
assert_cards_shown (KaWindow *window, const char *place_id, const char *expected)
{
  char *actual = cards_shown (window, place_id);
  g_assert_cmpstr (actual, ==, expected);
  g_free (actual);
}

static void
assert_lineup_title (KaWindow *window, const char *place_id, const char *expected)
{
  g_assert_cmpstr (label_text (lineup_widget (window, place_id), "lineup-title"), ==, expected);
}

static GdkRectangle
place_in_window (KaWindow *window, GtkWidget *widget)
{
  GdkRectangle box = { 0, 0, gtk_widget_get_allocated_width (widget),
                       gtk_widget_get_allocated_height (widget) };
  g_assert_true (gtk_widget_translate_coordinates (
                   widget, GTK_WIDGET (ka_window_get_window (window)), 0, 0, &box.x, &box.y));
  return box;
}

/* Both cards are on screen, whole, level with each other, the first to the
 * left of the second. */
static gboolean
are_side_by_side (KaWindow *window, GtkWidget *left, GtkWidget *right)
{
  if (!gtk_widget_get_mapped (left) || !gtk_widget_get_mapped (right))
    return FALSE;

  GdkRectangle a = place_in_window (window, left);
  GdkRectangle b = place_in_window (window, right);
  GdkRectangle heading = place_in_window (window, ka_window_get_person_heading (window));
  return a.y == b.y && a.height == b.height && a.width > 0 && a.height > 0 &&
         a.x + a.width <= b.x &&
         a.x >= heading.x && b.x + b.width <= heading.x + heading.width &&
         a.y >= heading.y && a.y + a.height <= heading.y + heading.height;
}

/* The line-up settles into place over a few rounds of layout, which a slow
 * machine may still be in the middle of. */
static void
assert_side_by_side (KaWindow *window, GtkWidget *left, GtkWidget *right)
{
  g_assert_nonnull (left);
  g_assert_nonnull (right);
  for (int i = 0; i < 40 && !are_side_by_side (window, left, right); i++)
    settle ();
  g_assert_true (are_side_by_side (window, left, right));
}

static const char *
focused_widget (KaWindow *window)
{
  GtkWidget *focus = gtk_window_get_focus (ka_window_get_window (window));
  return focus != NULL ? gtk_widget_get_name (focus) : NULL;
}

/* The records offered by "Add a Record", once it has been opened. */
static GtkTreeView *
adder_list (KaWindow *window, const char *place_id, GtkEntry **entry)
{
  GtkWidget *button = find_named (lineup_widget (window, place_id), "lineup-add");
  g_assert_nonnull (button);
  GtkWidget *box = gtk_bin_get_child (GTK_BIN (gtk_menu_button_get_popover (GTK_MENU_BUTTON (button))));
  GList *children = gtk_container_get_children (GTK_CONTAINER (box));
  g_assert_cmpuint (g_list_length (children), ==, 2);
  if (entry != NULL)
    *entry = GTK_ENTRY (children->data);
  GtkWidget *view = gtk_bin_get_child (GTK_BIN (children->next->data));
  g_list_free (children);
  g_assert_true (gtk_widget_get_mapped (view));
  return GTK_TREE_VIEW (view);
}

static char *
adder_shown (KaWindow *window, const char *place_id)
{
  GtkTreeModel *model = gtk_tree_view_get_model (adder_list (window, place_id, NULL));
  GString *out = g_string_new (NULL);
  GtkTreeIter iter;

  for (gboolean more = gtk_tree_model_get_iter_first (model, &iter); more;
       more = gtk_tree_model_iter_next (model, &iter))
    {
      char *id;
      gtk_tree_model_get (model, &iter, KA_PEOPLE_ID, &id, -1);
      g_string_append_printf (out, "%s%s", out->len > 0 ? " " : "", id);
      g_free (id);
    }
  return g_string_free (out, FALSE);
}

static void
assert_adder_shown (KaWindow *window, const char *place_id, const char *expected)
{
  char *actual = adder_shown (window, place_id);
  g_assert_cmpstr (actual, ==, expected);
  g_free (actual);
}

/* Opens the relatives of a record from its card, as a click on "Relatives"
 * does, and returns what pops up. */
static GtkWidget *
open_card_relatives (KaWindow *window, const char *place_id, const char *id)
{
  GtkWidget *button = find_named (card_widget (window, place_id, id), "candidate-relatives");
  press (button);
  GtkWidget *popover = GTK_WIDGET (gtk_menu_button_get_popover (GTK_MENU_BUTTON (button)));
  for (int i = 0; i < 40 && !gtk_widget_get_mapped (popover); i++)
    settle ();
  g_assert_true (gtk_widget_get_mapped (popover));
  g_assert_true (gtk_widget_get_mapped (find_named (popover, "relatives-title")));
  return popover;
}

static void
assert_card_relatives (GtkWidget *popover, const char *title, const char *expected)
{
  GtkWidget *list = find_named (popover, "relatives-list");
  g_assert_nonnull (list);
  g_assert_cmpstr (label_text (popover, "relatives-title"), ==, title);

  char *actual = relatives_listed (GTK_TREE_VIEW (list));
  g_assert_cmpstr (actual, ==, expected);
  g_assert_true (*expected == '\0' || gtk_widget_get_mapped (list));
  g_free (actual);
}

static void
close_card_relatives (GtkWidget *popover)
{
  gtk_popover_popdown (GTK_POPOVER (popover));
  for (int i = 0; i < 40 && gtk_widget_get_mapped (popover); i++)
    settle ();
  g_assert_false (gtk_widget_get_mapped (popover));
}

/* A click on the line the ruled-out cards are folded into. */
static void
click_ruled_out_line (KaWindow *window, const char *place_id)
{
  press (ruled_out_line (window, place_id));
}

#define FOLDED "\u25b8 Ruled out: "
#define REOPENED "\u25be Ruled out: "

#define ALL_FIVE \
  "I1 Ada Moss b. 1850; I5 Ada Moss b. 1904; I4 Clara Lane b. 1880; " \
  "I2 Ellis Reed b. 1847; I3 Robin Moss b. 1876"

#define ELDER_UNCERTAIN \
  "I1 Ada Moss b. 1850 \u00b7 uncertain; I5 Ada Moss b. 1904; I4 Clara Lane b. 1880; " \
  "I2 Ellis Reed b. 1847; I3 Robin Moss b. 1876"

/* The elder Ada's line-up while undecided. The younger is her grandchild. */
#define BOTH_ADAS \
  "Ada Moss, b. 1850, Record I1 [In the tree now]; " \
  "Ada Moss, b. 1904, Record I5 [\u2717 Cannot be this person]"

/* Tom and Mary have a child, Jo. A second Mary, with a father of her own, is
 * in the file but not in that family: she could be the first. */
#define TWO_MARYS \
  "0 HEAD\n" \
  "0 @I1@ INDI\n1 NAME Tom /Hale/\n1 BIRT\n2 DATE 1900\n" \
  "0 @I2@ INDI\n1 NAME Mary /Pike/\n1 BIRT\n2 DATE 1902\n" \
  "0 @I3@ INDI\n1 NAME Jo /Hale/\n1 BIRT\n2 DATE 1925\n" \
  "0 @I4@ INDI\n1 NAME Mary /Pike/\n1 BIRT\n2 DATE 1899\n" \
  "0 @I5@ INDI\n1 NAME Abel /Pike/\n1 BIRT\n2 DATE 1870\n" \
  "0 @F1@ FAM\n1 HUSB @I1@\n1 WIFE @I2@\n1 CHIL @I3@\n" \
  "0 @F2@ FAM\n1 HUSB @I5@\n1 CHIL @I4@\n" \
  "0 TRLR\n"

#define ALL_MARYS \
  "I5 Abel Pike b. 1870; I3 Jo Hale b. 1925; I4 Mary Pike b. 1899; " \
  "I2 Mary Pike b. 1902; I1 Tom Hale b. 1900"

static void
test_mark_uncertain_lines_up_both_adas (void)
{
  KaWindow *window = open_window (FIXTURE);

  /* Nobody is uncertain to begin with, and anyone can be marked. */
  click_person (window, "I1");
  g_assert_true (gtk_widget_get_mapped (mark_button (window)));
  g_assert_null (lineup_widget (window, "I1"));

  press (mark_button (window));
  g_assert_cmpstr (ka_window_get_selected (window)->id, ==, "I1");
  g_assert_false (gtk_widget_get_visible (mark_button (window)));
  g_assert_null (ka_window_get_notice (window));

  /* The elder and the younger Ada, side by side, each with her birth year
   * and record ID. */
  assert_lineup_title (window, "I1",
                       "Uncertain \u00b7 Which record is the person the tree calls "
                       "Ada Moss b. 1850 (I1)?");
  g_assert_cmpstr (label_text (lineup_widget (window, "I1"), "lineup-place"), ==,
                   "This person's place in the tree: partner of Ellis Reed b. 1847 (I2) "
                   "\u00b7 parent of Robin Moss b. 1876 (I3)");
  assert_cards_shown (window, "I1", BOTH_ADAS);
  assert_side_by_side (window, card_widget (window, "I1", "I1"), card_widget (window, "I1", "I5"));
  g_assert_cmpstr (focused_widget (window), ==, "candidate-choose");

  /* She is a placeholder now, and says so wherever she appears. */
  g_assert_cmpint (ka_window_get_selected (window)->standing, ==, KA_STANDING_UNCERTAIN);
  g_assert_cmpstr (gtk_window_get_title (ka_window_get_window (window)), ==,
                   "Ada Moss (b. 1850 \u00b7 uncertain) - family.ged - Kinship Atlas");
  assert_people_shown (window, ELDER_UNCERTAIN);
  assert_chart_shown (window, "I1 I2 I3 I5");
  click_person (window, "I3");
  assert_relatives_shown (window,
                          "Parents: I2 Ellis Reed b. 1847 (Father), "
                          "I1 Ada Moss b. 1850 \u00b7 uncertain (Mother); "
                          "Partners: I4 Clara Lane b. 1880 (Wife); "
                          "Children: I5 Ada Moss b. 1904 (Child)");
  g_assert_null (lineup_widget (window, "I1"));

  /* The line-up is on the other Ada's page too. */
  click_person (window, "I5");
  assert_cards_shown (window, "I1", BOTH_ADAS);
  g_assert_true (gtk_widget_get_mapped (mark_button (window)));

  /* Uncertain people can be searched for. */
  ka_window_set_search (window, "uncertain");
  assert_people_shown (window, "I1 Ada Moss b. 1850 \u00b7 uncertain");
  close_window (window);
  forget_lineups (FIXTURE);
}

static void
test_younger_ada_cannot_be_the_elder (void)
{
  KaWindow *window = open_window (FIXTURE);

  /* The younger Ada's card is in the elder's line-up, whole and on screen,
   * says why she cannot be the elder, and has nothing to choose her with. */
  click_person (window, "I1");
  press (mark_button (window));
  GtkWidget *younger = card_widget (window, "I1", "I5");
  g_assert_cmpstr (label_text (younger, "candidate-status"), ==, "\u2717 Cannot be this person");
  g_assert_cmpstr (label_text (younger, "candidate-reason"), ==,
                   "Already this person\u2019s grandchild in the tree.");
  g_assert_null (find_named (younger, "candidate-choose"));
  g_assert_nonnull (find_named (younger, "candidate-remove"));
  g_assert_nonnull (find_named (card_widget (window, "I1", "I1"), "candidate-choose"));
  g_assert_null (find_named (card_widget (window, "I1", "I1"), "candidate-reason"));
  assert_side_by_side (window, card_widget (window, "I1", "I1"), younger);

  /* Confirming the elder folds the younger's card away with the rest. Opened
   * again, it is still there saying why. */
  press_on_card (window, "I1", "I1", "candidate-choose");
  g_assert_cmpstr (ka_window_get_selected (window)->id, ==, "I1");
  assert_lineup_title (window, "I1",
                       "Decided \u00b7 Ada Moss b. 1850 (I1) is the right record and stays "
                       "in the tree.");
  assert_cards_shown (window, "I1",
                      "Ada Moss, b. 1850, Record I1 [\u2713 Chosen] | "
                      FOLDED "Ada Moss b. 1904 (I5)");
  click_ruled_out_line (window, "I1");
  assert_cards_shown (window, "I1",
                      "Ada Moss, b. 1850, Record I1 [\u2713 Chosen]; "
                      "Ada Moss, b. 1904, Record I5 [\u2717 Cannot be this person] | "
                      REOPENED "Ada Moss b. 1904 (I5)");
  younger = card_widget (window, "I1", "I5");
  g_assert_cmpstr (label_text (younger, "candidate-reason"), ==,
                   "Already this person\u2019s grandchild in the tree.");
  g_assert_null (find_named (younger, "candidate-choose"));
  assert_side_by_side (window, card_widget (window, "I1", "I1"), younger);
  assert_people_shown (window, ALL_FIVE);
  assert_chart_shown (window, "I1 I2 I3 I5");
  click_person (window, "I5");
  assert_chart_shown (window, "I5 I3 I2 I1 I4");

  /* It is the same the other way round: the elder cannot be the younger. */
  press (mark_button (window));
  GtkWidget *elder = card_widget (window, "I5", "I1");
  g_assert_cmpstr (label_text (elder, "candidate-reason"), ==,
                   "Already this person\u2019s grandmother in the tree.");
  g_assert_null (find_named (elder, "candidate-choose"));
  assert_cards_shown (window, "I5",
                      "Ada Moss, b. 1904, Record I5 [In the tree now]; "
                      "Ada Moss, b. 1850, Record I1 [\u2717 Cannot be this person]");
  close_window (window);

  /* A swap saved before it was refused does not come back: the elder is the
   * placeholder again, and the saved line-up is put right. */
  char *file = ka_lineups_file (FIXTURE);
  char *saved = NULL;
  g_assert_true (g_file_set_contents (
                   file,
                   "[lineup-1]\nperson-id=I1\nperson-name=Ada Moss\nperson-born=1850\n"
                   "candidate-ids=I1;I5;\ncandidate-names=Ada Moss;Ada Moss;\n"
                   "candidate-born=1850;1904;\nchosen=2\n", -1, NULL));
  forget_session ();
  window = ka_window_new (application);
  gtk_widget_show (GTK_WIDGET (ka_window_get_window (window)));
  g_assert_true (ka_window_open_path (window, FIXTURE));
  settle ();
  assert_people_shown (window, ELDER_UNCERTAIN);
  click_person (window, "I1");
  assert_cards_shown (window, "I1", BOTH_ADAS);
  click_person (window, "I3");
  assert_chart_shown (window, "I3 I2 I1 I4 I5");
  g_assert_true (g_file_get_contents (file, &saved, NULL, NULL));
  g_assert_nonnull (strstr (saved, "chosen=0"));
  g_free (saved);
  g_free (file);
  close_window (window);
  forget_lineups (FIXTURE);
}

static void
test_relatives_from_a_card_leave_the_choice_alone (void)
{
  KaWindow *window = open_window (FIXTURE);
  char *file = ka_lineups_file (FIXTURE);
  char *before = NULL, *after = NULL;

  /* The elder Ada is confirmed; the younger's card says she cannot be her. */
  click_person (window, "I1");
  press (mark_button (window));
  press_on_card (window, "I1", "I1", "candidate-choose");
  click_ruled_out_line (window, "I1");
  const char *cards = "Ada Moss, b. 1850, Record I1 [\u2713 Chosen]; "
                      "Ada Moss, b. 1904, Record I5 [\u2717 Cannot be this person] | "
                      REOPENED "Ada Moss b. 1904 (I5)";
  const char *elders_relatives =
    "Partners: I2 Ellis Reed b. 1847 (Husband); "
    "Children: I3 Robin Moss b. 1876 (Son); "
    "Grandchildren: I5 Ada Moss b. 1904 (Grandchild); "
    "Family by marriage: I4 Clara Lane b. 1880 (Daughter-in-law)";
  assert_cards_shown (window, "I1", cards);
  g_assert_true (g_file_get_contents (file, &before, NULL, NULL));

  /* The younger Ada's relatives, from her card. */
  GtkWidget *popover = open_card_relatives (window, "I1", "I5");
  assert_card_relatives (popover, "Relatives of Ada Moss b. 1904 (I5)",
                         "Parents: I3 Robin Moss b. 1876 (Father), "
                         "I4 Clara Lane b. 1880 (Mother); "
                         "Grandparents: I2 Ellis Reed b. 1847 (Grandfather), "
                         "I1 Ada Moss b. 1850 (Grandmother)");
  g_assert_false (gtk_widget_get_visible (find_named (popover, "relatives-note")));

  /* Nothing else moved: the elder is still the one on show and the one
   * chosen, on screen and on disk. */
  g_assert_cmpstr (ka_window_get_selected (window)->id, ==, "I1");
  g_assert_cmpstr (listed_selection (window), ==, "I1");
  g_assert_cmpstr (gtk_window_get_title (ka_window_get_window (window)), ==,
                   "Ada Moss (b. 1850) - family.ged - Kinship Atlas");
  assert_cards_shown (window, "I1", cards);
  assert_relatives_shown (window, elders_relatives);
  assert_chart_shown (window, "I1 I2 I3 I5");
  assert_people_shown (window, ALL_FIVE);
  g_assert_true (g_file_get_contents (file, &after, NULL, NULL));
  g_assert_cmpstr (after, ==, before);
  close_card_relatives (popover);

  /* The chosen card has the button too, and so do cards before any choice. */
  popover = open_card_relatives (window, "I1", "I1");
  assert_card_relatives (popover, "Relatives of Ada Moss b. 1850 (I1)", elders_relatives);
  close_card_relatives (popover);
  press_in_lineup (window, "I1", "lineup-undo");
  popover = open_card_relatives (window, "I1", "I5");
  assert_card_relatives (popover, "Relatives of Ada Moss b. 1904 (I5)",
                         "Parents: I3 Robin Moss b. 1876 (Father), "
                         "I4 Clara Lane b. 1880 (Mother); "
                         "Grandparents: I2 Ellis Reed b. 1847 (Grandfather), "
                         "I1 Ada Moss b. 1850 \u00b7 uncertain (Grandmother)");
  close_card_relatives (popover);
  g_assert_cmpint (ka_window_get_selected (window)->standing, ==, KA_STANDING_UNCERTAIN);
  close_window (window);
  forget_lineups (FIXTURE);
  g_free (before);
  g_free (after);
  g_free (file);

  /* A record that was ruled out of its own place has no relatives in the
   * tree any more. Its card still shows the ones it had. */
  char *path = write_temp (TWO_MARYS);
  window = open_window (path);
  click_person (window, "I2");
  press (mark_button (window));
  press_on_card (window, "I2", "I4", "candidate-choose");
  g_assert_cmpstr (ka_window_get_selected (window)->id, ==, "I4");
  const char *chosen_marys_relatives =
    "Parents: I5 Abel Pike b. 1870 (Father); "
    "Partners: I1 Tom Hale b. 1900 (Husband); "
    "Children: I3 Jo Hale b. 1925 (Child)";
  assert_relatives_shown (window, chosen_marys_relatives);

  click_ruled_out_line (window, "I2");
  popover = open_card_relatives (window, "I2", "I2");
  assert_card_relatives (popover, "Relatives of Mary Pike b. 1902 (I2)",
                         "Partners: I1 Tom Hale b. 1900 (Husband); "
                         "Children: I3 Jo Hale b. 1925 (Child)");
  g_assert_cmpstr (label_text (popover, "relatives-note"), ==,
                   "As they were before this record was ruled out. The chosen record has "
                   "them now.");
  close_card_relatives (popover);

  popover = open_card_relatives (window, "I2", "I4");
  assert_card_relatives (popover, "Relatives of Mary Pike b. 1899 (I4)",
                         "Parents: I5 Abel Pike b. 1870 (Father)");
  g_assert_cmpstr (label_text (popover, "relatives-note"), ==,
                   "This record\u2019s own relatives, without those it gained by being chosen.");
  close_card_relatives (popover);

  /* The second Mary is still the one chosen, with everything that brings. */
  g_assert_cmpstr (ka_window_get_selected (window)->id, ==, "I4");
  assert_cards_shown (window, "I2",
                      "Mary Pike, b. 1902, Record I2 [\u2717 Ruled out]; "
                      "Mary Pike, b. 1899, Record I4 [\u2713 Chosen] | "
                      REOPENED "Mary Pike b. 1902 (I2)");
  assert_relatives_shown (window, chosen_marys_relatives);
  assert_chart_shown (window, "I4 I5 I1 I3");
  assert_people_shown (window,
                       "I5 Abel Pike b. 1870; I3 Jo Hale b. 1925; I4 Mary Pike b. 1899; "
                       "I2 Mary Pike b. 1902 \u00b7 ruled out; I1 Tom Hale b. 1900");
  close_window (window);

  /* A record with nobody says so instead of showing an empty list. */
  g_file_set_contents (path, "0 HEAD\n0 @I1@ INDI\n1 NAME Kit /Moss/\n0 TRLR\n", -1, NULL);
  forget_lineups (path);
  window = open_window (path);
  click_person (window, "I1");
  press (mark_button (window));
  popover = open_card_relatives (window, "I1", "I1");
  assert_card_relatives (popover, "Relatives of Kit Moss (I1)", "");
  g_assert_false (gtk_widget_get_mapped (find_named (popover, "relatives-list")));
  close_card_relatives (popover);
  close_window (window);

  forget_lineups (path);
  g_remove (path);
  g_free (path);
}

static void
test_chosen_record_takes_the_placeholders_place (void)
{
  char *path = write_temp (TWO_MARYS);
  KaWindow *window = open_window (path);

  click_person (window, "I2");
  press (mark_button (window));
  assert_cards_shown (window, "I2",
                      "Mary Pike, b. 1902, Record I2 [In the tree now]; "
                      "Mary Pike, b. 1899, Record I4 [Possible match]");
  assert_side_by_side (window, card_widget (window, "I2", "I2"), card_widget (window, "I2", "I4"));
  press_on_card (window, "I2", "I4", "candidate-choose");

  /* The second Mary stands where the placeholder stood, and the view has
   * followed her there. The first is still in the line-up, ruled out: named
   * in the line under the chosen card, and beside it again after a click. */
  g_assert_cmpstr (ka_window_get_selected (window)->id, ==, "I4");
  g_assert_cmpstr (listed_selection (window), ==, "I4");
  assert_lineup_title (window, "I2",
                       "Decided \u00b7 Mary Pike b. 1899 (I4) takes the place of "
                       "Mary Pike b. 1902 (I2).");
  g_assert_cmpstr (focused_widget (window), ==, "lineup-undo");
  assert_cards_shown (window, "I2",
                      "Mary Pike, b. 1899, Record I4 [\u2713 Chosen] | "
                      FOLDED "Mary Pike b. 1902 (I2)");
  click_ruled_out_line (window, "I2");
  assert_cards_shown (window, "I2",
                      "Mary Pike, b. 1902, Record I2 [\u2717 Ruled out]; "
                      "Mary Pike, b. 1899, Record I4 [\u2713 Chosen] | "
                      REOPENED "Mary Pike b. 1902 (I2)");
  assert_side_by_side (window, card_widget (window, "I2", "I2"), card_widget (window, "I2", "I4"));
  g_assert_null (ka_window_get_notice (window));
  assert_people_shown (window,
                       "I5 Abel Pike b. 1870; I3 Jo Hale b. 1925; I4 Mary Pike b. 1899; "
                       "I2 Mary Pike b. 1902 \u00b7 ruled out; I1 Tom Hale b. 1900");
  assert_relatives_shown (window,
                          "Parents: I5 Abel Pike b. 1870 (Father); "
                          "Partners: I1 Tom Hale b. 1900 (Husband); "
                          "Children: I3 Jo Hale b. 1925 (Child)");

  /* Jo's mother was the first Mary; now she is the second, with her father. */
  click_person (window, "I3");
  assert_chart_shown (window, "I3 I1 I4 I5");
  assert_relatives_shown (window,
                          "Parents: I4 Mary Pike b. 1899 (Mother), "
                          "I1 Tom Hale b. 1900 (Father); "
                          "Grandparents: I5 Abel Pike b. 1870 (Grandfather)");

  /* The record that was ruled out has no place in the tree, but still shows
   * the line-up, where the choice can be changed. */
  click_person (window, "I2");
  g_assert_true (g_str_has_prefix (gtk_window_get_title (ka_window_get_window (window)),
                                   "Mary Pike (b. 1902 \u00b7 ruled out) - "));
  assert_chart_shown (window, "I2");
  assert_relatives_shown (window, "");
  assert_cards_shown (window, "I2",
                      "Mary Pike, b. 1902, Record I2 [\u2717 Ruled out]; "
                      "Mary Pike, b. 1899, Record I4 [\u2713 Chosen] | "
                      REOPENED "Mary Pike b. 1902 (I2)");
  press_on_card (window, "I2", "I2", "candidate-choose");
  g_assert_cmpstr (ka_window_get_selected (window)->id, ==, "I2");
  assert_lineup_title (window, "I2",
                       "Decided \u00b7 Mary Pike b. 1902 (I2) is the right record and stays "
                       "in the tree.");
  /* A new pick folds the other away again. */
  assert_cards_shown (window, "I2",
                      "Mary Pike, b. 1902, Record I2 [\u2713 Chosen] | "
                      FOLDED "Mary Pike b. 1899 (I4)");
  assert_people_shown (window, ALL_MARYS);
  assert_chart_shown (window, "I2 I1 I3");

  /* The second Mary is ruled out as Jo's mother, and is still Abel's child. */
  click_person (window, "I4");
  assert_cards_shown (window, "I2",
                      "Mary Pike, b. 1902, Record I2 [\u2713 Chosen] | "
                      FOLDED "Mary Pike b. 1899 (I4)");
  click_ruled_out_line (window, "I2");
  assert_cards_shown (window, "I2",
                      "Mary Pike, b. 1902, Record I2 [\u2713 Chosen]; "
                      "Mary Pike, b. 1899, Record I4 [\u2717 Ruled out] | "
                      REOPENED "Mary Pike b. 1899 (I4)");
  assert_chart_shown (window, "I4 I5");
  close_window (window);

  forget_lineups (path);
  g_remove (path);
  g_free (path);
}

static void
test_undo_and_discard (void)
{
  char *path = write_temp (TWO_MARYS);
  KaWindow *window = open_window (path);
  char *file = ka_lineups_file (path);

  click_person (window, "I2");
  press (mark_button (window));
  /* There is nothing to undo until something is chosen. */
  g_assert_false (gtk_widget_get_visible (find_named (lineup_widget (window, "I2"), "lineup-undo")));
  press_on_card (window, "I2", "I4", "candidate-choose");
  g_assert_cmpstr (ka_window_get_selected (window)->id, ==, "I4");

  /* Undoing puts the placeholder back, and the view goes back with it. */
  press_in_lineup (window, "I2", "lineup-undo");
  g_assert_cmpstr (ka_window_get_selected (window)->id, ==, "I2");
  assert_cards_shown (window, "I2",
                      "Mary Pike, b. 1902, Record I2 [In the tree now]; "
                      "Mary Pike, b. 1899, Record I4 [Possible match]");
  assert_people_shown (window,
                       "I5 Abel Pike b. 1870; I3 Jo Hale b. 1925; I4 Mary Pike b. 1899; "
                       "I2 Mary Pike b. 1902 \u00b7 uncertain; I1 Tom Hale b. 1900");
  assert_chart_shown (window, "I2 I1 I3");
  g_assert_cmpstr (focused_widget (window), ==, "candidate-choose");

  /* Discarding the line-up leaves the tree as the file has it. */
  press_on_card (window, "I2", "I4", "candidate-choose");
  g_assert_true (g_file_test (file, G_FILE_TEST_EXISTS));
  press_in_lineup (window, "I2", "lineup-discard");
  g_assert_cmpstr (ka_window_get_selected (window)->id, ==, "I2");
  g_assert_null (lineup_widget (window, "I2"));
  g_assert_true (gtk_widget_get_mapped (mark_button (window)));
  g_assert_cmpstr (focused_widget (window), ==, "mark-uncertain");
  assert_people_shown (window, ALL_MARYS);
  assert_chart_shown (window, "I2 I1 I3");
  g_assert_false (g_file_test (file, G_FILE_TEST_EXISTS));

  g_free (file);
  close_window (window);
  g_remove (path);
  g_free (path);
}

static void
test_choice_is_still_there_after_relaunch (void)
{
  gboolean restored;
  char *path = write_temp (TWO_MARYS);
  KaWindow *window = open_window (path);
  char *file = ka_lineups_file (path);
  char *saved = NULL;

  click_person (window, "I2");
  press (mark_button (window));
  press_on_card (window, "I2", "I4", "candidate-choose");

  /* It is on disk as soon as it is made, not when the viewer closes. */
  g_assert_true (g_file_get_contents (file, &saved, NULL, NULL));
  g_assert_nonnull (strstr (saved, "candidate-ids=I2;I4;"));
  g_assert_nonnull (strstr (saved, "chosen=2"));
  g_free (saved);

  window = relaunch (window, &restored);
  g_assert_true (restored);
  g_assert_null (ka_window_get_notice (window));
  g_assert_cmpstr (ka_window_get_selected (window)->id, ==, "I4");
  assert_lineup_title (window, "I2",
                       "Decided \u00b7 Mary Pike b. 1899 (I4) takes the place of "
                       "Mary Pike b. 1902 (I2).");
  assert_cards_shown (window, "I2",
                      "Mary Pike, b. 1899, Record I4 [\u2713 Chosen] | "
                      FOLDED "Mary Pike b. 1902 (I2)");
  click_ruled_out_line (window, "I2");
  assert_cards_shown (window, "I2",
                      "Mary Pike, b. 1902, Record I2 [\u2717 Ruled out]; "
                      "Mary Pike, b. 1899, Record I4 [\u2713 Chosen] | "
                      REOPENED "Mary Pike b. 1902 (I2)");
  assert_side_by_side (window, card_widget (window, "I2", "I2"), card_widget (window, "I2", "I4"));
  assert_people_shown (window,
                       "I5 Abel Pike b. 1870; I3 Jo Hale b. 1925; I4 Mary Pike b. 1899; "
                       "I2 Mary Pike b. 1902 \u00b7 ruled out; I1 Tom Hale b. 1900");
  click_person (window, "I3");
  assert_chart_shown (window, "I3 I1 I4 I5");

  /* An undecided line-up comes back undecided, the placeholder in place. */
  click_person (window, "I4");
  press_in_lineup (window, "I2", "lineup-undo");
  window = relaunch (window, &restored);
  g_assert_cmpstr (ka_window_get_selected (window)->id, ==, "I2");
  g_assert_cmpint (ka_window_get_selected (window)->standing, ==, KA_STANDING_UNCERTAIN);
  assert_cards_shown (window, "I2",
                      "Mary Pike, b. 1902, Record I2 [In the tree now]; "
                      "Mary Pike, b. 1899, Record I4 [Possible match]");
  close_window (window);

  /* Opening the tree by name finds it as well; another tree, even with the
   * same people, has none of it. */
  char *other = write_temp (TWO_MARYS);
  window = ka_window_new (application);
  gtk_widget_show (GTK_WIDGET (ka_window_get_window (window)));
  g_assert_true (ka_window_open_path (window, other));
  settle ();
  assert_people_shown (window, ALL_MARYS);
  click_person (window, "I2");
  g_assert_null (lineup_widget (window, "I2"));
  g_assert_true (ka_window_open_path (window, path));
  settle ();
  assert_people_shown (window,
                       "I5 Abel Pike b. 1870; I3 Jo Hale b. 1925; I4 Mary Pike b. 1899; "
                       "I2 Mary Pike b. 1902 \u00b7 uncertain; I1 Tom Hale b. 1900");
  click_person (window, "I2");
  assert_cards_shown (window, "I2",
                      "Mary Pike, b. 1902, Record I2 [In the tree now]; "
                      "Mary Pike, b. 1899, Record I4 [Possible match]");
  close_window (window);

  forget_lineups (path);
  g_remove (other);
  g_remove (path);
  g_free (other);
  g_free (path);
  g_free (file);
}

static void
test_choice_survives_a_renumbered_file (void)
{
  gboolean restored;
  char *path = write_temp (TWO_MARYS);
  KaWindow *window = open_window (path);

  click_person (window, "I2");
  press (mark_button (window));
  press_on_card (window, "I2", "I4", "candidate-choose");
  g_assert_cmpstr (ka_window_get_selected (window)->id, ==, "I4");

  /* Another program swaps the IDs of the two Marys. The one born in 1899 is
   * still the one who was chosen, under her new ID. */
  g_file_set_contents (
    path,
    "0 HEAD\n"
    "0 @I1@ INDI\n1 NAME Tom /Hale/\n1 BIRT\n2 DATE 1900\n"
    "0 @I4@ INDI\n1 NAME Mary /Pike/\n1 BIRT\n2 DATE 1902\n"
    "0 @I3@ INDI\n1 NAME Jo /Hale/\n1 BIRT\n2 DATE 1925\n"
    "0 @I2@ INDI\n1 NAME Mary /Pike/\n1 BIRT\n2 DATE 1899\n"
    "0 @I5@ INDI\n1 NAME Abel /Pike/\n1 BIRT\n2 DATE 1870\n"
    "0 @F1@ FAM\n1 HUSB @I1@\n1 WIFE @I4@\n1 CHIL @I3@\n"
    "0 @F2@ FAM\n1 HUSB @I5@\n1 CHIL @I2@\n"
    "0 TRLR\n", -1, NULL);
  window = relaunch (window, &restored);
  g_assert_true (restored);
  g_assert_cmpint (ka_window_get_selected (window)->birth_year, ==, 1899);
  assert_cards_shown (window, "I4",
                      "Mary Pike, b. 1899, Record I2 [\u2713 Chosen] | "
                      FOLDED "Mary Pike b. 1902 (I4)");
  click_ruled_out_line (window, "I4");
  assert_cards_shown (window, "I4",
                      "Mary Pike, b. 1902, Record I4 [\u2717 Ruled out]; "
                      "Mary Pike, b. 1899, Record I2 [\u2713 Chosen] | "
                      REOPENED "Mary Pike b. 1902 (I4)");
  click_person (window, "I3");
  assert_chart_shown (window, "I3 I1 I2 I5");

  /* The Mary who was ruled out is the placeholder again, then the other is
   * deleted from the file: her card says so. */
  click_person (window, "I2");
  press_in_lineup (window, "I4", "lineup-undo");
  g_assert_cmpstr (ka_window_get_selected (window)->id, ==, "I4");
  g_file_set_contents (
    path,
    "0 HEAD\n"
    "0 @I1@ INDI\n1 NAME Tom /Hale/\n1 BIRT\n2 DATE 1900\n"
    "0 @I4@ INDI\n1 NAME Mary /Pike/\n1 BIRT\n2 DATE 1902\n"
    "0 @I3@ INDI\n1 NAME Jo /Hale/\n1 BIRT\n2 DATE 1925\n"
    "0 @F1@ FAM\n1 HUSB @I1@\n1 WIFE @I4@\n1 CHIL @I3@\n"
    "0 TRLR\n", -1, NULL);
  window = relaunch (window, &restored);
  g_assert_cmpstr (ka_window_get_selected (window)->id, ==, "I4");
  assert_cards_shown (window, "I4",
                      "Mary Pike, b. 1902, Record I4 [In the tree now]; "
                      "Mary Pike, b. 1899, Record I2 [No longer in this tree]");
  g_assert_null (find_named (card_widget (window, "I4", "I2"), "candidate-choose"));
  g_assert_null (ka_window_get_notice (window));

  /* The uncertain Mary is deleted as well: there is nobody to show the
   * line-up for, and the viewer says that it has kept it. */
  g_file_set_contents (
    path,
    "0 HEAD\n"
    "0 @I1@ INDI\n1 NAME Tom /Hale/\n1 BIRT\n2 DATE 1900\n"
    "0 @I3@ INDI\n1 NAME Jo /Hale/\n1 BIRT\n2 DATE 1925\n"
    "0 @F1@ FAM\n1 HUSB @I1@\n1 CHIL @I3@\n"
    "0 TRLR\n", -1, NULL);
  window = relaunch (window, &restored);
  g_assert_true (restored);
  g_assert_cmpstr (ka_window_get_notice (window), ==,
                   "A saved line-up is about a person who could not be found in this tree. "
                   "It has been kept, but is not shown. "
                   "Mary Pike (record I4) was open last time but could not be found in this tree.");
  assert_people_shown (window, "I3 Jo Hale b. 1925; I1 Tom Hale b. 1900");
  close_window (window);

  forget_lineups (path);
  g_remove (path);
  g_free (path);
}

static void
test_adding_and_removing_records (void)
{
  KaWindow *window = open_window (FIXTURE);
  GtkEntry *entry;

  /* Clara has no namesake, so she is lined up alone. */
  click_person (window, "I4");
  press (mark_button (window));
  assert_cards_shown (window, "I4", "Clara Lane, b. 1880, Record I4 [In the tree now]");

  /* "Add a Record" offers everyone else, and can be searched. */
  press_in_lineup (window, "I4", "lineup-add");
  assert_adder_shown (window, "I4", "I1 I5 I2 I3");
  GtkTreeView *list = adder_list (window, "I4", &entry);
  gtk_entry_set_text (entry, "ada");
  g_signal_emit_by_name (entry, "search-changed");
  assert_adder_shown (window, "I4", "I1 I5");

  /* A click on the second row adds the younger Ada. She is Clara's child,
   * so her card comes with the reason she cannot be Clara. */
  GtkTreePath *second = gtk_tree_path_new_from_indices (1, -1);
  gtk_tree_view_row_activated (list, second, gtk_tree_view_get_column (list, 0));
  gtk_tree_path_free (second);
  wait_for_card (window, "I4", "I5");
  assert_cards_shown (window, "I4",
                      "Clara Lane, b. 1880, Record I4 [In the tree now]; "
                      "Ada Moss, b. 1904, Record I5 [\u2717 Cannot be this person]");
  g_assert_cmpstr (label_text (card_widget (window, "I4", "I5"), "candidate-reason"), ==,
                   "Already this person\u2019s child in the tree.");
  g_assert_cmpstr (ka_window_get_selected (window)->id, ==, "I4");

  /* Enter adds the one record the search has narrowed the list to. The
   * elder Ada is Clara's mother-in-law, no relation by descent. */
  press_in_lineup (window, "I4", "lineup-add");
  assert_adder_shown (window, "I4", "I1 I2 I3");
  adder_list (window, "I4", &entry);
  gtk_entry_set_text (entry, "moss 1850");
  g_signal_emit_by_name (entry, "activate");
  wait_for_card (window, "I4", "I1");
  assert_cards_shown (window, "I4",
                      "Clara Lane, b. 1880, Record I4 [In the tree now]; "
                      "Ada Moss, b. 1904, Record I5 [\u2717 Cannot be this person]; "
                      "Ada Moss, b. 1850, Record I1 [Possible match]");
  assert_side_by_side (window, card_widget (window, "I4", "I5"), card_widget (window, "I4", "I1"));

  /* Taking Clara out leaves the two Adas; she is still the placeholder. */
  press_on_card (window, "I4", "I4", "candidate-remove");
  assert_cards_shown (window, "I4",
                      "Ada Moss, b. 1904, Record I5 [\u2717 Cannot be this person]; "
                      "Ada Moss, b. 1850, Record I1 [Possible match]");
  g_assert_cmpstr (ka_window_get_selected (window)->id, ==, "I4");
  g_assert_cmpint (ka_window_get_selected (window)->standing, ==, KA_STANDING_UNCERTAIN);

  /* Taking the chosen record out leaves the person undecided again. */
  press_on_card (window, "I4", "I1", "candidate-choose");
  g_assert_cmpstr (ka_window_get_selected (window)->id, ==, "I1");
  press_on_card (window, "I4", "I1", "candidate-remove");
  g_assert_cmpstr (ka_window_get_selected (window)->id, ==, "I4");
  assert_cards_shown (window, "I4",
                      "Ada Moss, b. 1904, Record I5 [\u2717 Cannot be this person]");
  close_window (window);
  forget_lineups (FIXTURE);
}

static void
test_ruled_out_cards_fold_into_one_line (void)
{
  gboolean restored;
  KaWindow *window = open_window (FIXTURE);
  char *file = ka_lineups_file (FIXTURE);
  char *before = NULL, *after = NULL;

  /* Until something is chosen nobody is ruled out: every card is on show
   * and there is no line. */
  click_person (window, "I1");
  press (mark_button (window));
  assert_cards_shown (window, "I1", BOTH_ADAS);
  g_assert_null (ruled_out_line (window, "I1"));

  /* Choosing the elder Ada leaves her card, and one line naming the younger. */
  press_on_card (window, "I1", "I1", "candidate-choose");
  const char *folded = "Ada Moss, b. 1850, Record I1 [\u2713 Chosen] | "
                       FOLDED "Ada Moss b. 1904 (I5)";
  const char *reopened = "Ada Moss, b. 1850, Record I1 [\u2713 Chosen]; "
                         "Ada Moss, b. 1904, Record I5 [\u2717 Cannot be this person] | "
                         REOPENED "Ada Moss b. 1904 (I5)";
  assert_cards_shown (window, "I1", folded);
  g_assert_true (gtk_widget_get_mapped (card_widget (window, "I1", "I1")));
  g_assert_false (gtk_widget_get_mapped (card_widget (window, "I1", "I5")));
  GdkRectangle line = place_in_window (window, ruled_out_line (window, "I1"));
  GdkRectangle chosen = place_in_window (window, card_widget (window, "I1", "I1"));
  g_assert_cmpint (line.y, >=, chosen.y + chosen.height);
  g_assert_cmpint (line.height, <, chosen.height / 2);
  g_assert_true (g_file_get_contents (file, &before, NULL, NULL));

  /* A click on the line puts her card back beside the chosen one, whole,
   * with everything that was on it. */
  click_ruled_out_line (window, "I1");
  assert_cards_shown (window, "I1", reopened);
  GtkWidget *younger = card_widget (window, "I1", "I5");
  assert_side_by_side (window, card_widget (window, "I1", "I1"), younger);
  g_assert_cmpstr (label_text (younger, "candidate-reason"), ==,
                   "Already this person\u2019s grandchild in the tree.");
  g_assert_true (gtk_widget_get_mapped (find_named (younger, "candidate-relatives")));
  g_assert_true (gtk_widget_get_mapped (find_named (younger, "candidate-remove")));

  /* Opening and folding is only a way of looking: the pick, the person on
   * show and the saved line-up are as they were. */
  g_assert_cmpstr (ka_window_get_selected (window)->id, ==, "I1");
  assert_lineup_title (window, "I1",
                       "Decided \u00b7 Ada Moss b. 1850 (I1) is the right record and stays "
                       "in the tree.");
  assert_people_shown (window, ALL_FIVE);
  g_assert_true (g_file_get_contents (file, &after, NULL, NULL));
  g_assert_cmpstr (after, ==, before);

  /* It stays open on the other pages that show this line-up, and a second
   * click on the line folds it again. */
  click_person (window, "I5");
  assert_cards_shown (window, "I1", reopened);
  click_person (window, "I1");
  assert_cards_shown (window, "I1", reopened);
  click_ruled_out_line (window, "I1");
  assert_cards_shown (window, "I1", folded);
  g_assert_false (gtk_widget_get_mapped (card_widget (window, "I1", "I5")));
  click_ruled_out_line (window, "I1");
  assert_cards_shown (window, "I1", reopened);

  /* Undecided again there is nothing to fold; a new pick starts folded. */
  press_in_lineup (window, "I1", "lineup-undo");
  assert_cards_shown (window, "I1", BOTH_ADAS);
  g_assert_null (ruled_out_line (window, "I1"));
  press_on_card (window, "I1", "I1", "candidate-choose");
  assert_cards_shown (window, "I1", folded);

  /* And so does the next launch, even if it was open when the viewer closed. */
  click_ruled_out_line (window, "I1");
  window = relaunch (window, &restored);
  g_assert_true (restored);
  assert_cards_shown (window, "I1", folded);
  close_window (window);
  forget_lineups (FIXTURE);
  g_free (before);
  g_free (after);
  g_free (file);

  /* Several ruled-out records share the one line. The first few are named
   * and the rest counted, and a click brings all their cards back. */
  GString *text = g_string_new ("0 HEAD\n");
  for (int i = 1; i <= 7; i++)
    g_string_append_printf (text, "0 @I%d@ INDI\n1 NAME Kit /Moss/\n1 BIRT\n2 DATE %d\n",
                            i, 1800 + i);
  char *path = write_temp (text->str);
  window = open_window (path);
  click_person (window, "I1");
  press (mark_button (window));
  press_on_card (window, "I1", "I3", "candidate-choose");
  g_assert_cmpstr (ka_window_get_selected (window)->id, ==, "I3");
  assert_cards_shown (window, "I1",
                      "Kit Moss, b. 1803, Record I3 [\u2713 Chosen] | "
                      FOLDED "Kit Moss b. 1801 (I1), Kit Moss b. 1802 (I2), "
                      "Kit Moss b. 1804 (I4) and 3 more");
  click_ruled_out_line (window, "I1");
  for (int i = 1; i <= 7; i++)
    {
      char id[8];
      g_snprintf (id, sizeof id, "I%d", i);
      g_assert_true (gtk_widget_get_visible (card_widget (window, "I1", id)));
    }

  /* With two left, both are named. */
  for (int i = 4; i <= 7; i++)
    {
      char id[8];
      g_snprintf (id, sizeof id, "I%d", i);
      press_on_card (window, "I1", id, "candidate-remove");
    }
  assert_cards_shown (window, "I1",
                      "Kit Moss, b. 1801, Record I1 [\u2717 Ruled out]; "
                      "Kit Moss, b. 1802, Record I2 [\u2717 Ruled out]; "
                      "Kit Moss, b. 1803, Record I3 [\u2713 Chosen] | "
                      REOPENED "Kit Moss b. 1801 (I1) and Kit Moss b. 1802 (I2)");

  /* A ruled-out record that has since left the file is named as it was. */
  g_file_set_contents (path, "0 HEAD\n"
                             "0 @I1@ INDI\n1 NAME Kit /Moss/\n1 BIRT\n2 DATE 1801\n"
                             "0 @I3@ INDI\n1 NAME Kit /Moss/\n1 BIRT\n2 DATE 1803\n"
                             "0 TRLR\n", -1, NULL);
  window = relaunch (window, &restored);
  g_assert_cmpstr (ka_window_get_selected (window)->id, ==, "I3");
  assert_cards_shown (window, "I1",
                      "Kit Moss, b. 1803, Record I3 [\u2713 Chosen] | "
                      FOLDED "Kit Moss b. 1801 (I1) and Kit Moss (I2)");
  close_window (window);

  forget_lineups (path);
  g_remove (path);
  g_free (path);
  g_string_free (text, TRUE);
}

static void
test_choice_that_cannot_be_saved (void)
{
  KaWindow *window = open_window (FIXTURE);
  char *file = ka_lineups_file (FIXTURE);
  char *folder = g_path_get_dirname (file);
  char *parent = g_path_get_dirname (folder);

  /* Something else is where the folder of line-ups should be. */
  g_rmdir (folder);
  g_mkdir_with_parents (parent, 0700);
  g_assert_true (g_file_set_contents (folder, "in the way", -1, NULL));

  click_person (window, "I1");
  press (mark_button (window));
  g_assert_nonnull (ka_window_get_notice (window));
  g_assert_true (g_str_has_prefix (ka_window_get_notice (window),
                                   "This change could not be saved, so it will be gone the "
                                   "next time the tree is opened."));
  /* It is still made for now. */
  assert_cards_shown (window, "I1", BOTH_ADAS);

  g_remove (folder);
  close_window (window);
  g_free (parent);
  g_free (folder);
  g_free (file);
}

/* ---- sources ----------------------------------------------------------- */

#define CENSUS_1851 "Census, Lambeth: Ada Moss, daughter, aged 1"

/* The button above the chart that counts the selected person's sources. */
static GtkWidget *
sources_button (KaWindow *window)
{
  GtkWidget *button = find_named (ka_window_get_person_heading (window), "person-sources");
  g_assert_nonnull (button);
  g_assert_true (gtk_widget_get_mapped (button));
  return button;
}

/* The button on a card that counts that record's sources. */
static GtkWidget *
card_sources_button (KaWindow *window, const char *place_id, const char *id)
{
  GtkWidget *card = card_widget (window, place_id, id);
  g_assert_nonnull (card);
  GtkWidget *button = find_named (card, "candidate-sources");
  g_assert_nonnull (button);
  return button;
}

/* What a button that counts sources says. */
static const char *
count_on (GtkWidget *button)
{
  g_assert_true (gtk_widget_get_mapped (button));
  return gtk_label_get_text (GTK_LABEL (gtk_bin_get_child (GTK_BIN (button))));
}

/* The count on each card of a line-up that is on show, left to right:
 * "I1: 1 source; I5: No sources". The count has to be on the card, whole. */
static void
append_card_count (GtkWidget *card, gpointer user_data)
{
  GString *out = user_data;
  if (!gtk_widget_get_visible (card))
    return;

  GtkWidget *button = find_named (card, "candidate-sources");
  g_assert_nonnull (button);
  GtkAllocation box, inner;
  int x, y;
  gtk_widget_get_allocation (card, &box);
  gtk_widget_get_allocation (button, &inner);
  g_assert_true (gtk_widget_translate_coordinates (button, card, 0, 0, &x, &y));
  g_assert_cmpint (x, >=, 0);
  g_assert_cmpint (y, >=, 0);
  g_assert_cmpint (x + inner.width, <=, box.width);
  g_assert_cmpint (y + inner.height, <=, box.height);

  g_string_append_printf (out, "%s%s: %s", out->len > 0 ? "; " : "",
                          gtk_widget_get_name (card) + strlen ("candidate-"), count_on (button));
}

static void
assert_card_counts (KaWindow *window, const char *place_id, const char *expected)
{
  GtkWidget *cards = find_named (lineup_widget (window, place_id), "lineup-cards");
  GString *out = g_string_new (NULL);
  g_assert_nonnull (cards);
  gtk_container_foreach (GTK_CONTAINER (cards), append_card_count, out);
  g_assert_cmpstr (out->str, ==, expected);
  g_string_free (out, TRUE);
}

/* Opens the sources behind a button that counts them, as a click does. */
static GtkWidget *
open_sources (GtkWidget *button)
{
  press (button);
  GtkWidget *popover = GTK_WIDGET (gtk_menu_button_get_popover (GTK_MENU_BUTTON (button)));
  for (int i = 0; i < 40 && !gtk_widget_get_mapped (popover); i++)
    settle ();
  g_assert_true (gtk_widget_get_mapped (popover));
  return popover;
}

static void
close_sources (GtkWidget *popover)
{
  gtk_popover_popdown (GTK_POPOVER (popover));
  for (int i = 0; i < 40 && gtk_widget_get_mapped (popover); i++)
    settle ();
  g_assert_false (gtk_widget_get_mapped (popover));
}

static void
append_source (GtkWidget *row, gpointer user_data)
{
  GString *out = user_data;
  if (!gtk_widget_get_visible (row))
    return;
  g_assert_true (gtk_widget_get_mapped (find_named (row, "source-remove")));
  g_assert_cmpstr (label_text (row, "source-record"), !=, "");
  g_string_append_printf (out, "%s%s %s", out->len > 0 ? " | " : "",
                          label_text (row, "source-year"), label_text (row, "source-note"));
}

/* Every source listed in an open popover names this record as the one it is
 * attached to, in full, on the source's own row under its note. */
static void
assert_sources_attached_to (KaWindow *window, GtkWidget *popover, const char *record)
{
  GtkWidget *list = find_named (popover, "sources-list");
  GList *rows = gtk_container_get_children (GTK_CONTAINER (list));
  char *expected = g_strdup_printf ("Attached to %s", record);
  guint n = 0;

  for (GList *l = rows; l != NULL; l = l->next)
    {
      if (!gtk_widget_get_visible (l->data))
        continue;
      GtkWidget *label = find_named (l->data, "source-record");
      g_assert_cmpstr (label_text (l->data, "source-record"), ==, expected);

      PangoLayout *layout = gtk_label_get_layout (GTK_LABEL (label));
      GdkRectangle row = place_in_window (window, l->data);
      GdkRectangle box = place_in_window (window, label);
      GdkRectangle note = place_in_window (window, find_named (l->data, "source-note"));
      int width, height;
      pango_layout_get_pixel_size (layout, &width, &height);
      g_assert_false (pango_layout_is_ellipsized (layout));
      g_assert_cmpint (width, <=, box.width);
      g_assert_cmpint (height, <=, box.height);
      g_assert_cmpint (box.y, >=, note.y + note.height);
      g_assert_cmpint (box.x, ==, note.x);
      g_assert_cmpint (box.y + box.height, <=, row.y + row.height);
      n++;
    }
  g_assert_cmpuint (n, >, 0);
  g_list_free (rows);
  g_free (expected);
}

/* The sources listed in an open popover, top to bottom: "1851 Census | 1861
 * Census". With none, the popover has to say so instead. */
static void
assert_sources_listed (GtkWidget *popover, const char *expected)
{
  GtkWidget *list = find_named (popover, "sources-list");
  GtkWidget *empty = find_named (popover, "sources-empty");
  GString *out = g_string_new (NULL);

  g_assert_nonnull (list);
  g_assert_nonnull (empty);
  gtk_container_foreach (GTK_CONTAINER (list), append_source, out);
  g_assert_cmpstr (out->str, ==, expected);
  g_assert_true (gtk_widget_get_mapped (list) == (*expected != '\0'));
  g_assert_true (gtk_widget_get_mapped (empty) == (*expected == '\0'));
  g_string_free (out, TRUE);
}

/* What the popover says under the form, or NULL when it says nothing. */
static const char *
sources_message (GtkWidget *popover)
{
  GtkWidget *message = find_named (popover, "sources-message");
  g_assert_nonnull (message);
  return gtk_widget_get_mapped (message) ? gtk_label_get_text (GTK_LABEL (message)) : NULL;
}

static GtkEntry *
source_entry (GtkWidget *popover, const char *name)
{
  GtkWidget *entry = find_named (popover, name);
  g_assert_nonnull (entry);
  g_assert_true (gtk_widget_get_mapped (entry));
  return GTK_ENTRY (entry);
}

/* Types a year and a note into an open popover and presses "Attach". */
static void
attach_source (GtkWidget *popover, const char *year, const char *note)
{
  gtk_entry_set_text (source_entry (popover, "source-year-entry"), year);
  gtk_entry_set_text (source_entry (popover, "source-note-entry"), note);
  press (find_named (popover, "source-attach"));
}

/* Presses the cross on the listed source with this year and note. */
static void
remove_source (GtkWidget *popover, const char *year, const char *note)
{
  GtkWidget *list = find_named (popover, "sources-list");
  GList *rows = gtk_container_get_children (GTK_CONTAINER (list));
  GtkWidget *found = NULL;

  for (GList *l = rows; l != NULL; l = l->next)
    if (gtk_widget_get_visible (l->data) &&
        strcmp (label_text (l->data, "source-year"), year) == 0 &&
        strcmp (label_text (l->data, "source-note"), note) == 0)
      found = l->data;
  g_list_free (rows);
  g_assert_nonnull (found);
  press (find_named (found, "source-remove"));
}

static char *
saved_sources (const char *path)
{
  char *file = ka_sources_file (path);
  char *saved = NULL;
  g_file_get_contents (file, &saved, NULL, NULL);
  g_free (file);
  return saved;
}

static void
test_source_counts_on_the_cards (void)
{
  KaWindow *window = open_window (FIXTURE);

  /* Nobody has a source to begin with: the button above the chart and both
   * cards of the elder Ada's line-up say so. */
  click_person (window, "I1");
  g_assert_cmpstr (count_on (sources_button (window)), ==, "Sources (0)");
  press (mark_button (window));
  assert_card_counts (window, "I1", "I1: No sources; I5: No sources");
  assert_side_by_side (window, card_widget (window, "I1", "I1"), card_widget (window, "I1", "I5"));

  /* The 1851 census is attached to the elder Ada, from her own page. */
  GtkWidget *popover = open_sources (sources_button (window));
  g_assert_cmpstr (label_text (popover, "sources-title"), ==, "Sources for Ada Moss b. 1850 (I1)");
  assert_sources_listed (popover, "");
  g_assert_cmpstr (focused_widget (window), ==, "source-year-entry");
  attach_source (popover, "1851", CENSUS_1851);
  assert_sources_listed (popover, "1851 " CENSUS_1851);
  assert_sources_attached_to (window, popover, "Ada Moss b. 1850 (I1)");
  g_assert_null (sources_message (popover));
  g_assert_null (ka_window_get_notice (window));

  /* The form is ready for the next one. */
  g_assert_cmpstr (gtk_entry_get_text (source_entry (popover, "source-year-entry")), ==, "");
  g_assert_cmpstr (gtk_entry_get_text (source_entry (popover, "source-note-entry")), ==, "");
  g_assert_cmpstr (focused_widget (window), ==, "source-year-entry");

  /* Her card counts it straight away, and the younger Ada's does not. */
  g_assert_cmpstr (count_on (sources_button (window)), ==, "Sources (1)");
  assert_card_counts (window, "I1", "I1: 1 source; I5: No sources");
  close_sources (popover);
  assert_card_counts (window, "I1", "I1: 1 source; I5: No sources");
  assert_cards_shown (window, "I1", BOTH_ADAS);
  assert_side_by_side (window, card_widget (window, "I1", "I1"), card_widget (window, "I1", "I5"));
  g_assert_cmpstr (ka_window_get_selected (window)->id, ==, "I1");

  /* It is saved at once, apart from the tree and from the line-up. */
  char *saved = saved_sources (FIXTURE);
  g_assert_nonnull (saved);
  g_assert_nonnull (strstr (saved, "person-id=I1\nperson-name=Ada Moss\nperson-born=1850\n"
                                   "years=1851;\nnotes=" CENSUS_1851 ";\n"));
  g_free (saved);

  /* A card's count opens that record's sources, where more can be attached
   * without leaving the page: two for the younger Ada, from her card. */
  popover = open_sources (card_sources_button (window, "I1", "I5"));
  g_assert_cmpstr (label_text (popover, "sources-title"), ==, "Sources for Ada Moss b. 1904 (I5)");
  assert_sources_listed (popover, "");
  attach_source (popover, "1911", "Census: Ada, 7, at school");
  attach_source (popover, "1905", "Baptism, St Mary");
  assert_sources_listed (popover, "1905 Baptism, St Mary | 1911 Census: Ada, 7, at school");
  /* Each source in the list names the record it sits with: the 1911 census
   * is the younger Ada's, and says so. */
  assert_sources_attached_to (window, popover, "Ada Moss b. 1904 (I5)");
  assert_card_counts (window, "I1", "I1: 1 source; I5: 2 sources");
  g_assert_cmpstr (count_on (sources_button (window)), ==, "Sources (1)");
  g_assert_cmpstr (ka_window_get_selected (window)->id, ==, "I1");
  close_sources (popover);

  /* The elder's card lists what was attached from her page, as hers. */
  popover = open_sources (card_sources_button (window, "I1", "I1"));
  assert_sources_listed (popover, "1851 " CENSUS_1851);
  assert_sources_attached_to (window, popover, "Ada Moss b. 1850 (I1)");
  close_sources (popover);

  /* The line-up shows the same counts on the younger Ada's page, where the
   * button above the chart counts hers. */
  click_person (window, "I5");
  g_assert_cmpstr (count_on (sources_button (window)), ==, "Sources (2)");
  assert_card_counts (window, "I1", "I1: 1 source; I5: 2 sources");
  popover = open_sources (sources_button (window));
  g_assert_cmpstr (label_text (popover, "sources-title"), ==, "Sources for Ada Moss b. 1904 (I5)");
  assert_sources_listed (popover, "1905 Baptism, St Mary | 1911 Census: Ada, 7, at school");
  assert_sources_attached_to (window, popover, "Ada Moss b. 1904 (I5)");
  close_sources (popover);

  /* Someone with no line-up and no sources. */
  click_person (window, "I3");
  g_assert_cmpstr (count_on (sources_button (window)), ==, "Sources (0)");
  g_assert_true (gtk_widget_get_mapped (mark_button (window)));
  popover = open_sources (sources_button (window));
  g_assert_cmpstr (label_text (popover, "sources-title"), ==,
                   "Sources for Robin Moss b. 1876 (I3)");
  assert_sources_listed (popover, "");

  /* Moving to another person puts the open list away. */
  click_person (window, "I1");
  for (int i = 0; i < 40 && gtk_widget_get_mapped (popover); i++)
    settle ();
  g_assert_false (gtk_widget_get_mapped (popover));
  g_assert_cmpstr (count_on (sources_button (window)), ==, "Sources (1)");

  /* The counts stay with the records when one is chosen: the card that
   * folds away still has its count when it is opened again. */
  press_on_card (window, "I1", "I1", "candidate-choose");
  assert_card_counts (window, "I1", "I1: 1 source");
  click_ruled_out_line (window, "I1");
  assert_card_counts (window, "I1", "I1: 1 source; I5: 2 sources");
  popover = open_sources (card_sources_button (window, "I1", "I5"));
  attach_source (popover, "1921", "Census: Ada, 17");
  assert_sources_attached_to (window, popover, "Ada Moss b. 1904 (I5)");
  close_sources (popover);
  assert_card_counts (window, "I1", "I1: 1 source; I5: 3 sources");
  assert_cards_shown (window, "I1",
                      "Ada Moss, b. 1850, Record I1 [\u2713 Chosen]; "
                      "Ada Moss, b. 1904, Record I5 [\u2717 Cannot be this person] | "
                      REOPENED "Ada Moss b. 1904 (I5)");

  /* Discarding the line-up takes the cards away, not the sources. */
  press_in_lineup (window, "I1", "lineup-discard");
  g_assert_null (lineup_widget (window, "I1"));
  g_assert_cmpstr (count_on (sources_button (window)), ==, "Sources (1)");
  close_window (window);
  forget_lineups (FIXTURE);
  forget_sources (FIXTURE);
}

static void
test_source_needs_a_year_and_a_note (void)
{
  KaWindow *window = open_window (FIXTURE);

  click_person (window, "I1");
  GtkWidget *popover = open_sources (sources_button (window));
  GtkEntry *year = source_entry (popover, "source-year-entry");
  GtkEntry *note = source_entry (popover, "source-note-entry");

  /* Nothing is attached without a year that is a year. What was typed
   * stays, and the keyboard goes to what needs putting right. */
  const char *not_years[] = { "", "c. 1851", "18511", "0" };
  for (guint i = 0; i < G_N_ELEMENTS (not_years); i++)
    {
      attach_source (popover, not_years[i], CENSUS_1851);
      g_assert_cmpstr (sources_message (popover), ==,
                       "Give the year the source dates from as a number, such as 1851.");
      g_assert_cmpstr (gtk_entry_get_text (year), ==, not_years[i]);
      g_assert_cmpstr (gtk_entry_get_text (note), ==, CENSUS_1851);
      g_assert_cmpstr (focused_widget (window), ==, "source-year-entry");
      assert_sources_listed (popover, "");
    }

  /* Nor without a note. */
  attach_source (popover, "1851", "   ");
  g_assert_cmpstr (sources_message (popover), ==, "Add a note saying what the source is.");
  g_assert_cmpstr (gtk_entry_get_text (year), ==, "1851");
  g_assert_cmpstr (focused_widget (window), ==, "source-note-entry");
  assert_sources_listed (popover, "");
  g_assert_cmpstr (count_on (sources_button (window)), ==, "Sources (0)");
  char *saved = saved_sources (FIXTURE);
  g_assert_null (saved);

  /* Enter after the year goes on to the note, and Enter there attaches. */
  gtk_entry_set_text (year, " 1851 ");
  gtk_entry_set_text (note, "");
  gtk_widget_grab_focus (GTK_WIDGET (year));
  g_signal_emit_by_name (year, "activate");
  settle ();
  g_assert_cmpstr (focused_widget (window), ==, "source-note-entry");
  assert_sources_listed (popover, "");
  gtk_entry_set_text (note, "  Census,   Lambeth:\tAda Moss, daughter, aged 1 ");
  g_signal_emit_by_name (note, "activate");
  settle ();
  assert_sources_listed (popover, "1851 " CENSUS_1851);
  g_assert_null (sources_message (popover));
  g_assert_cmpstr (gtk_entry_get_text (year), ==, "");
  g_assert_cmpstr (gtk_entry_get_text (note), ==, "");
  g_assert_cmpstr (focused_widget (window), ==, "source-year-entry");
  g_assert_cmpstr (count_on (sources_button (window)), ==, "Sources (1)");

  /* With both typed, Enter after the year attaches too. Sources are listed
   * earliest first. */
  gtk_entry_set_text (year, "1841");
  gtk_entry_set_text (note, "Census: not yet born");
  g_signal_emit_by_name (year, "activate");
  settle ();
  assert_sources_listed (popover, "1841 Census: not yet born | 1851 " CENSUS_1851);

  /* The same source again is not a second source. */
  attach_source (popover, "1851", CENSUS_1851);
  g_assert_cmpstr (sources_message (popover), ==, "This record already has that source.");
  assert_sources_listed (popover, "1841 Census: not yet born | 1851 " CENSUS_1851);
  g_assert_cmpstr (count_on (sources_button (window)), ==, "Sources (2)");

  /* What is said does not outlive the list being put away. */
  close_sources (popover);
  popover = open_sources (sources_button (window));
  g_assert_null (sources_message (popover));
  assert_sources_listed (popover, "1841 Census: not yet born | 1851 " CENSUS_1851);

  close_sources (popover);
  close_window (window);
  forget_sources (FIXTURE);
}

static void
test_long_notes_and_long_lists_of_sources (void)
{
  const char *long_note =
    "Census, Lambeth, Surrey, HO 107/1573 folio 212 page 14: Ada Moss, daughter, aged 1, born "
    "Lambeth, in the household of Thomas Moss, waterman, and Hannah his wife, at 4 Fore Street "
    "https://example.org/a-reference-with-no-space-to-wrap-at/0123456789/0123456789/0123456789";

  /* The elder Ada already has fourteen sources, one of them long. */
  GString *years = g_string_new ("1852;");
  GString *notes = g_string_new (long_note);
  g_string_append_c (notes, ';');
  for (int i = 0; i < 13; i++)
    {
      g_string_append_printf (years, "%d;", 1861 + i);
      g_string_append_printf (notes, "Directory for %d;", 1861 + i);
    }
  char *text = g_strdup_printf ("[sources-1]\nperson-id=I1\nperson-name=Ada Moss\n"
                                "person-born=1850\nyears=%s\nnotes=%s\n", years->str, notes->str);
  char *file = ka_sources_file (FIXTURE);
  char *folder = g_path_get_dirname (file);
  forget_session ();
  forget_lineups (FIXTURE);
  g_mkdir_with_parents (folder, 0700);
  g_assert_true (g_file_set_contents (file, text, -1, NULL));
  g_free (folder);
  g_free (file);
  g_free (text);
  g_string_free (years, TRUE);
  g_string_free (notes, TRUE);

  KaWindow *window = ka_window_new (application);
  gtk_widget_show (GTK_WIDGET (ka_window_get_window (window)));
  g_assert_true (ka_window_open_path (window, FIXTURE));
  settle ();
  click_person (window, "I1");
  g_assert_cmpstr (count_on (sources_button (window)), ==, "Sources (14)");

  /* One more goes in among them, out of sight of where the list starts. */
  GtkWidget *popover = open_sources (sources_button (window));
  attach_source (popover, "1873", "Baptism of a grandchild");
  settle ();
  g_assert_cmpstr (count_on (sources_button (window)), ==, "Sources (15)");

  GtkWidget *list = find_named (popover, "sources-list");
  GList *rows = gtk_container_get_children (GTK_CONTAINER (list));
  g_assert_cmpuint (g_list_length (rows), ==, 15);
  GtkWidget *scroller = gtk_widget_get_ancestor (list, GTK_TYPE_SCROLLED_WINDOW);
  GdkRectangle view = place_in_window (window, scroller);
  GdkRectangle whole = place_in_window (window, GTK_WIDGET (ka_window_get_window (window)));
  gboolean seen_long = FALSE, seen_new = FALSE;

  /* The list scrolls rather than running off the window, with the form
   * still on show beneath it. */
  g_assert_cmpint (view.y + view.height, <, whole.height);
  GdkRectangle attach = place_in_window (window, find_named (popover, "source-attach"));
  g_assert_cmpint (attach.y, >=, view.y + view.height);
  g_assert_cmpint (attach.y + attach.height, <=, whole.height);

  for (GList *l = rows; l != NULL; l = l->next)
    {
      GtkWidget *note = find_named (l->data, "source-note");
      GdkRectangle row = place_in_window (window, l->data);
      GdkRectangle label = place_in_window (window, note);
      PangoLayout *layout = gtk_label_get_layout (GTK_LABEL (note));
      int width, height;
      pango_layout_get_pixel_size (layout, &width, &height);

      /* Every note is whole: nothing is cut off at the side or the foot. */
      g_assert_false (pango_layout_is_ellipsized (layout));
      g_assert_cmpint (width, <=, label.width);
      g_assert_cmpint (height, <=, label.height);
      g_assert_cmpint (label.x + label.width, <=, view.x + view.width);
      if (strcmp (gtk_label_get_text (GTK_LABEL (note)), long_note) == 0)
        {
          g_assert_cmpint (pango_layout_get_line_count (layout), >, 3);
          seen_long = TRUE;
        }
      /* The one just attached has been scrolled into view. */
      if (strcmp (gtk_label_get_text (GTK_LABEL (note)), "Baptism of a grandchild") == 0)
        {
          g_assert_cmpint (row.y, >=, view.y);
          g_assert_cmpint (row.y + row.height, <=, view.y + view.height);
          seen_new = TRUE;
        }
    }
  g_assert_true (seen_long);
  g_assert_true (seen_new);
  g_list_free (rows);
  assert_sources_attached_to (window, popover, "Ada Moss b. 1850 (I1)");

  close_sources (popover);
  close_window (window);
  forget_sources (FIXTURE);
}

static void
test_removing_a_source_and_putting_it_back (void)
{
  KaWindow *window = open_window (FIXTURE);

  click_person (window, "I1");
  press (mark_button (window));
  GtkWidget *popover = open_sources (card_sources_button (window, "I1", "I1"));
  attach_source (popover, "1851", CENSUS_1851);
  attach_source (popover, "1861", "Census: Ada, 11, scholar");
  attach_source (popover, "1871", "Census: wife of Ellis Reed");
  assert_card_counts (window, "I1", "I1: 3 sources; I5: No sources");

  /* The cross takes one source out of the list, the counts and the file. */
  remove_source (popover, "1861", "Census: Ada, 11, scholar");
  assert_sources_listed (popover, "1851 " CENSUS_1851 " | 1871 Census: wife of Ellis Reed");
  assert_card_counts (window, "I1", "I1: 2 sources; I5: No sources");
  g_assert_cmpstr (count_on (sources_button (window)), ==, "Sources (2)");
  char *saved = saved_sources (FIXTURE);
  g_assert_null (strstr (saved, "1861"));
  g_assert_nonnull (strstr (saved, "years=1851;1871;"));
  g_free (saved);

  /* It can be put straight back, where it was. */
  g_assert_cmpstr (sources_message (popover), ==, "Removed the source from 1861.");
  g_assert_cmpstr (focused_widget (window), ==, "sources-undo");
  press (find_named (popover, "sources-undo"));
  assert_sources_listed (popover, "1851 " CENSUS_1851 " | 1861 Census: Ada, 11, scholar | "
                                  "1871 Census: wife of Ellis Reed");
  assert_sources_attached_to (window, popover, "Ada Moss b. 1850 (I1)");
  assert_card_counts (window, "I1", "I1: 3 sources; I5: No sources");
  g_assert_null (sources_message (popover));
  g_assert_false (gtk_widget_get_mapped (find_named (popover, "sources-undo")));
  g_assert_cmpstr (focused_widget (window), ==, "source-year-entry");
  saved = saved_sources (FIXTURE);
  g_assert_nonnull (strstr (saved, "years=1851;1861;1871;"));
  g_free (saved);

  /* Two removed one after the other: only the second is offered back. */
  remove_source (popover, "1851", CENSUS_1851);
  remove_source (popover, "1871", "Census: wife of Ellis Reed");
  assert_sources_listed (popover, "1861 Census: Ada, 11, scholar");
  g_assert_cmpstr (sources_message (popover), ==, "Removed the source from 1871.");
  press (find_named (popover, "sources-undo"));
  assert_sources_listed (popover, "1861 Census: Ada, 11, scholar | "
                                  "1871 Census: wife of Ellis Reed");

  /* Attaching another, or putting the list away, ends the offer. */
  remove_source (popover, "1871", "Census: wife of Ellis Reed");
  attach_source (popover, "1881", "Census: Ada Reed, widow");
  g_assert_null (sources_message (popover));
  g_assert_false (gtk_widget_get_mapped (find_named (popover, "sources-undo")));
  remove_source (popover, "1881", "Census: Ada Reed, widow");
  close_sources (popover);
  popover = open_sources (card_sources_button (window, "I1", "I1"));
  g_assert_null (sources_message (popover));
  g_assert_false (gtk_widget_get_mapped (find_named (popover, "sources-undo")));
  assert_sources_listed (popover, "1861 Census: Ada, 11, scholar");

  /* With the last one gone the record has no sources and nothing is saved. */
  remove_source (popover, "1861", "Census: Ada, 11, scholar");
  assert_sources_listed (popover, "");
  assert_card_counts (window, "I1", "I1: No sources; I5: No sources");
  g_assert_cmpstr (count_on (sources_button (window)), ==, "Sources (0)");
  saved = saved_sources (FIXTURE);
  g_assert_null (saved);
  g_assert_null (ka_window_get_notice (window));

  close_sources (popover);
  close_window (window);
  forget_lineups (FIXTURE);
  forget_sources (FIXTURE);
}

static void
test_sources_are_still_there_after_relaunch (void)
{
  gboolean restored;
  char *path = write_temp (TWO_MARYS);
  KaWindow *window = open_window (path);

  /* The Mary in the family is uncertain, and each Mary has her sources. */
  click_person (window, "I2");
  press (mark_button (window));
  GtkWidget *popover = open_sources (card_sources_button (window, "I2", "I2"));
  attach_source (popover, "1921", "Census: Mary Hale, wife; with Tom and Jo");
  close_sources (popover);
  popover = open_sources (card_sources_button (window, "I2", "I4"));
  attach_source (popover, "1901", "Census: Mary Pike, 2, daughter of Abel");
  attach_source (popover, "1911", "Census: Mary Pike, 12");
  close_sources (popover);
  assert_card_counts (window, "I2", "I2: 1 source; I4: 2 sources");

  /* They come back with the tree, on the records they were attached to. */
  window = relaunch (window, &restored);
  g_assert_true (restored);
  g_assert_null (ka_window_get_notice (window));
  g_assert_cmpstr (ka_window_get_selected (window)->id, ==, "I2");
  g_assert_cmpstr (count_on (sources_button (window)), ==, "Sources (1)");
  assert_card_counts (window, "I2", "I2: 1 source; I4: 2 sources");
  popover = open_sources (card_sources_button (window, "I2", "I4"));
  assert_sources_listed (popover, "1901 Census: Mary Pike, 2, daughter of Abel | "
                                  "1911 Census: Mary Pike, 12");
  assert_sources_attached_to (window, popover, "Mary Pike b. 1899 (I4)");
  close_sources (popover);

  /* Another program renumbers the file, the two Marys swapping IDs. Each
   * keeps her own sources. */
  char *swapped = g_strdup (TWO_MARYS);
  char *first = strstr (swapped, "@I2@ INDI");
  char *second = strstr (swapped, "@I4@ INDI");
  g_assert_nonnull (first);
  g_assert_nonnull (second);
  first[2] = '4';
  second[2] = '2';
  for (char *p = swapped; (p = strstr (p, "WIFE @I2@")) != NULL; p++)
    p[7] = '4';
  for (char *p = swapped; (p = strstr (p, "CHIL @I4@")) != NULL; p++)
    p[7] = '2';
  g_assert_true (g_file_set_contents (path, swapped, -1, NULL));
  g_free (swapped);
  window = relaunch (window, &restored);
  g_assert_true (restored);
  g_assert_null (ka_window_get_notice (window));
  g_assert_cmpstr (ka_window_get_selected (window)->id, ==, "I4");
  g_assert_cmpint (ka_window_get_selected (window)->birth_year, ==, 1902);
  g_assert_cmpstr (count_on (sources_button (window)), ==, "Sources (1)");
  assert_card_counts (window, "I4", "I4: 1 source; I2: 2 sources");
  popover = open_sources (sources_button (window));
  assert_sources_listed (popover, "1921 Census: Mary Hale, wife; with Tom and Jo");
  assert_sources_attached_to (window, popover, "Mary Pike b. 1902 (I4)");
  close_sources (popover);
  popover = open_sources (card_sources_button (window, "I4", "I2"));
  assert_sources_listed (popover, "1901 Census: Mary Pike, 2, daughter of Abel | "
                                  "1911 Census: Mary Pike, 12");
  assert_sources_attached_to (window, popover, "Mary Pike b. 1899 (I2)");
  close_sources (popover);

  /* The other Mary is deleted from the file. Her sources cannot be shown,
   * and the viewer says that they have been kept. */
  g_assert_true (g_file_set_contents (
                   path,
                   "0 HEAD\n"
                   "0 @I1@ INDI\n1 NAME Tom /Hale/\n1 BIRT\n2 DATE 1900\n"
                   "0 @I4@ INDI\n1 NAME Mary /Pike/\n1 BIRT\n2 DATE 1902\n"
                   "0 @F1@ FAM\n1 HUSB @I1@\n1 WIFE @I4@\n"
                   "0 TRLR\n", -1, NULL));
  window = relaunch (window, &restored);
  g_assert_true (restored);
  g_assert_cmpstr (ka_window_get_notice (window), ==,
                   "2 saved sources are attached to records that could not be found in this "
                   "tree. They have been kept, but are not shown.");
  g_assert_cmpstr (count_on (sources_button (window)), ==, "Sources (1)");
  click_person (window, "I1");
  g_assert_cmpstr (count_on (sources_button (window)), ==, "Sources (0)");
  char *saved = saved_sources (path);
  g_assert_nonnull (strstr (saved, "Census: Mary Pike, 12"));
  g_free (saved);

  /* Another tree has sources of its own: these are not attached to the
   * records that happen to have the same IDs there. */
  g_assert_true (ka_window_open_path (window, FIXTURE));
  settle ();
  g_assert_null (ka_window_get_notice (window));
  click_person (window, "I4");
  g_assert_cmpstr (count_on (sources_button (window)), ==, "Sources (0)");
  popover = open_sources (sources_button (window));
  g_assert_cmpstr (label_text (popover, "sources-title"), ==,
                   "Sources for Clara Lane b. 1880 (I4)");
  assert_sources_listed (popover, "");
  close_sources (popover);
  close_window (window);

  forget_lineups (path);
  forget_sources (path);
  forget_lineups (FIXTURE);
  forget_sources (FIXTURE);
  g_remove (path);
  g_free (path);
}

static void
test_source_that_cannot_be_saved (void)
{
  KaWindow *window = open_window (FIXTURE);
  char *file = ka_sources_file (FIXTURE);
  char *folder = g_path_get_dirname (file);
  char *parent = g_path_get_dirname (folder);

  /* Something else is where the folder of sources should be. */
  g_rmdir (folder);
  g_mkdir_with_parents (parent, 0700);
  g_assert_true (g_file_set_contents (folder, "in the way", -1, NULL));

  click_person (window, "I1");
  GtkWidget *popover = open_sources (sources_button (window));
  attach_source (popover, "1851", CENSUS_1851);
  g_assert_nonnull (ka_window_get_notice (window));
  g_assert_true (g_str_has_prefix (ka_window_get_notice (window),
                                   "This change could not be saved, so it will be gone the "
                                   "next time the tree is opened."));
  /* It is still made for now. */
  assert_sources_listed (popover, "1851 " CENSUS_1851);
  g_assert_cmpstr (count_on (sources_button (window)), ==, "Sources (1)");

  g_remove (folder);
  close_sources (popover);
  close_window (window);
  g_free (parent);
  g_free (folder);
  g_free (file);
}

/* ---- sources of a line-up ---------------------------------------------- */

/* The button of a line-up that adds a source to the line-up itself. */
static GtkWidget *
lineup_sources_button (KaWindow *window, const char *place_id)
{
  GtkWidget *button = find_named (lineup_widget (window, place_id), "lineup-sources");
  g_assert_nonnull (button);
  return button;
}

static void
append_fit (GtkWidget *label, gpointer user_data)
{
  GString *out = user_data;
  g_assert_cmpstr (gtk_widget_get_name (label), ==, "candidate-fit");
  g_assert_true (gtk_widget_get_mapped (label));
  g_assert_false (pango_layout_is_ellipsized (gtk_label_get_layout (GTK_LABEL (label))));
  g_string_append_printf (out, "%s%s", out->len > 0 ? " | " : "",
                          gtk_label_get_text (GTK_LABEL (label)));
}

/* The marks on one card that is on show, top to bottom, which have to be on
 * the card, whole, above its buttons. "" when the card has none. */
static char *
fits_on_card (KaWindow *window, const char *place_id, const char *id)
{
  GtkWidget *card = card_widget (window, place_id, id);
  g_assert_nonnull (card);
  g_assert_true (gtk_widget_get_mapped (card));
  GtkWidget *fits = find_named (card, "candidate-fits");
  GString *out = g_string_new (NULL);
  g_assert_nonnull (fits);
  gtk_container_foreach (GTK_CONTAINER (fits), append_fit, out);
  g_assert_true (gtk_widget_get_mapped (fits) == (out->len > 0));

  if (out->len > 0)
    {
      GdkRectangle box = place_in_window (window, card);
      GdkRectangle marks = place_in_window (window, fits);
      GdkRectangle status = place_in_window (window, find_named (card, "candidate-status"));
      GdkRectangle relatives = place_in_window (window, find_named (card, "candidate-relatives"));
      g_assert_cmpint (marks.x, >=, box.x);
      g_assert_cmpint (marks.x + marks.width, <=, box.x + box.width);
      g_assert_cmpint (marks.y, >=, status.y + status.height);
      g_assert_cmpint (marks.y + marks.height, <=, relatives.y);
    }
  return g_string_free (out, FALSE);
}

static void
assert_fits_on_card (KaWindow *window, const char *place_id, const char *id,
                     const char *expected)
{
  char *actual = fits_on_card (window, place_id, id);
  g_assert_cmpstr (actual, ==, expected);
  g_free (actual);
}

/* The whole of a line-up is on show above the chart: nothing of it has been
 * pushed out of sight by the marks on its cards. */
static void
assert_lineup_is_whole (KaWindow *window, const char *place_id)
{
  GtkWidget *lineup = lineup_widget (window, place_id);
  g_assert_nonnull (lineup);
  GtkWidget *scroller = gtk_widget_get_ancestor (lineup, GTK_TYPE_SCROLLED_WINDOW);
  for (int i = 0; i < 40; i++)
    {
      GdkRectangle view = place_in_window (window, scroller);
      GdkRectangle box = place_in_window (window, lineup);
      if (box.y >= view.y && box.y + box.height <= view.y + view.height)
        break;
      settle ();
    }
  GdkRectangle view = place_in_window (window, scroller);
  GdkRectangle box = place_in_window (window, lineup);
  GdkRectangle discard = place_in_window (window, find_named (lineup, "lineup-discard"));
  g_assert_cmpint (box.y, >=, view.y);
  g_assert_cmpint (box.y + box.height, <=, view.y + view.height);
  g_assert_cmpint (discard.y + discard.height, <=, view.y + view.height);
}

static char *
saved_lineups (const char *path)
{
  char *file = ka_lineups_file (path);
  char *saved = NULL;
  g_file_get_contents (file, &saved, NULL, NULL);
  g_free (file);
  return saved;
}

#define IN_LINEUP "In this line-up, not attached to a record"

/* Every source listed in an open popover says this about where it sits. */
static void
assert_sources_sit (GtkWidget *popover, const char *expected)
{
  GtkWidget *list = find_named (popover, "sources-list");
  GList *rows = gtk_container_get_children (GTK_CONTAINER (list));
  guint n = 0;
  for (GList *l = rows; l != NULL; l = l->next)
    if (gtk_widget_get_visible (l->data))
      {
        g_assert_cmpstr (label_text (l->data, "source-record"), ==, expected);
        n++;
      }
  g_assert_cmpuint (n, >, 0);
  g_list_free (rows);
}

static void
test_lineup_source_marks_both_cards (void)
{
  gboolean restored;
  KaWindow *window = open_window (FIXTURE);

  /* The elder Ada is uncertain and nothing is chosen. No card has a mark,
   * and the line-up offers to add a source. */
  click_person (window, "I1");
  press (mark_button (window));
  assert_cards_shown (window, "I1", BOTH_ADAS);
  assert_fits_on_card (window, "I1", "I1", "");
  assert_fits_on_card (window, "I1", "I5", "");
  g_assert_cmpstr (count_on (lineup_sources_button (window, "I1")), ==, "Add a Source\u2026");

  /* The 1851 census is added from the line-up, not to either Ada. */
  GtkWidget *popover = open_sources (lineup_sources_button (window, "I1"));
  g_assert_cmpstr (label_text (popover, "sources-title"), ==,
                   "Sources about the person the tree calls Ada Moss b. 1850 (I1)");
  assert_sources_listed (popover, "");
  g_assert_cmpstr (focused_widget (window), ==, "source-year-entry");
  attach_source (popover, "1851", CENSUS_1851);
  assert_sources_listed (popover, "1851 " CENSUS_1851);
  assert_sources_sit (popover, IN_LINEUP);
  g_assert_null (sources_message (popover));
  g_assert_null (ka_window_get_notice (window));

  /* Both cards are marked straight away, under the open list: the year fits
   * the Ada born in 1850 and not the Ada born in 1904. */
  assert_fits_on_card (window, "I1", "I1", "\u2713 1851 fits: born 1850");
  assert_fits_on_card (window, "I1", "I5", "\u2717 1851 does not fit: born 1904");
  g_assert_true (gtk_widget_get_mapped (popover));

  /* It is not attached to a record: nobody's count has changed, the line-up
   * is as undecided as it was, and it is saved with the line-up. */
  assert_card_counts (window, "I1", "I1: No sources; I5: No sources");
  g_assert_cmpstr (count_on (sources_button (window)), ==, "Sources (0)");
  assert_cards_shown (window, "I1", BOTH_ADAS);
  g_assert_cmpint (ka_window_get_selected (window)->standing, ==, KA_STANDING_UNCERTAIN);
  char *saved = saved_lineups (FIXTURE);
  g_assert_nonnull (strstr (saved, "chosen=0\n"));
  g_assert_nonnull (strstr (saved, "source-years=1851;\nsource-notes=" CENSUS_1851 ";\n"));
  g_free (saved);
  saved = saved_sources (FIXTURE);
  g_assert_null (saved);

  /* Each source added is a mark on every card, earliest first: one from
   * before either birth, and one from after both. */
  attach_source (popover, "1911", "Census: Ada, 7");
  attach_source (popover, "1841", "Census: no Ada in the household");
  assert_sources_listed (popover, "1841 Census: no Ada in the household | 1851 " CENSUS_1851
                                  " | 1911 Census: Ada, 7");
  assert_fits_on_card (window, "I1", "I1",
                       "\u2717 1841 does not fit: born 1850 | \u2713 1851 fits: born 1850 | "
                       "\u2713 1911 fits: born 1850");
  assert_fits_on_card (window, "I1", "I5",
                       "\u2717 1841 does not fit: born 1904 | "
                       "\u2717 1851 does not fit: born 1904 | \u2713 1911 fits: born 1904");

  /* The same source is not added twice, and one without a year is not added. */
  attach_source (popover, "1851", CENSUS_1851);
  g_assert_cmpstr (sources_message (popover), ==, "This line-up already has that source.");
  attach_source (popover, "about 1851", "Census");
  g_assert_cmpstr (sources_message (popover), ==,
                   "Give the year the source dates from as a number, such as 1851.");
  assert_fits_on_card (window, "I1", "I5",
                       "\u2717 1841 does not fit: born 1904 | "
                       "\u2717 1851 does not fit: born 1904 | \u2713 1911 fits: born 1904");

  /* Removing one takes its mark off both cards, and Undo puts it back. */
  remove_source (popover, "1841", "Census: no Ada in the household");
  remove_source (popover, "1911", "Census: Ada, 7");
  assert_fits_on_card (window, "I1", "I1", "\u2713 1851 fits: born 1850");
  assert_fits_on_card (window, "I1", "I5", "\u2717 1851 does not fit: born 1904");
  g_assert_cmpstr (sources_message (popover), ==, "Removed the source from 1911.");
  press (find_named (popover, "sources-undo"));
  assert_sources_listed (popover, "1851 " CENSUS_1851 " | 1911 Census: Ada, 7");
  assert_sources_sit (popover, IN_LINEUP);
  assert_fits_on_card (window, "I1", "I5",
                       "\u2717 1851 does not fit: born 1904 | \u2713 1911 fits: born 1904");
  remove_source (popover, "1911", "Census: Ada, 7");
  close_sources (popover);

  /* With the list put away the cards are side by side, marks and all, and
   * the line-up is whole above the chart. A mark says what its source is. */
  assert_fits_on_card (window, "I1", "I1", "\u2713 1851 fits: born 1850");
  assert_fits_on_card (window, "I1", "I5", "\u2717 1851 does not fit: born 1904");
  assert_side_by_side (window, card_widget (window, "I1", "I1"), card_widget (window, "I1", "I5"));
  assert_lineup_is_whole (window, "I1");
  char *tip = gtk_widget_get_tooltip_text (
    find_named (card_widget (window, "I1", "I5"), "candidate-fit"));
  g_assert_cmpstr (tip, ==, "1851 \u00b7 " CENSUS_1851);
  g_free (tip);

  /* The marks are on the younger Ada's page too, and after a relaunch. */
  click_person (window, "I5");
  assert_fits_on_card (window, "I1", "I1", "\u2713 1851 fits: born 1850");
  assert_fits_on_card (window, "I1", "I5", "\u2717 1851 does not fit: born 1904");
  click_person (window, "I1");
  window = relaunch (window, &restored);
  g_assert_true (restored);
  assert_cards_shown (window, "I1", BOTH_ADAS);
  assert_fits_on_card (window, "I1", "I1", "\u2713 1851 fits: born 1850");
  assert_fits_on_card (window, "I1", "I5", "\u2717 1851 does not fit: born 1904");
  popover = open_sources (lineup_sources_button (window, "I1"));
  assert_sources_listed (popover, "1851 " CENSUS_1851);
  close_sources (popover);

  /* A source attached to a record is counted on its card and is not one of
   * the line-up's: it marks nothing. */
  popover = open_sources (card_sources_button (window, "I1", "I5"));
  attach_source (popover, "1911", "Census: Ada, 7");
  assert_sources_attached_to (window, popover, "Ada Moss b. 1904 (I5)");
  close_sources (popover);
  assert_card_counts (window, "I1", "I1: No sources; I5: 1 source");
  assert_fits_on_card (window, "I1", "I5", "\u2717 1851 does not fit: born 1904");

  /* Once the elder is chosen her card keeps its mark, and the census has
   * gone with her: it is one of her sources now. The younger's mark is
   * folded away with her card, and still there when the card is opened
   * again, with the whole line-up on show. */
  press_on_card (window, "I1", "I1", "candidate-choose");
  assert_cards_shown (window, "I1",
                      "Ada Moss, b. 1850, Record I1 [\u2713 Chosen] | "
                      FOLDED "Ada Moss b. 1904 (I5)");
  assert_fits_on_card (window, "I1", "I1", "\u2713 1851 fits: born 1850");
  assert_card_counts (window, "I1", "I1: 1 source");
  g_assert_cmpstr (count_on (sources_button (window)), ==, "Sources (1)");
  click_ruled_out_line (window, "I1");
  assert_fits_on_card (window, "I1", "I5", "\u2717 1851 does not fit: born 1904");
  assert_lineup_is_whole (window, "I1");
  popover = open_sources (lineup_sources_button (window, "I1"));
  attach_source (popover, "1861", "Census: Ada, 11, scholar");
  close_sources (popover);
  assert_fits_on_card (window, "I1", "I1",
                       "\u2713 1851 fits: born 1850 | \u2713 1861 fits: born 1850");
  assert_lineup_is_whole (window, "I1");
  press_in_lineup (window, "I1", "lineup-undo");
  assert_cards_shown (window, "I1", BOTH_ADAS);
  assert_fits_on_card (window, "I1", "I5",
                       "\u2717 1851 does not fit: born 1904 | "
                       "\u2717 1861 does not fit: born 1904");
  assert_card_counts (window, "I1", "I1: No sources; I5: 1 source");

  /* Discarding the line-up does not throw its sources away. They were about
   * the person the tree calls Ada Moss b. 1850, and are now attached to her
   * own record; the younger Ada's are as they were. */
  press_in_lineup (window, "I1", "lineup-discard");
  g_assert_null (lineup_widget (window, "I1"));
  g_assert_null (ka_window_get_notice (window));
  g_assert_cmpstr (count_on (sources_button (window)), ==, "Sources (2)");
  popover = open_sources (sources_button (window));
  assert_sources_listed (popover, "1851 " CENSUS_1851 " | 1861 Census: Ada, 11, scholar");
  assert_sources_attached_to (window, popover, "Ada Moss b. 1850 (I1)");
  close_sources (popover);
  click_person (window, "I5");
  g_assert_cmpstr (count_on (sources_button (window)), ==, "Sources (1)");
  saved = saved_lineups (FIXTURE);
  g_assert_null (saved);

  /* A new line-up starts with no sources of its own. */
  click_person (window, "I1");
  press (mark_button (window));
  assert_fits_on_card (window, "I1", "I1", "");
  assert_card_counts (window, "I1", "I1: 2 sources; I5: 1 source");
  close_window (window);
  forget_lineups (FIXTURE);
  forget_sources (FIXTURE);
}

static void
test_lineup_source_against_loose_births (void)
{
  gboolean restored;
  /* Five people called Kit Moss: born in 1850, before 1850, about 1850,
   * after 1850, and with no birth recorded. */
  char *path = write_temp (
    "0 HEAD\n"
    "0 @I1@ INDI\n1 NAME Kit /Moss/\n1 BIRT\n2 DATE 4 JUN 1850\n"
    "0 @I2@ INDI\n1 NAME Kit /Moss/\n1 BIRT\n2 DATE BEF 1850\n"
    "0 @I3@ INDI\n1 NAME Kit /Moss/\n1 BIRT\n2 DATE ABT 1850\n"
    "0 @I4@ INDI\n1 NAME Kit /Moss/\n1 BIRT\n2 DATE AFT 1850\n"
    "0 @I5@ INDI\n1 NAME Kit /Moss/\n"
    "0 TRLR\n");
  KaWindow *window = open_window (path);

  click_person (window, "I1");
  press (mark_button (window));
  GtkWidget *popover = open_sources (lineup_sources_button (window, "I1"));
  attach_source (popover, "1845", "Baptism of Kit Moss");
  attach_source (popover, "1850", "Baptism of Christopher Moss");
  close_sources (popover);

  /* A birth that is only known loosely is not marked as a misfit when it
   * may not be one, and a card with no birth year says there is nothing to
   * check. Each mark gives the birth as the card does. */
  assert_fits_on_card (window, "I1", "I1",
                       "\u2717 1845 does not fit: born 1850 | \u2713 1850 fits: born 1850");
  assert_fits_on_card (window, "I1", "I2",
                       "? 1845 may fit: born before 1850 | \u2713 1850 fits: born before 1850");
  assert_fits_on_card (window, "I1", "I3",
                       "\u2717 1845 does not fit: born c. 1850 | \u2713 1850 fits: born c. 1850");
  assert_fits_on_card (window, "I1", "I4",
                       "\u2717 1845 does not fit: born after 1850 | "
                       "? 1850 may fit: born after 1850");
  assert_fits_on_card (window, "I1", "I5",
                       "? 1845 cannot be checked: no birth year | "
                       "? 1850 cannot be checked: no birth year");
  g_assert_cmpstr (label_text (card_widget (window, "I1", "I2"), "candidate-year"), ==,
                   "b. before 1850");

  /* A record that has since left the file is judged by the birth it had. */
  g_assert_true (g_file_set_contents (
                   path,
                   "0 HEAD\n"
                   "0 @I1@ INDI\n1 NAME Kit /Moss/\n1 BIRT\n2 DATE 4 JUN 1850\n"
                   "0 @I2@ INDI\n1 NAME Kit /Moss/\n1 BIRT\n2 DATE BEF 1850\n"
                   "0 TRLR\n", -1, NULL));
  window = relaunch (window, &restored);
  g_assert_true (restored);
  assert_fits_on_card (window, "I1", "I2",
                       "? 1845 may fit: born before 1850 | \u2713 1850 fits: born before 1850");
  GtkWidget *gone = card_widget (window, "I1", "I4");
  g_assert_cmpstr (label_text (gone, "candidate-status"), ==, "No longer in this tree");
  GtkWidget *marks = find_named (gone, "candidate-fits");
  GString *out = g_string_new (NULL);
  gtk_container_foreach (GTK_CONTAINER (marks), append_fit, out);
  g_assert_cmpstr (out->str, ==,
                   "\u2717 1845 does not fit: born after 1850 | ? 1850 may fit: born after 1850");
  g_string_free (out, TRUE);

  close_window (window);
  forget_lineups (path);
  forget_sources (path);
  g_remove (path);
  g_free (path);
}

/* Where each source listed in an open popover says it sits, top to bottom. */
static void
assert_sources_sit_each (GtkWidget *popover, const char *expected)
{
  GtkWidget *list = find_named (popover, "sources-list");
  GList *rows = gtk_container_get_children (GTK_CONTAINER (list));
  GString *out = g_string_new (NULL);
  for (GList *l = rows; l != NULL; l = l->next)
    if (gtk_widget_get_visible (l->data))
      g_string_append_printf (out, "%s%s", out->len > 0 ? " | " : "",
                              label_text (l->data, "source-record"));
  g_assert_cmpstr (out->str, ==, expected);
  g_string_free (out, TRUE);
  g_list_free (rows);
}

#define OLDER_MARY "Mary Pike b. 1899 (I4)"
#define MARYS_OWN "1901 Census: Mary Pike, 2, daughter of Abel"
#define MARYS_ADDED "1900 Baptism of Mary Pike | 1921 Census: Mary Hale, wife of Tom"
#define MARYS_FOLLOWED \
  "1900 Baptism of Mary Pike | " MARYS_OWN " | 1921 Census: Mary Hale, wife of Tom"
#define FROM_LINEUP " \u00b7 from the line-up"

static void
test_lineup_sources_follow_the_accepted_record (void)
{
  gboolean restored;
  char *path = write_temp (TWO_MARYS);
  KaWindow *window = open_window (path);

  /* The Mary in the family is uncertain. The other Mary has a source of her
   * own, and two are added to the line-up while it is undecided. */
  click_person (window, "I2");
  press (mark_button (window));
  GtkWidget *popover = open_sources (card_sources_button (window, "I2", "I4"));
  attach_source (popover, "1901", "Census: Mary Pike, 2, daughter of Abel");
  close_sources (popover);
  popover = open_sources (lineup_sources_button (window, "I2"));
  attach_source (popover, "1921", "Census: Mary Hale, wife of Tom");
  attach_source (popover, "1900", "Baptism of Mary Pike");
  assert_sources_sit_each (popover, IN_LINEUP " | " IN_LINEUP);
  close_sources (popover);
  assert_fits_on_card (window, "I2", "I2",
                       "\u2717 1900 does not fit: born 1902 | \u2713 1921 fits: born 1902");
  assert_fits_on_card (window, "I2", "I4",
                       "\u2713 1900 fits: born 1899 | \u2713 1921 fits: born 1899");

  /* Until a record is accepted they are on nobody's record. */
  assert_card_counts (window, "I2", "I2: No sources; I4: 1 source");
  g_assert_cmpstr (count_on (sources_button (window)), ==, "Sources (0)");

  /* The other Mary is accepted. The sources added in the line-up have
   * followed her onto her record: her card and her page count them, */
  press_on_card (window, "I2", "I4", "candidate-choose");
  g_assert_cmpstr (ka_window_get_selected (window)->id, ==, "I4");
  assert_cards_shown (window, "I2",
                      "Mary Pike, b. 1899, Record I4 [\u2713 Chosen] | "
                      FOLDED "Mary Pike b. 1902 (I2)");
  assert_card_counts (window, "I2", "I4: 3 sources");
  g_assert_cmpstr (count_on (sources_button (window)), ==, "Sources (3)");
  g_assert_null (ka_window_get_notice (window));

  /* and her list has them with her own, each saying it is attached to her
   * and which of them came from the line-up. */
  popover = open_sources (sources_button (window));
  g_assert_cmpstr (label_text (popover, "sources-title"), ==, "Sources for " OLDER_MARY);
  assert_sources_listed (popover, MARYS_FOLLOWED);
  assert_sources_sit_each (popover,
                           "Attached to " OLDER_MARY FROM_LINEUP " | Attached to " OLDER_MARY
                           " | Attached to " OLDER_MARY FROM_LINEUP);
  close_sources (popover);
  popover = open_sources (card_sources_button (window, "I2", "I4"));
  assert_sources_listed (popover, MARYS_FOLLOWED);
  close_sources (popover);

  /* The line-up still lists them, as attached to the record chosen, and the
   * cards keep their marks. The Mary who was ruled out gained nothing. */
  popover = open_sources (lineup_sources_button (window, "I2"));
  assert_sources_listed (popover, MARYS_ADDED);
  assert_sources_sit_each (popover,
                           "Attached to " OLDER_MARY ", the record chosen | "
                           "Attached to " OLDER_MARY ", the record chosen");
  close_sources (popover);
  assert_fits_on_card (window, "I2", "I4",
                       "\u2713 1900 fits: born 1899 | \u2713 1921 fits: born 1899");
  click_ruled_out_line (window, "I2");
  assert_card_counts (window, "I2", "I2: No sources; I4: 3 sources");
  assert_fits_on_card (window, "I2", "I2",
                       "\u2717 1900 does not fit: born 1902 | \u2713 1921 fits: born 1902");
  assert_lineup_is_whole (window, "I2");

  /* One added to the line-up now goes straight onto the record kept. */
  popover = open_sources (lineup_sources_button (window, "I2"));
  attach_source (popover, "1911", "Census: Mary Pike, 12");
  assert_card_counts (window, "I2", "I2: No sources; I4: 4 sources");
  g_assert_cmpstr (count_on (sources_button (window)), ==, "Sources (4)");
  remove_source (popover, "1911", "Census: Mary Pike, 12");
  assert_card_counts (window, "I2", "I2: No sources; I4: 3 sources");
  g_assert_cmpstr (count_on (sources_button (window)), ==, "Sources (3)");
  close_sources (popover);

  /* On her record, one that came from the line-up can be removed like any
   * other: it goes from the line-up and the cards as well. Undo puts it
   * back where it was. */
  popover = open_sources (sources_button (window));
  remove_source (popover, "1900", "Baptism of Mary Pike");
  assert_sources_listed (popover, MARYS_OWN " | 1921 Census: Mary Hale, wife of Tom");
  g_assert_cmpstr (count_on (sources_button (window)), ==, "Sources (2)");
  assert_card_counts (window, "I2", "I2: No sources; I4: 2 sources");
  assert_fits_on_card (window, "I2", "I2", "\u2713 1921 fits: born 1902");
  char *saved = saved_lineups (path);
  g_assert_nonnull (strstr (saved, "source-years=1921;\n"));
  g_free (saved);
  press (find_named (popover, "sources-undo"));
  assert_sources_listed (popover, MARYS_FOLLOWED);
  assert_sources_sit_each (popover,
                           "Attached to " OLDER_MARY FROM_LINEUP " | Attached to " OLDER_MARY
                           " | Attached to " OLDER_MARY FROM_LINEUP);
  assert_fits_on_card (window, "I2", "I2",
                       "\u2717 1900 does not fit: born 1902 | \u2713 1921 fits: born 1902");
  assert_card_counts (window, "I2", "I2: No sources; I4: 3 sources");

  /* She cannot be given one of them a second time. */
  attach_source (popover, "1921", "Census: Mary Hale, wife of Tom");
  g_assert_cmpstr (sources_message (popover), ==, "This record already has that source.");
  assert_sources_listed (popover, MARYS_FOLLOWED);
  close_sources (popover);

  /* They are saved with the line-up, whose choice they follow; only her own
   * source is saved as hers. */
  saved = saved_lineups (path);
  g_assert_nonnull (strstr (saved, "chosen=2\n"));
  g_assert_nonnull (strstr (saved, "source-years=1900;1921;\n"));
  g_free (saved);
  saved = saved_sources (path);
  g_assert_nonnull (strstr (saved, "years=1901;\n"));
  g_assert_null (strstr (saved, "1921"));
  g_free (saved);

  /* The choice is switched to the first Mary: they follow to her, and the
   * view with them. */
  press_on_card (window, "I2", "I2", "candidate-choose");
  g_assert_cmpstr (ka_window_get_selected (window)->id, ==, "I2");
  g_assert_cmpstr (count_on (sources_button (window)), ==, "Sources (2)");
  click_ruled_out_line (window, "I2");
  assert_card_counts (window, "I2", "I2: 2 sources; I4: 1 source");
  popover = open_sources (card_sources_button (window, "I2", "I4"));
  assert_sources_listed (popover, MARYS_OWN);
  assert_sources_attached_to (window, popover, OLDER_MARY);
  close_sources (popover);

  /* The choice is undone: they are the line-up's alone again, and still
   * mark the cards. */
  press_in_lineup (window, "I2", "lineup-undo");
  assert_card_counts (window, "I2", "I2: No sources; I4: 1 source");
  g_assert_cmpstr (count_on (sources_button (window)), ==, "Sources (0)");
  popover = open_sources (lineup_sources_button (window, "I2"));
  assert_sources_sit_each (popover, IN_LINEUP " | " IN_LINEUP);
  close_sources (popover);
  assert_fits_on_card (window, "I2", "I4",
                       "\u2713 1900 fits: born 1899 | \u2713 1921 fits: born 1899");

  /* Accepted again, they are still with her after a relaunch. */
  press_on_card (window, "I2", "I4", "candidate-choose");
  window = relaunch (window, &restored);
  g_assert_true (restored);
  g_assert_cmpstr (ka_window_get_selected (window)->id, ==, "I4");
  g_assert_cmpstr (count_on (sources_button (window)), ==, "Sources (3)");
  assert_card_counts (window, "I2", "I4: 3 sources");

  /* Discarding the line-up leaves them on the record that was kept,
   * attached to it like her own; the other Mary has none. */
  press_in_lineup (window, "I2", "lineup-discard");
  g_assert_null (lineup_widget (window, "I2"));
  g_assert_null (ka_window_get_notice (window));
  click_person (window, "I4");
  g_assert_cmpstr (count_on (sources_button (window)), ==, "Sources (3)");
  popover = open_sources (sources_button (window));
  assert_sources_listed (popover, MARYS_FOLLOWED);
  assert_sources_attached_to (window, popover, OLDER_MARY);
  close_sources (popover);
  click_person (window, "I2");
  g_assert_cmpstr (count_on (sources_button (window)), ==, "Sources (0)");
  saved = saved_sources (path);
  g_assert_nonnull (strstr (saved, "years=1900;1901;1921;\n"));
  g_free (saved);
  saved = saved_lineups (path);
  g_assert_null (saved);

  close_window (window);
  forget_lineups (path);
  forget_sources (path);
  g_remove (path);
  g_free (path);
}

/* ---- comparing two records --------------------------------------------- */

#define DASH "\u2014"
/* The side of a source's row that is not its record's. */
#define BLANK ""

static GtkWidget *
compare_button (KaWindow *window, const char *place_id)
{
  GtkWidget *button = find_named (lineup_widget (window, place_id), "lineup-compare");
  g_assert_nonnull (button);
  g_assert_true (gtk_widget_get_mapped (button));
  return button;
}

/* Opens the comparison of a line-up, as a click on "Compare Households"
 * does, and returns the window that opens. */
static GtkWidget *
open_comparison (KaWindow *window, const char *place_id)
{
  press (compare_button (window, place_id));
  GtkWidget *dialog = ka_window_get_comparison (window);
  g_assert_nonnull (dialog);
  for (int i = 0; i < 40 && !gtk_widget_get_mapped (dialog); i++)
    settle ();
  g_assert_true (gtk_widget_get_mapped (dialog));
  g_assert_true (gtk_widget_get_mapped (find_named (dialog, "comparison-list")));
  g_assert_true (gtk_window_get_modal (GTK_WINDOW (dialog)));
  g_assert_true (gtk_window_get_transient_for (GTK_WINDOW (dialog)) ==
                 ka_window_get_window (window));
  g_assert_cmpstr (gtk_window_get_title (GTK_WINDOW (dialog)), ==, "Compare Households");
  return dialog;
}

/* Puts the comparison away as Escape does. */
static void
close_comparison (KaWindow *window)
{
  GtkWidget *dialog = ka_window_get_comparison (window);
  g_assert_nonnull (dialog);
  g_signal_emit_by_name (dialog, "close");
  for (int i = 0; i < 40 && ka_window_get_comparison (window) != NULL; i++)
    settle ();
  g_assert_null (ka_window_get_comparison (window));
}

/* The record a column of the comparison is headed by: 0 for the first. */
static const char *
compared_record (GtkWidget *dialog, int side)
{
  GtkTreeView *view = GTK_TREE_VIEW (find_named (dialog, "comparison-list"));
  GtkWidget *heading = gtk_tree_view_column_get_widget (gtk_tree_view_get_column (view, side));
  g_assert_nonnull (heading);
  g_assert_true (gtk_widget_get_mapped (heading));
  /* The whole of it shows, record ID and all. */
  g_assert_false (pango_layout_is_ellipsized (gtk_label_get_layout (GTK_LABEL (heading))));
  return gtk_label_get_text (GTK_LABEL (heading));
}

static void
append_side (GString *out, GtkTreeModel *model, GtkTreeIter *row, int first)
{
  char *name, *year, *id, *detail;
  gtk_tree_model_get (model, row, first, &name, first + 1, &year, first + 2, &id,
                      first + 3, &detail, -1);
  g_assert_nonnull (name);
  /* A relative has a year and a record ID; a life event or a source has
   * neither. */
  g_assert_true ((year != NULL) == (id != NULL));
  if (id != NULL)
    g_string_append_printf (out, "%s %s %s", id, name, year);
  else
    g_string_append (out, name);
  if (detail != NULL)
    g_string_append_printf (out, " (%s)", detail);
  g_free (name);
  g_free (year);
  g_free (id);
  g_free (detail);
}

/* The comparison on show: "Section: first | second [result], ...; Section:
 * ...", with "!" after a row that is marked as a difference. A side is a
 * relative, "I3 Robin Moss b. 1876 (Father)", a detail of a life, "1850
 * (Birth date)", or a source, "1851 (Census)". */
static char *
comparison_shown (GtkWidget *dialog)
{
  GtkTreeModel *model = gtk_tree_view_get_model (
    GTK_TREE_VIEW (find_named (dialog, "comparison-list")));
  GString *out = g_string_new (NULL);
  GtkTreeIter section, row;

  for (gboolean ok = gtk_tree_model_get_iter_first (model, &section); ok;
       ok = gtk_tree_model_iter_next (model, &section))
    {
      char *title;
      gtk_tree_model_get (model, &section, KA_COMPARISON_FIRST_DETAIL, &title, -1);
      g_string_append_printf (out, "%s%s:", out->len > 0 ? "; " : "", title);
      g_free (title);

      gboolean first = TRUE;
      for (gboolean more = gtk_tree_model_iter_children (model, &row, &section); more;
           more = gtk_tree_model_iter_next (model, &row))
        {
          char *result;
          gboolean different;
          gtk_tree_model_get (model, &row, KA_COMPARISON_RESULT, &result,
                              KA_COMPARISON_DIFFERENT, &different, -1);
          g_string_append (out, first ? " " : ", ");
          append_side (out, model, &row, KA_COMPARISON_FIRST_NAME);
          g_string_append (out, " | ");
          append_side (out, model, &row, KA_COMPARISON_SECOND_NAME);
          g_string_append_printf (out, " [%s]%s", result, different ? "!" : "");
          first = FALSE;
          g_free (result);
        }
    }
  return g_string_free (out, FALSE);
}

static void
assert_comparison (GtkWidget *dialog, const char *first, const char *second,
                   const char *summary, const char *expected)
{
  g_assert_cmpstr (compared_record (dialog, 0), ==, first);
  g_assert_cmpstr (compared_record (dialog, 1), ==, second);
  g_assert_cmpstr (label_text (dialog, "comparison-summary"), ==, summary);

  char *actual = comparison_shown (dialog);
  g_assert_cmpstr (actual, ==, expected);

  /* The line at the top has something to say exactly when a row is marked
   * as a difference, or the two records are each other's sibling. */
  gboolean apart = strstr (actual, "]!") != NULL || strstr (actual, "[= Each other]") != NULL;
  g_assert_true (apart == g_str_has_prefix (label_text (dialog, "comparison-apart"),
                                            "What tells them apart: "));
  g_assert_true (apart || strcmp (label_text (dialog, "comparison-apart"),
                                  "Nothing on record here tells them apart") == 0);
  g_free (actual);
}

/* Every row has its two records side by side and level with each other,
 * under the heading of each, with what is made of them at the end; and the
 * window is tall enough for all of them. */
static void
assert_rows_are_aligned (GtkWidget *dialog)
{
  GtkTreeView *view = GTK_TREE_VIEW (find_named (dialog, "comparison-list"));
  GtkTreeModel *model = gtk_tree_view_get_model (view);
  GtkWidget *scroller = gtk_widget_get_ancestor (GTK_WIDGET (view), GTK_TYPE_SCROLLED_WINDOW);
  GtkAdjustment *scroll = gtk_scrolled_window_get_vadjustment (GTK_SCROLLED_WINDOW (scroller));
  GtkTreeIter section, row;
  guint rows = 0;

  for (int i = 0;
       i < 40 && gtk_adjustment_get_upper (scroll) > gtk_adjustment_get_page_size (scroll); i++)
    settle ();
  g_assert_cmpfloat (gtk_adjustment_get_upper (scroll), <=, gtk_adjustment_get_page_size (scroll));

  for (gboolean ok = gtk_tree_model_get_iter_first (model, &section); ok;
       ok = gtk_tree_model_iter_next (model, &section))
    for (gboolean more = gtk_tree_model_iter_children (model, &row, &section); more;
         more = gtk_tree_model_iter_next (model, &row))
      {
        GtkTreePath *path = gtk_tree_model_get_path (model, &row);
        GdkRectangle first, second, result;
        gtk_tree_view_get_cell_area (view, path, gtk_tree_view_get_column (view, 0), &first);
        gtk_tree_view_get_cell_area (view, path, gtk_tree_view_get_column (view, 1), &second);
        gtk_tree_view_get_cell_area (view, path, gtk_tree_view_get_column (view, 2), &result);
        gtk_tree_path_free (path);

        g_assert_cmpint (first.width, >=, 160);
        g_assert_cmpint (first.width, ==, second.width);
        g_assert_cmpint (first.height, >, 0);
        g_assert_cmpint (first.y, ==, second.y);
        g_assert_cmpint (first.y, ==, result.y);
        g_assert_cmpint (first.height, ==, second.height);
        g_assert_cmpint (first.x + first.width, <=, second.x);
        g_assert_cmpint (second.x + second.width, <=, result.x);
        g_assert_cmpint (result.x + result.width, <=,
                         gtk_widget_get_allocated_width (GTK_WIDGET (view)));
        rows++;
      }
  g_assert_cmpuint (rows, >, 0);
}

#define ADAS_COMPARED \
  "Parents: " DASH " | I3 Robin Moss b. 1876 (Father) [\u2260 Only I5]!, " \
  DASH " | I4 Clara Lane b. 1880 (Mother) [\u2260 Only I5]!; " \
  "Siblings: " DASH " | " DASH " [None for either]; " \
  "Life events: 1850 (Birth date) | 1904 (Birth date) [\u2260 Different]!; " \
  "Sources: " DASH " | " DASH " [None for either]"

static void
test_comparing_the_two_adas (void)
{
  KaWindow *window = open_window (FIXTURE);

  /* The two Adas are lined up, and the line-up offers to compare them. The
   * button is whole, in the row under the cards. */
  click_person (window, "I1");
  press (mark_button (window));
  assert_cards_shown (window, "I1", BOTH_ADAS);
  GtkWidget *button = compare_button (window, "I1");
  GtkWidget *label = gtk_bin_get_child (GTK_BIN (button));
  g_assert_cmpstr (gtk_label_get_text (GTK_LABEL (label)), ==, "Compare Households");
  g_assert_false (pango_layout_is_ellipsized (gtk_label_get_layout (GTK_LABEL (label))));
  g_assert_cmpint (place_in_window (window, button).y, ==,
                   place_in_window (window, find_named (lineup_widget (window, "I1"),
                                                         "lineup-add")).y);
  assert_lineup_is_whole (window, "I1");
  g_assert_null (ka_window_get_comparison (window));
  char *before = saved_lineups (FIXTURE);

  /* Each Ada has a column, in the order of the cards. The younger has
   * parents and the elder has none in the tree: each of them is a row with
   * nothing on the elder's side, marked as a difference. Neither has
   * siblings. Their births share a row, and are not the same. */
  GtkWidget *dialog = open_comparison (window, "I1");
  assert_comparison (dialog, "Ada Moss b. 1850 (I1)", "Ada Moss b. 1904 (I5)",
                     "3 differences", ADAS_COMPARED);
  assert_rows_are_aligned (dialog);
  g_assert_false (gtk_widget_get_mapped (find_named (dialog, "comparison-pick-first")));
  g_assert_false (gtk_widget_get_visible (find_named (dialog, "comparison-note")));

  /* Looking changed nothing: who is shown, the line-up, or what is saved. */
  g_assert_cmpstr (ka_window_get_selected (window)->id, ==, "I1");
  g_assert_cmpint (ka_window_get_selected (window)->standing, ==, KA_STANDING_UNCERTAIN);
  assert_cards_shown (window, "I1", BOTH_ADAS);
  char *after = saved_lineups (FIXTURE);
  g_assert_cmpstr (after, ==, before);
  g_free (after);
  g_free (before);
  close_comparison (window);
  g_assert_cmpstr (focused_widget (window), ==, "lineup-compare");

  /* The comparison is there once a record is chosen too, the same to read:
   * confirming the elder Ada moved nobody. */
  press_on_card (window, "I1", "I1", "candidate-choose");
  g_assert_true (gtk_widget_get_mapped (find_named (lineup_widget (window, "I1"), "lineup-undo")));
  assert_lineup_is_whole (window, "I1");
  dialog = open_comparison (window, "I1");
  assert_comparison (dialog, "Ada Moss b. 1850 (I1)", "Ada Moss b. 1904 (I5)",
                     "3 differences", ADAS_COMPARED);
  g_assert_false (gtk_widget_get_visible (find_named (dialog, "comparison-note")));
  close_comparison (window);

  /* It opens from the younger Ada's page as well, where the line-up is
   * shown, and closes when the page is left. */
  click_person (window, "I5");
  dialog = open_comparison (window, "I1");
  assert_comparison (dialog, "Ada Moss b. 1850 (I1)", "Ada Moss b. 1904 (I5)",
                     "3 differences", ADAS_COMPARED);
  click_person (window, "I3");
  g_assert_null (ka_window_get_comparison (window));

  /* A comparison left open goes with the window. */
  click_person (window, "I1");
  open_comparison (window, "I1");
  close_window (window);
  forget_lineups (FIXTURE);
}

/* Three Adas. The first two have households of their own: fathers of one
 * name born the same year, mothers of one name born two years apart, and a
 * brother or sister each. The third is the first's sister. */
#define THREE_ADAS \
  "0 HEAD\n" \
  "0 @I1@ INDI\n1 NAME Ada /Moss/\n1 SEX F\n1 BIRT\n2 DATE 12 JAN 1850\n2 PLAC Leeds\n" \
  "1 DEAT\n2 DATE 1912\n2 PLAC York\n" \
  "0 @I2@ INDI\n1 NAME Ada /Moss/\n1 SEX F\n1 BIRT\n2 DATE ABT 1850\n2 PLAC Leeds\n" \
  "0 @I3@ INDI\n1 NAME Ada /Moss/\n1 SEX F\n1 BIRT\n2 DATE 1850\n" \
  "0 @I4@ INDI\n1 NAME John /Moss/\n1 BIRT\n2 DATE 1820\n" \
  "0 @I5@ INDI\n1 NAME Mary /Hale/\n1 BIRT\n2 DATE 1824\n" \
  "0 @I6@ INDI\n1 NAME Tom /Moss/\n1 SEX M\n1 BIRT\n2 DATE 1848\n" \
  "0 @I7@ INDI\n1 NAME John /Moss/\n1 BIRT\n2 DATE 1820\n" \
  "0 @I8@ INDI\n1 NAME Mary /Hale/\n1 BIRT\n2 DATE 1826\n" \
  "0 @I9@ INDI\n1 NAME Ruth /Moss/\n1 SEX F\n1 BIRT\n2 DATE 1855\n" \
  "0 @F1@ FAM\n1 HUSB @I4@\n1 WIFE @I5@\n1 CHIL @I1@\n1 CHIL @I3@\n1 CHIL @I6@\n" \
  "0 @F2@ FAM\n1 HUSB @I7@\n1 WIFE @I8@\n1 CHIL @I2@\n1 CHIL @I9@\n" \
  "0 TRLR\n"

#define FIRST_AND_SECOND_ADA \
  "Parents: I4 John Moss b. 1820 (Father) | I7 John Moss b. 1820 (Father) " \
  "[\u2248 Same name], " \
  "I5 Mary Hale b. 1824 (Mother) | " DASH " [\u2260 Only I1]!, " \
  DASH " | I8 Mary Hale b. 1826 (Mother) [\u2260 Only I2]!; " \
  "Siblings: I6 Tom Moss b. 1848 (Brother) | " DASH " [\u2260 Only I1]!, " \
  "I3 Ada Moss b. 1850 (Sister) | " DASH " [\u2260 Only I1]!, " \
  DASH " | I9 Ruth Moss b. 1855 (Sister) [\u2260 Only I2]!; " \
  "Life events: 12 Jan 1850 (Birth date) | about 1850 (Birth date) [\u2248 Same year], " \
  "Leeds (Birthplace) | Leeds (Birthplace) [= Same], " \
  "1912 (Death date) | " DASH " (Death date) [\u2260 Only I1]!, " \
  "York (Place of death) | " DASH " (Place of death) [\u2260 Only I1]!; " \
  "Sources: " DASH " | " DASH " [None for either]"

#define FIRST_AND_THIRD_ADA \
  "Parents: I4 John Moss b. 1820 (Father) | I4 John Moss b. 1820 (Father) " \
  "[= Same record], " \
  "I5 Mary Hale b. 1824 (Mother) | I5 Mary Hale b. 1824 (Mother) [= Same record]; " \
  "Siblings: I6 Tom Moss b. 1848 (Brother) | I6 Tom Moss b. 1848 (Brother) " \
  "[= Same record], " \
  "I3 Ada Moss b. 1850 (Sister) | I1 Ada Moss 1850\u20131912 \u00b7 uncertain (Sister) " \
  "[= Each other]; " \
  "Life events: 12 Jan 1850 (Birth date) | 1850 (Birth date) [\u2248 Same year], " \
  "Leeds (Birthplace) | " DASH " (Birthplace) [\u2260 Only I1]!, " \
  "1912 (Death date) | " DASH " (Death date) [\u2260 Only I1]!, " \
  "York (Place of death) | " DASH " (Place of death) [\u2260 Only I1]!; " \
  "Sources: " DASH " | " DASH " [None for either]"

#define THIRD_AND_FIRST_ADA \
  "Parents: I4 John Moss b. 1820 (Father) | I4 John Moss b. 1820 (Father) " \
  "[= Same record], " \
  "I5 Mary Hale b. 1824 (Mother) | I5 Mary Hale b. 1824 (Mother) [= Same record]; " \
  "Siblings: I6 Tom Moss b. 1848 (Brother) | I6 Tom Moss b. 1848 (Brother) " \
  "[= Same record], " \
  "I1 Ada Moss 1850\u20131912 \u00b7 uncertain (Sister) | I3 Ada Moss b. 1850 (Sister) " \
  "[= Each other]; " \
  "Life events: 1850 (Birth date) | 12 Jan 1850 (Birth date) [\u2248 Same year], " \
  DASH " (Birthplace) | Leeds (Birthplace) [\u2260 Only I1]!, " \
  DASH " (Death date) | 1912 (Death date) [\u2260 Only I1]!, " \
  DASH " (Place of death) | York (Place of death) [\u2260 Only I1]!; " \
  "Sources: " DASH " | " DASH " [None for either]"

static void
pick (GtkWidget *dialog, const char *picker, const char *id)
{
  GtkWidget *combo = find_named (dialog, picker);
  g_assert_nonnull (combo);
  g_assert_true (gtk_widget_get_mapped (combo));
  g_assert_true (gtk_combo_box_set_active_id (GTK_COMBO_BOX (combo), id));
  settle ();
}

static void
assert_picked (GtkWidget *dialog, const char *first, const char *second)
{
  g_assert_cmpstr (gtk_combo_box_get_active_id (
                     GTK_COMBO_BOX (find_named (dialog, "comparison-pick-first"))), ==, first);
  g_assert_cmpstr (gtk_combo_box_get_active_id (
                     GTK_COMBO_BOX (find_named (dialog, "comparison-pick-second"))), ==, second);
}

static void
test_comparing_two_of_three_records (void)
{
  char *path = write_temp (THREE_ADAS);
  KaWindow *window = open_window (path);

  click_person (window, "I1");
  press (mark_button (window));
  assert_cards_shown (window, "I1",
                      "Ada Moss, 1850\u20131912, Record I1 [In the tree now]; "
                      "Ada Moss, b. c. 1850, Record I2 [Possible match]; "
                      "Ada Moss, b. 1850, Record I3 [Possible match]");

  /* The first two cards are compared to begin with. What the two records
   * have in common is one row; the rest is a row each, marked. */
  GtkWidget *dialog = open_comparison (window, "I1");
  assert_comparison (dialog, "Ada Moss 1850\u20131912 (I1)", "Ada Moss b. c. 1850 (I2)",
                     "7 differences \u00b7 2 close matches \u00b7 1 the same",
                     FIRST_AND_SECOND_ADA);
  g_assert_true (gtk_widget_get_mapped (find_named (dialog, "comparison-pick-first")));
  assert_picked (dialog, "I1", "I2");

  /* With three lined up, which two is a choice. The third Ada is the
   * first's sister: one household, and each has the other in it. */
  pick (dialog, "comparison-pick-second", "I3");
  assert_picked (dialog, "I1", "I3");
  assert_comparison (dialog, "Ada Moss 1850\u20131912 (I1)", "Ada Moss b. 1850 (I3)",
                     "3 differences \u00b7 1 close match \u00b7 4 the same",
                     FIRST_AND_THIRD_ADA);

  /* Picking the record that is on the other side swaps the two. */
  pick (dialog, "comparison-pick-first", "I3");
  assert_picked (dialog, "I3", "I1");
  assert_comparison (dialog, "Ada Moss b. 1850 (I3)", "Ada Moss 1850\u20131912 (I1)",
                     "3 differences \u00b7 1 close match \u00b7 4 the same",
                     THIRD_AND_FIRST_ADA);
  pick (dialog, "comparison-pick-second", "I2");
  assert_picked (dialog, "I3", "I2");
  g_assert_cmpstr (compared_record (dialog, 0), ==, "Ada Moss b. 1850 (I3)");
  g_assert_cmpstr (compared_record (dialog, 1), ==, "Ada Moss b. c. 1850 (I2)");
  g_assert_cmpstr (ka_window_get_selected (window)->id, ==, "I1");
  close_comparison (window);

  /* With the third card taken out there are two, and nothing to pick. */
  press_on_card (window, "I1", "I3", "candidate-remove");
  dialog = open_comparison (window, "I1");
  assert_comparison (dialog, "Ada Moss 1850\u20131912 (I1)", "Ada Moss b. c. 1850 (I2)",
                     "7 differences \u00b7 2 close matches \u00b7 1 the same",
                     FIRST_AND_SECOND_ADA);
  g_assert_false (gtk_widget_get_mapped (find_named (dialog, "comparison-pick-first")));
  close_comparison (window);

  /* One record has nothing to be compared with. */
  press_on_card (window, "I1", "I2", "candidate-remove");
  g_assert_false (gtk_widget_is_sensitive (compare_button (window, "I1")));
  g_assert_null (ka_window_get_comparison (window));

  close_window (window);
  forget_lineups (path);
  g_remove (path);
  g_free (path);
}

/* The line at the top of the comparison says this, in full in its tooltip,
 * and is one line above everything else in the window. */
static void
assert_tells_apart (GtkWidget *dialog, const char *expected)
{
  static const char *const below[] = { "comparison-pick-first", "comparison-summary",
                                       "comparison-hint", "comparison-note",
                                       "comparison-list" };
  GtkWidget *label = find_named (dialog, "comparison-apart");
  int x, y, bottom;

  g_assert_nonnull (label);
  g_assert_true (gtk_widget_get_mapped (label));
  g_assert_cmpstr (gtk_label_get_text (GTK_LABEL (label)), ==, expected);
  char *tooltip = gtk_widget_get_tooltip_text (label);
  g_assert_cmpstr (tooltip, ==, expected);
  g_free (tooltip);
  g_assert_cmpint (pango_layout_get_line_count (gtk_label_get_layout (GTK_LABEL (label))), ==, 1);

  g_assert_true (gtk_widget_translate_coordinates (label, dialog, 0, 0, &x, &bottom));
  bottom += gtk_widget_get_allocated_height (label);
  g_assert_cmpint (x + gtk_widget_get_allocated_width (label), <=,
                   gtk_widget_get_allocated_width (dialog));
  for (gsize i = 0; i < G_N_ELEMENTS (below); i++)
    {
      GtkWidget *widget = find_named (dialog, below[i]);
      g_assert_nonnull (widget);
      if (!gtk_widget_get_mapped (widget))
        continue;
      g_assert_true (gtk_widget_translate_coordinates (widget, dialog, 0, 0, &x, &y));
      g_assert_cmpint (y, >=, bottom);
    }
}

static gboolean
tells_apart_in_full (GtkWidget *dialog)
{
  GtkWidget *label = find_named (dialog, "comparison-apart");
  return !pango_layout_is_ellipsized (gtk_label_get_layout (GTK_LABEL (label)));
}

/* Two Adas who differ in everything that is compared. */
#define UNLIKE_ADAS \
  "0 HEAD\n" \
  "0 @I1@ INDI\n1 NAME Ada /Moss/\n1 SEX F\n1 BIRT\n2 DATE 1850\n2 PLAC Leeds\n" \
  "1 DEAT\n2 DATE 1912\n2 PLAC York\n" \
  "0 @I2@ INDI\n1 NAME Ada /Moss/\n1 SEX F\n1 BIRT\n2 DATE 1854\n2 PLAC Hull\n" \
  "1 DEAT\n2 DATE 1920\n2 PLAC Hull\n" \
  "0 @I3@ INDI\n1 NAME John /Moss/\n1 SEX M\n1 BIRT\n2 DATE 1820\n" \
  "0 @I4@ INDI\n1 NAME Mary /Hale/\n1 SEX F\n1 BIRT\n2 DATE 1824\n" \
  "0 @I5@ INDI\n1 NAME Jane /Roe/\n1 SEX F\n1 BIRT\n2 DATE 1826\n" \
  "0 @I6@ INDI\n1 NAME Tom /Moss/\n1 SEX M\n1 BIRT\n2 DATE 1848\n" \
  "0 @I7@ INDI\n1 NAME Ruth /Moss/\n1 SEX F\n1 BIRT\n2 DATE 1856\n" \
  "0 @F1@ FAM\n1 HUSB @I3@\n1 WIFE @I4@\n1 CHIL @I1@\n1 CHIL @I6@\n" \
  "0 @I8@ INDI\n1 NAME Sam /Moss/\n1 SEX M\n1 BIRT\n2 DATE 1822\n" \
  "0 @F2@ FAM\n1 HUSB @I8@\n1 WIFE @I5@\n1 CHIL @I2@\n1 CHIL @I7@\n" \
  "0 TRLR\n"

static void
test_comparison_says_what_tells_the_two_apart (void)
{
  /* The two Adas of the example: born 54 years apart, and only the younger
   * has parents in the tree. */
  KaWindow *window = open_window (FIXTURE);
  click_person (window, "I1");
  press (mark_button (window));
  GtkWidget *dialog = open_comparison (window, "I1");
  assert_tells_apart (dialog, "What tells them apart: born 54 years apart (1850 and 1904); "
                              "only I5 has parents on record");
  g_assert_true (tells_apart_in_full (dialog));
  int width = gtk_widget_get_allocated_width (dialog);
  int height = gtk_widget_get_allocated_height (find_named (dialog, "comparison-apart"));
  assert_rows_are_aligned (dialog);
  close_comparison (window);

  /* A source says nothing of the other Ada, so it is not in the line. */
  GtkWidget *popover = open_sources (card_sources_button (window, "I1", "I1"));
  attach_source (popover, "1851", "Census: Ada Moss, daughter, aged 1");
  close_sources (popover);
  dialog = open_comparison (window, "I1");
  assert_tells_apart (dialog, "What tells them apart: born 54 years apart (1850 and 1904); "
                              "only I5 has parents on record");
  close_comparison (window);
  close_window (window);
  forget_lineups (FIXTURE);
  forget_sources (FIXTURE);

  /* The line is about the two records picked, and follows the pickers,
   * which are under it. */
  char *path = write_temp (THREE_ADAS);
  window = open_window (path);
  click_person (window, "I1");
  press (mark_button (window));
  dialog = open_comparison (window, "I1");
  g_assert_true (gtk_widget_get_mapped (find_named (dialog, "comparison-pick-first")));
  assert_tells_apart (dialog, "What tells them apart: different mothers; different siblings; "
                              "only I1 has a death on record");
  pick (dialog, "comparison-pick-second", "I3");
  assert_tells_apart (dialog, "What tells them apart: each is the other\u2019s sister; "
                              "only I1 has a birthplace and a death on record");
  pick (dialog, "comparison-pick-first", "I3");
  assert_tells_apart (dialog, "What tells them apart: each is the other\u2019s sister; "
                              "only I1 has a birthplace and a death on record");
  pick (dialog, "comparison-pick-second", "I2");
  assert_tells_apart (dialog, "What tells them apart: different mothers; different siblings; "
                              "only I2 has a birthplace on record");
  close_comparison (window);
  close_window (window);
  forget_lineups (path);
  g_remove (path);
  g_free (path);

  /* With more to say than the line has room for, it is cut short where it
   * is, with all of it in the tooltip: the window is no wider and the line
   * no taller. */
  path = write_temp (UNLIKE_ADAS);
  window = open_window (path);
  click_person (window, "I1");
  press (mark_button (window));
  dialog = open_comparison (window, "I1");
  assert_tells_apart (dialog,
                      "What tells them apart: born 4 years apart (1850 and 1854); "
                      "different parents; different siblings; born in different places; "
                      "died 8 years apart (1912 and 1920); died in different places");
  g_assert_false (tells_apart_in_full (dialog));
  g_assert_cmpint (gtk_widget_get_allocated_width (dialog), ==, width);
  g_assert_cmpint (gtk_widget_get_allocated_height (find_named (dialog, "comparison-apart")), ==,
                   height);
  close_comparison (window);
  close_window (window);
  forget_lineups (path);
  g_remove (path);
  g_free (path);
}

static void
test_comparison_is_of_each_records_own_household (void)
{
  char *path = write_temp (TWO_MARYS);
  KaWindow *window = open_window (path);
  const char *compared =
    "Parents: " DASH " | I5 Abel Pike b. 1870 (Father) [\u2260 Only I4]!; "
    "Siblings: " DASH " | " DASH " [None for either]; "
    "Life events: 1902 (Birth date) | 1899 (Birth date) [\u2260 Different]!; "
    "Sources: " DASH " | " DASH " [None for either]";

  click_person (window, "I2");
  press (mark_button (window));
  GtkWidget *dialog = open_comparison (window, "I2");
  assert_comparison (dialog, "Mary Pike b. 1902 (I2)", "Mary Pike b. 1899 (I4)",
                     "2 differences", compared);
  assert_tells_apart (dialog, "What tells them apart: born 3 years apart (1902 and 1899); "
                              "only I4 has a parent on record");
  g_assert_false (gtk_widget_get_visible (find_named (dialog, "comparison-note")));
  close_comparison (window);

  /* The second Mary takes the first's place. Each is still compared with
   * the household she had, and the comparison says so. */
  press_on_card (window, "I2", "I4", "candidate-choose");
  g_assert_cmpstr (ka_window_get_selected (window)->id, ==, "I4");
  char *before = saved_lineups (path);
  dialog = open_comparison (window, "I2");
  assert_comparison (dialog, "Mary Pike b. 1902 (I2)", "Mary Pike b. 1899 (I4)",
                     "2 differences", compared);
  g_assert_cmpstr (label_text (dialog, "comparison-note"), ==,
                   "Each record\u2019s own parents and siblings, as they were before a "
                   "record was chosen for this place.");
  /* What tells them apart is as it was too: the father is still only the
   * second Mary's, though he is the first's in the tree for now. */
  assert_tells_apart (dialog, "What tells them apart: born 3 years apart (1902 and 1899); "
                              "only I4 has a parent on record");

  /* The choice is as it was, in the tree and on disk. */
  g_assert_cmpstr (ka_window_get_selected (window)->id, ==, "I4");
  assert_relatives_shown (window,
                          "Parents: I5 Abel Pike b. 1870 (Father); "
                          "Partners: I1 Tom Hale b. 1900 (Husband); "
                          "Children: I3 Jo Hale b. 1925 (Child)");
  char *after = saved_lineups (path);
  g_assert_cmpstr (after, ==, before);
  g_free (after);
  g_free (before);

  /* A comparison is of the line-up as it was: it goes when that changes. */
  press_in_lineup (window, "I2", "lineup-undo");
  g_assert_null (ka_window_get_comparison (window));
  g_assert_cmpstr (ka_window_get_selected (window)->id, ==, "I2");

  close_window (window);
  forget_lineups (path);
  g_remove (path);
  g_free (path);
}

/* What pointing at each source in the comparison says, top to bottom. */
static char *
source_tooltips (GtkWidget *dialog)
{
  GtkTreeView *view = GTK_TREE_VIEW (find_named (dialog, "comparison-list"));
  GtkTreeModel *model = gtk_tree_view_get_model (view);
  GString *out = g_string_new (NULL);
  GtkTreeIter section, row;

  for (gboolean ok = gtk_tree_model_get_iter_first (model, &section); ok;
       ok = gtk_tree_model_iter_next (model, &section))
    for (gboolean more = gtk_tree_model_iter_children (model, &row, &section); more;
         more = gtk_tree_model_iter_next (model, &row))
      {
        char *tooltip;
        gtk_tree_model_get (model, &row, KA_COMPARISON_TOOLTIP, &tooltip, -1);
        if (tooltip != NULL)
          g_string_append_printf (out, "%s%s", out->len > 0 ? " / " : "", tooltip);
        g_free (tooltip);
      }
  return g_string_free (out, FALSE);
}

static void
assert_source_tooltips (GtkWidget *dialog, const char *expected)
{
  char *actual = source_tooltips (dialog);
  g_assert_cmpstr (actual, ==, expected);
  g_free (actual);
}

#define ADAS_HOUSEHOLDS \
  "Parents: " DASH " | I3 Robin Moss b. 1876 (Father) [\u2260 Only I5]!, " \
  DASH " | I4 Clara Lane b. 1880 (Mother) [\u2260 Only I5]!; " \
  "Siblings: " DASH " | " DASH " [None for either]; " \
  "Life events: 1850 (Birth date) | 1904 (Birth date) [\u2260 Different]!; "

static void
test_sources_sit_under_their_own_record (void)
{
  KaWindow *window = open_window (FIXTURE);

  /* The 1851 census is attached to the elder Ada and the 1911 census to
   * the younger, each from her own card. */
  click_person (window, "I1");
  press (mark_button (window));
  GtkWidget *popover = open_sources (card_sources_button (window, "I1", "I1"));
  attach_source (popover, "1851", "Census: Ada Moss, daughter, aged 1");
  close_sources (popover);
  popover = open_sources (card_sources_button (window, "I1", "I5"));
  attach_source (popover, "1911", "Census: Ada, 7 & family");
  close_sources (popover);
  assert_card_counts (window, "I1", "I1: 1 source; I5: 1 source");
  char *before = saved_sources (FIXTURE);

  /* In the comparison each census is under the Ada it is attached to, in a
   * row of its own with the other Ada's side left blank. Neither is a
   * difference between them: the count is as it was without sources. */
  GtkWidget *dialog = open_comparison (window, "I1");
  assert_comparison (dialog, "Ada Moss b. 1850 (I1)", "Ada Moss b. 1904 (I5)",
                     "3 differences",
                     ADAS_HOUSEHOLDS
                     "Sources: 1851 (Census: Ada Moss, daughter, aged 1) | " BLANK
                     " [Attached to I1], "
                     BLANK " | 1911 (Census: Ada, 7 & family) [Attached to I5]");
  assert_rows_are_aligned (dialog);
  assert_source_tooltips (dialog,
                          "1851 \u00b7 Census: Ada Moss, daughter, aged 1\n"
                          "Attached to Ada Moss b. 1850 (I1) / "
                          "1911 \u00b7 Census: Ada, 7 &amp; family\n"
                          "Attached to Ada Moss b. 1904 (I5)");
  close_comparison (window);

  /* The same words attached to both are still two sources, a row each. */
  popover = open_sources (card_sources_button (window, "I1", "I5"));
  attach_source (popover, "1851", "Census: Ada Moss, daughter, aged 1");
  close_sources (popover);
  dialog = open_comparison (window, "I1");
  assert_comparison (dialog, "Ada Moss b. 1850 (I1)", "Ada Moss b. 1904 (I5)",
                     "3 differences",
                     ADAS_HOUSEHOLDS
                     "Sources: 1851 (Census: Ada Moss, daughter, aged 1) | " BLANK
                     " [Attached to I1], "
                     BLANK " | 1851 (Census: Ada Moss, daughter, aged 1) [Attached to I5], "
                     BLANK " | 1911 (Census: Ada, 7 & family) [Attached to I5]");
  close_comparison (window);
  popover = open_sources (card_sources_button (window, "I1", "I5"));
  remove_source (popover, "1851", "Census: Ada Moss, daughter, aged 1");
  close_sources (popover);

  /* A source added to the line-up itself is attached to neither Ada yet,
   * so it is under neither. */
  popover = open_sources (lineup_sources_button (window, "I1"));
  attach_source (popover, "1861", "Census: Ada, 11");
  close_sources (popover);
  dialog = open_comparison (window, "I1");
  assert_comparison (dialog, "Ada Moss b. 1850 (I1)", "Ada Moss b. 1904 (I5)",
                     "3 differences",
                     ADAS_HOUSEHOLDS
                     "Sources: 1851 (Census: Ada Moss, daughter, aged 1) | " BLANK
                     " [Attached to I1], "
                     BLANK " | 1911 (Census: Ada, 7 & family) [Attached to I5]");
  close_comparison (window);

  /* Once the elder Ada is chosen it is hers, and under her. */
  press_on_card (window, "I1", "I1", "candidate-choose");
  dialog = open_comparison (window, "I1");
  assert_comparison (dialog, "Ada Moss b. 1850 (I1)", "Ada Moss b. 1904 (I5)",
                     "3 differences",
                     ADAS_HOUSEHOLDS
                     "Sources: 1851 (Census: Ada Moss, daughter, aged 1) | " BLANK
                     " [Attached to I1], "
                     "1861 (Census: Ada, 11) | " BLANK " [Attached to I1], "
                     BLANK " | 1911 (Census: Ada, 7 & family) [Attached to I5]");
  assert_rows_are_aligned (dialog);
  assert_source_tooltips (dialog,
                          "1851 \u00b7 Census: Ada Moss, daughter, aged 1\n"
                          "Attached to Ada Moss b. 1850 (I1) / "
                          "1861 \u00b7 Census: Ada, 11\n"
                          "Attached to Ada Moss b. 1850 (I1) \u00b7 from the line-up / "
                          "1911 \u00b7 Census: Ada, 7 &amp; family\n"
                          "Attached to Ada Moss b. 1904 (I5)");
  close_comparison (window);

  /* Listing the sources moved none of them. */
  char *after = saved_sources (FIXTURE);
  g_assert_cmpstr (after, ==, before);
  assert_card_counts (window, "I1", "I1: 2 sources");
  g_free (after);
  g_free (before);

  close_window (window);
  forget_lineups (FIXTURE);
  forget_sources (FIXTURE);
}

static GtkTreeView *
comparison_list (GtkWidget *dialog)
{
  GtkWidget *list = find_named (dialog, "comparison-list");
  g_assert_nonnull (list);
  g_assert_true (gtk_widget_get_mapped (list));
  return GTK_TREE_VIEW (list);
}

/* Presses and releases the mouse on one cell of the comparison: a row of a
 * section, in the first record's column (0), the second's (1) or the one at
 * the end (2). */
static void
click_in_comparison (GtkWidget *dialog, int section, int row, int column)
{
  GtkTreeView *view = comparison_list (dialog);
  GtkTreePath *path = gtk_tree_path_new_from_indices (section, row, -1);
  GdkRectangle area;

  gtk_tree_view_get_cell_area (view, path, gtk_tree_view_get_column (view, column), &area);
  gtk_tree_path_free (path);
  g_assert_cmpint (area.height, >, 0);

  GdkWindow *rows = gtk_tree_view_get_bin_window (view);
  int x = area.x + area.width / 2, y = area.y + area.height / 2;
  g_assert_true (gdk_test_simulate_button (rows, x, y, 1, 0, GDK_BUTTON_PRESS));
  settle ();
  g_assert_true (gdk_test_simulate_button (rows, x, y, 1, 0, GDK_BUTTON_RELEASE));
  settle ();
}

/* What Enter does with the keyboard on one cell of the comparison. */
static void
press_enter_in_comparison (GtkWidget *dialog, int section, int row, int column)
{
  GtkTreeView *view = comparison_list (dialog);
  GtkTreePath *path = gtk_tree_path_new_from_indices (section, row, -1);

  gtk_tree_view_row_activated (view, path, gtk_tree_view_get_column (view, column));
  gtk_tree_path_free (path);
  settle ();
}

/* The comparison went away as the relative was opened. */
static void
assert_followed_to (KaWindow *window, const char *id)
{
  for (int i = 0; i < 40 && ka_window_get_comparison (window) != NULL; i++)
    settle ();
  g_assert_null (ka_window_get_comparison (window));
  g_assert_cmpstr (ka_window_get_selected (window)->id, ==, id);
  g_assert_cmpstr (listed_selection (window), ==, id);
}

static void
test_following_a_relative_from_the_comparison (void)
{
  char *path = write_temp (THREE_ADAS);
  KaWindow *window = open_window (path);
  set_double_click_time (0);

  click_person (window, "I1");
  press (mark_button (window));
  char *before = saved_lineups (path);
  GtkWidget *dialog = open_comparison (window, "I1");
  g_assert_true (gtk_widget_get_mapped (find_named (dialog, "comparison-hint")));
  assert_picked (dialog, "I1", "I2");

  /* Only a parent or a sibling can be followed. A click on a dash, on what
   * the comparison makes of a row, or on a detail of a life leaves
   * everything where it is, and so does Enter. */
  click_in_comparison (dialog, 0, 1, 1);
  click_in_comparison (dialog, 0, 1, 2);
  click_in_comparison (dialog, 2, 0, 0);
  press_enter_in_comparison (dialog, 2, 0, 1);
  press_enter_in_comparison (dialog, 1, 0, 1);
  press_enter_in_comparison (dialog, 1, 0, 2);
  g_assert_true (ka_window_get_comparison (window) == dialog);
  g_assert_cmpstr (ka_window_get_selected (window)->id, ==, "I1");

  /* A click on the second Ada's sister opens her in the tree: her own
   * page, with her own relatives. The comparison is put away for it, and
   * nothing about the line-up has changed. */
  click_in_comparison (dialog, 1, 2, 1);
  assert_followed_to (window, "I9");
  assert_relatives_shown (window,
                          "Parents: I7 John Moss b. 1820 (Father), "
                          "I8 Mary Hale b. 1826 (Mother); "
                          "Siblings: I2 Ada Moss b. c. 1850 (Sister)");
  assert_chart_shown (window, "I9 I7 I8");
  g_assert_null (lineup_widget (window, "I1"));
  char *after = saved_lineups (path);
  g_assert_cmpstr (after, ==, before);
  g_free (after);
  g_free (before);

  /* Back on the first Ada, the comparison is where it was. The first and
   * third Adas share a father, one record in both columns: Enter on him in
   * either opens him. */
  click_person (window, "I1");
  dialog = open_comparison (window, "I1");
  assert_picked (dialog, "I1", "I2");
  pick (dialog, "comparison-pick-second", "I3");
  press_enter_in_comparison (dialog, 0, 0, 1);
  assert_followed_to (window, "I4");

  /* The comparison comes back on the two records it was left on, not on
   * the first two cards. */
  click_person (window, "I1");
  dialog = open_comparison (window, "I1");
  assert_picked (dialog, "I1", "I3");
  assert_comparison (dialog, "Ada Moss 1850\u20131912 (I1)", "Ada Moss b. 1850 (I3)",
                     "3 differences \u00b7 1 close match \u00b7 4 the same",
                     FIRST_AND_THIRD_ADA);

  /* Each of the two is the other's sister. The first Ada, in the third's
   * column, is the person already on show: the comparison goes away to
   * show her. The third, in the first's column, is opened. */
  click_in_comparison (dialog, 1, 1, 1);
  assert_followed_to (window, "I1");
  g_assert_cmpint (ka_window_get_selected (window)->standing, ==, KA_STANDING_UNCERTAIN);
  dialog = open_comparison (window, "I1");
  click_in_comparison (dialog, 1, 1, 0);
  assert_followed_to (window, "I3");

  /* Her page has the line-up too, and the comparison from there is of the
   * same two. */
  dialog = open_comparison (window, "I1");
  assert_picked (dialog, "I1", "I3");
  close_comparison (window);

  /* A new line-up starts with its first two cards again. */
  press_in_lineup (window, "I1", "lineup-discard");
  click_person (window, "I1");
  press (mark_button (window));
  dialog = open_comparison (window, "I1");
  assert_picked (dialog, "I1", "I2");
  close_comparison (window);

  set_double_click_time (400);
  close_window (window);
  forget_lineups (path);
  g_remove (path);
  g_free (path);
}

int
main (int argc, char **argv)
{
  /* Keep the remembered session of these tests away from the user's own. */
  char *state = g_dir_make_tmp ("kinship-atlas-test-XXXXXX", NULL);
  g_assert_nonnull (state);
  g_setenv ("XDG_STATE_HOME", state, TRUE);
  /* And their line-ups and sources, which are kept with the user's data. */
  char *data = g_build_filename (state, "data", NULL);
  g_setenv ("XDG_DATA_HOME", data, TRUE);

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

  g_test_add_func ("/lineup/mark-uncertain", test_mark_uncertain_lines_up_both_adas);
  g_test_add_func ("/lineup/cannot-be-her", test_younger_ada_cannot_be_the_elder);
  g_test_add_func ("/lineup/relatives-from-a-card",
                   test_relatives_from_a_card_leave_the_choice_alone);
  g_test_add_func ("/lineup/ruled-out-fold", test_ruled_out_cards_fold_into_one_line);
  g_test_add_func ("/lineup/choose", test_chosen_record_takes_the_placeholders_place);
  g_test_add_func ("/lineup/undo-and-discard", test_undo_and_discard);
  g_test_add_func ("/lineup/relaunch", test_choice_is_still_there_after_relaunch);
  g_test_add_func ("/lineup/renumbered-file", test_choice_survives_a_renumbered_file);
  g_test_add_func ("/lineup/add-and-remove", test_adding_and_removing_records);
  g_test_add_func ("/lineup/cannot-be-saved", test_choice_that_cannot_be_saved);

  g_test_add_func ("/source/counts-on-the-cards", test_source_counts_on_the_cards);
  g_test_add_func ("/source/year-and-note", test_source_needs_a_year_and_a_note);
  g_test_add_func ("/source/long-notes-and-lists", test_long_notes_and_long_lists_of_sources);
  g_test_add_func ("/source/remove-and-undo", test_removing_a_source_and_putting_it_back);
  g_test_add_func ("/source/relaunch", test_sources_are_still_there_after_relaunch);
  g_test_add_func ("/source/cannot-be-saved", test_source_that_cannot_be_saved);
  g_test_add_func ("/source/lineup-marks-both-cards", test_lineup_source_marks_both_cards);
  g_test_add_func ("/source/lineup-loose-births", test_lineup_source_against_loose_births);
  g_test_add_func ("/source/lineup-follow-accepted",
                   test_lineup_sources_follow_the_accepted_record);

  g_test_add_func ("/compare/two-adas", test_comparing_the_two_adas);
  g_test_add_func ("/compare/two-of-three", test_comparing_two_of_three_records);
  g_test_add_func ("/compare/tells-apart", test_comparison_says_what_tells_the_two_apart);
  g_test_add_func ("/compare/own-households",
                   test_comparison_is_of_each_records_own_household);
  g_test_add_func ("/compare/sources-stay-apart", test_sources_sit_under_their_own_record);
  g_test_add_func ("/compare/follow-a-relative",
                   test_following_a_relative_from_the_comparison);

  int status = g_test_run ();
  g_object_unref (application);

  forget_session ();
  forget_lineups (FIXTURE);
  forget_sources (FIXTURE);
  char *folder = g_build_filename (state, "kinship-atlas", NULL);
  char *data_folder = g_build_filename (data, "kinship-atlas", NULL);
  char *lineups_folder = g_build_filename (data_folder, "lineups", NULL);
  char *sources_folder = g_build_filename (data_folder, "sources", NULL);
  g_rmdir (lineups_folder);
  g_rmdir (sources_folder);
  g_rmdir (data_folder);
  g_rmdir (data);
  g_rmdir (folder);
  g_rmdir (state);
  g_free (sources_folder);
  g_free (lineups_folder);
  g_free (data_folder);
  g_free (data);
  g_free (folder);
  g_free (state);
  return status;
}
