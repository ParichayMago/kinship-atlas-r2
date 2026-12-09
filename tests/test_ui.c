/* Drives the real window without a person at the controls: opens trees,
 * selects people through the list, and reads back what the window shows. */

#include <glib/gstdio.h>
#include <gtk/gtk.h>
#include <string.h>

#include "lineup.h"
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

/* Opens a tree as if nobody in it had ever been marked as uncertain. */
static void
forget_lineups (const char *path)
{
  char *file = ka_lineups_file (path);
  g_remove (file);
  g_free (file);
}

static KaWindow *
open_window (const char *path)
{
  forget_session ();
  if (path != NULL)
    forget_lineups (path);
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

int
main (int argc, char **argv)
{
  /* Keep the remembered session of these tests away from the user's own. */
  char *state = g_dir_make_tmp ("kinship-atlas-test-XXXXXX", NULL);
  g_assert_nonnull (state);
  g_setenv ("XDG_STATE_HOME", state, TRUE);
  /* And their line-ups, which are kept with the user's data. */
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

  int status = g_test_run ();
  g_object_unref (application);

  forget_session ();
  forget_lineups (FIXTURE);
  char *folder = g_build_filename (state, "kinship-atlas", NULL);
  char *data_folder = g_build_filename (data, "kinship-atlas", NULL);
  char *lineups_folder = g_build_filename (data_folder, "lineups", NULL);
  g_rmdir (lineups_folder);
  g_rmdir (data_folder);
  g_rmdir (data);
  g_rmdir (folder);
  g_rmdir (state);
  g_free (lineups_folder);
  g_free (data_folder);
  g_free (data);
  g_free (folder);
  g_free (state);
  return status;
}
