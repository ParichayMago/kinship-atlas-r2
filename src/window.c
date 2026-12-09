#include "window.h"

#include <string.h>

#include "kinship.h"
#include "personcell.h"
#include "session.h"

#define APP_NAME "Kinship Atlas"
#define MAX_NAMESAKE_LINKS 6

struct _KaWindow {
  GtkWidget *window;
  GtkWidget *title_label;
  GtkWidget *subtitle_label;
  GtkWidget *notice_bar;
  GtkWidget *notice_label;
  char *notice;
  GtkWidget *root_stack;

  GtkWidget *search;
  GtkWidget *people_view;
  GtkListStore *people_store;
  GtkTreeModel *people_filter;
  GtkWidget *people_count;
  GHashTable *rows;           /* KaPerson* -> row number in people_store */
  char **terms;               /* case-folded search words, or NULL */
  gboolean syncing;
  gboolean scroll_pending;

  GtkWidget *detail_stack;
  GtkWidget *summary_label;
  GtkWidget *name_label;
  GtkWidget *facts_label;
  GtkWidget *namesake_label;
  GtkWidget *chart_scroller;
  KaChart *chart;
  gboolean centre_x;
  gboolean centre_y;

  GtkWidget *relatives_stack;
  GtkWidget *relatives_view;
  GtkTreeStore *relatives_store;
  GtkWidget *relatives_count;

  GtkFileChooserNative *chooser;
  KaTree *tree;
  char *path;
  KaPerson *selected;
  KaPerson *navigate_to;
  guint navigate_id;
  KaPerson *pressed_relative;
  guint hover_id;
  guint save_id;
};

static void apply_filter (KaWindow *self);
static gboolean hover_idle (gpointer user_data);

/* ---- small helpers ----------------------------------------------------- */

static char *
count_text (guint count, const char *one, const char *many)
{
  return g_strdup_printf ("%u %s", count, count == 1 ? one : many);
}

static char *
fold (const char *text)
{
  char *normal = g_utf8_normalize (text, -1, G_NORMALIZE_ALL);
  char *folded = g_utf8_casefold (normal != NULL ? normal : text, -1);
  g_free (normal);
  return folded;
}

/* What goes beside a name to tell the record from others with that name:
 * the birth year, with the death year when that is recorded too. */
static char *
year_text (const KaPerson *person)
{
  char *lifespan = ka_person_lifespan (person);
  return lifespan != NULL ? lifespan : g_strdup ("no dates");
}

static void
set_notice (KaWindow *self, GtkMessageType type, const char *text)
{
  g_free (self->notice);
  self->notice = g_strdup (text);

  if (text == NULL)
    {
      gtk_widget_hide (self->notice_bar);
      return;
    }
  gtk_info_bar_set_message_type (GTK_INFO_BAR (self->notice_bar), type);
  gtk_label_set_text (GTK_LABEL (self->notice_label), text);
  gtk_widget_show (self->notice_bar);
}

static void
on_notice_response (GtkInfoBar *bar, int response, gpointer user_data)
{
  (void) bar;
  (void) response;
  set_notice (user_data, GTK_MESSAGE_INFO, NULL);
}

/* ---- remembering the session ------------------------------------------- */

static void
save_session_now (KaWindow *self)
{
  if (self->save_id != 0)
    g_source_remove (self->save_id);
  self->save_id = 0;
  if (self->path != NULL)
    ka_session_save (self->path, self->selected);
}

static gboolean
save_session_timeout (gpointer user_data)
{
  KaWindow *self = user_data;
  self->save_id = 0;
  save_session_now (self);
  return G_SOURCE_REMOVE;
}

/* Remembers the open tree and selected person for the next launch. This is
 * written shortly after every change rather than on exit, so that it also
 * survives the viewer being killed or the computer being switched off. The
 * short wait keeps arrowing down the list from writing a file per row. */
static void
save_session_soon (KaWindow *self)
{
  if (self->save_id == 0)
    self->save_id = g_timeout_add (300, save_session_timeout, self);
}

/* ---- the selected person ----------------------------------------------- */

static char *
event_text (const char *verb, const char *date, const char *place)
{
  char *when = ka_date_long (date);
  char *text = NULL;

  if (when != NULL && place != NULL)
    text = g_strdup_printf ("%s %s in %s", verb, when, place);
  else if (when != NULL)
    text = g_strdup_printf ("%s %s", verb, when);
  else if (place != NULL)
    text = g_strdup_printf ("%s in %s", verb, place);
  g_free (when);
  return text;
}

static char *
facts_text (const KaPerson *person)
{
  GString *text = g_string_new (NULL);
  char *born = event_text ("Born", person->birth_date, person->birth_place);
  char *died = event_text ("Died", person->death_date, person->death_place);

  g_string_append (text, born != NULL ? born : "Birth not recorded");
  if (died != NULL)
    g_string_append_printf (text, "  \u00b7  %s", died);
  g_string_append_printf (text, "  \u00b7  Record %s", person->id);

  g_free (born);
  g_free (died);
  return g_string_free (text, FALSE);
}

/* Says outright that other records carry the same name, so that two people
 * called Ada Moss are never read as one. */
static char *
namesake_markup (KaTree *tree, KaPerson *person)
{
  GPtrArray *others = ka_tree_namesakes (tree, person);
  if (others->len == 0)
    {
      g_ptr_array_unref (others);
      return NULL;
    }

  GString *markup = g_string_new (NULL);
  if (others->len == 1)
    g_string_append (markup, "Another record has this name: ");
  else
    g_string_append_printf (markup, "%u other records have this name: ", others->len);

  for (guint i = 0; i < others->len && i < MAX_NAMESAKE_LINKS; i++)
    {
      KaPerson *other = g_ptr_array_index (others, i);
      char *lifespan = ka_person_lifespan (other);
      char *link = g_markup_printf_escaped ("<a href=\"%s\">%s, %s</a> (%s)", other->id,
                                            other->name,
                                            lifespan != NULL ? lifespan : "no dates recorded",
                                            other->id);
      if (i > 0)
        g_string_append (markup, ", ");
      g_string_append (markup, link);
      g_free (link);
      g_free (lifespan);
    }
  if (others->len > MAX_NAMESAKE_LINKS)
    g_string_append_printf (markup, " and %u more", others->len - MAX_NAMESAKE_LINKS);

  g_ptr_array_unref (others);
  return g_string_free (markup, FALSE);
}

static void
fill_relatives (KaWindow *self, KaPerson *person)
{
  GtkTreeView *view = GTK_TREE_VIEW (self->relatives_view);
  GtkTreeStore *store = self->relatives_store;
  GPtrArray *relatives = person != NULL ? ka_relatives (person) : g_ptr_array_new ();

  gtk_tree_view_set_model (view, NULL);
  gtk_tree_store_clear (store);

  for (guint start = 0; start < relatives->len;)
    {
      KaGroup group = ((KaRelative *) g_ptr_array_index (relatives, start))->group;
      guint end = start;
      while (end < relatives->len &&
             ((KaRelative *) g_ptr_array_index (relatives, end))->group == group)
        end++;

      GtkTreeIter heading;
      gtk_tree_store_insert_with_values (store, &heading, NULL, -1,
                                         KA_RELATIVES_PERSON, NULL,
                                         KA_RELATIVES_LABEL, ka_group_title (group),
                                         -1);

      /* Fill the group from its last row backwards, each row going in at the
       * top. Adding a row anywhere else makes the store count its way along
       * the group, which takes seconds for thousands of cousins. */
      for (guint i = end; i > start; i--)
        {
          KaRelative *relative = g_ptr_array_index (relatives, i - 1);
          char *year = year_text (relative->person);
          gtk_tree_store_insert_with_values (store, NULL, &heading, 0,
                                             KA_RELATIVES_PERSON, relative->person,
                                             KA_RELATIVES_NAME, relative->person->name,
                                             KA_RELATIVES_YEAR, year,
                                             KA_RELATIVES_ID, relative->person->id,
                                             KA_RELATIVES_LABEL, relative->label,
                                             -1);
          g_free (year);
        }
      start = end;
    }

  gtk_tree_view_set_model (view, GTK_TREE_MODEL (store));
  gtk_tree_view_expand_all (view);

  /* A press on the old list must not pair with a release on the new one. The
   * rows are laid out before anything of lower priority runs. */
  self->pressed_relative = NULL;
  if (self->hover_id == 0)
    self->hover_id = g_idle_add_full (G_PRIORITY_LOW, hover_idle, self, NULL);

  char *count = count_text (relatives->len, "person", "people");
  gtk_label_set_text (GTK_LABEL (self->relatives_count), person != NULL ? count : "");
  gtk_stack_set_visible_child_name (GTK_STACK (self->relatives_stack),
                                    relatives->len > 0 ? "list" : "empty");
  g_free (count);
  g_ptr_array_unref (relatives);
}

static void
centre_chart_axis (KaWindow *self, GtkAdjustment *adjustment, gboolean horizontal)
{
  double x, y;
  if (!ka_chart_get_focus_point (self->chart, &x, &y))
    return;

  double page = gtk_adjustment_get_page_size (adjustment);
  double upper = gtk_adjustment_get_upper (adjustment);
  double value = (horizontal ? x : y) - page / 2;
  gtk_adjustment_set_value (adjustment, CLAMP (value, 0.0, MAX (0.0, upper - page)));
}

static void
on_chart_adjustment_changed (GtkAdjustment *adjustment, gpointer user_data)
{
  KaWindow *self = user_data;
  GtkScrolledWindow *scroller = GTK_SCROLLED_WINDOW (self->chart_scroller);
  gboolean horizontal = adjustment == gtk_scrolled_window_get_hadjustment (scroller);
  gboolean *pending = horizontal ? &self->centre_x : &self->centre_y;

  if (!*pending)
    return;
  *pending = FALSE;
  centre_chart_axis (self, adjustment, horizontal);
}

/* Scrolls a chart that is larger than its pane so that the selected person
 * is in the middle. The scroll range only updates once the new chart has been
 * given its size, so wait for that when the size is changing. */
static void
show_chart (KaWindow *self, KaPerson *person)
{
  GtkScrolledWindow *scroller = GTK_SCROLLED_WINDOW (self->chart_scroller);
  GtkWidget *area = ka_chart_get_widget (self->chart);
  int old_w, old_h, new_w, new_h;

  gtk_widget_get_size_request (area, &old_w, &old_h);
  ka_chart_set_person (self->chart, person);
  gtk_widget_get_size_request (area, &new_w, &new_h);

  self->centre_x = new_w != old_w;
  self->centre_y = new_h != old_h;
  if (!self->centre_x)
    centre_chart_axis (self, gtk_scrolled_window_get_hadjustment (scroller), TRUE);
  if (!self->centre_y)
    centre_chart_axis (self, gtk_scrolled_window_get_vadjustment (scroller), FALSE);
}

static void
update_title (KaWindow *self)
{
  char *file = self->path != NULL ? g_path_get_basename (self->path) : NULL;
  char *shown = file != NULL ? g_filename_display_name (file) : NULL;
  char *title;

  if (self->selected != NULL)
    {
      char *lifespan = ka_person_lifespan (self->selected);
      title = g_strdup_printf ("%s (%s) - %s - %s", self->selected->name,
                               lifespan != NULL ? lifespan : self->selected->id,
                               shown, APP_NAME);
      g_free (lifespan);
    }
  else if (shown != NULL)
    title = g_strdup_printf ("%s - %s", shown, APP_NAME);
  else
    title = g_strdup (APP_NAME);

  /* The window title names the person for task switchers; the header bar
   * keeps showing the file. */
  gtk_window_set_title (GTK_WINDOW (self->window), title);
  gtk_label_set_text (GTK_LABEL (self->title_label), shown != NULL ? shown : APP_NAME);
  g_free (title);
  g_free (shown);
  g_free (file);
}

static void
show_person (KaWindow *self, KaPerson *person)
{
  self->selected = person;

  char *name = g_markup_printf_escaped (
    "<span size=\"x-large\" weight=\"bold\">%s</span>", person->name);
  char *facts = facts_text (person);
  char *namesakes = namesake_markup (self->tree, person);

  gtk_label_set_markup (GTK_LABEL (self->name_label), name);
  gtk_label_set_text (GTK_LABEL (self->facts_label), facts);
  gtk_label_set_markup (GTK_LABEL (self->namesake_label), namesakes != NULL ? namesakes : "");
  gtk_widget_set_visible (self->namesake_label, namesakes != NULL);
  g_free (name);
  g_free (facts);
  g_free (namesakes);

  show_chart (self, person);
  fill_relatives (self, person);
  gtk_stack_set_visible_child_name (GTK_STACK (self->detail_stack), "person");
  update_title (self);
  save_session_soon (self);
}

/* ---- the people list --------------------------------------------------- */

static GtkTreePath *
list_path_for (KaWindow *self, KaPerson *person)
{
  gpointer row;
  if (self->people_filter == NULL ||
      !g_hash_table_lookup_extended (self->rows, person, NULL, &row))
    return NULL;

  GtkTreePath *child = gtk_tree_path_new_from_indices (GPOINTER_TO_INT (row), -1);
  GtkTreePath *path = gtk_tree_model_filter_convert_child_path_to_path (
    GTK_TREE_MODEL_FILTER (self->people_filter), child);
  gtk_tree_path_free (child);
  return path;
}

/* Whether the list has been laid out with space for at least a few rows. */
static gboolean
list_has_room (KaWindow *self)
{
  return gtk_widget_get_mapped (self->people_view) &&
         gtk_widget_get_allocated_height (self->people_view) >= 100;
}

static void
on_people_size_allocate (GtkWidget *widget, GdkRectangle *allocation, gpointer user_data)
{
  (void) allocation;
  KaWindow *self = user_data;

  if (!self->scroll_pending || !list_has_room (self))
    return;
  self->scroll_pending = FALSE;

  GtkTreePath *path = self->selected != NULL ? list_path_for (self, self->selected) : NULL;
  if (path != NULL)
    {
      gtk_tree_view_scroll_to_cell (GTK_TREE_VIEW (widget), path, NULL, TRUE, 0.5f, 0.0f);
      gtk_tree_path_free (path);
    }
}

/* Makes the list show the selected person as selected. When `reveal` is set
 * and the search is hiding that person, the search is cleared first. */
static void
sync_list (KaWindow *self, gboolean reveal)
{
  if (self->selected == NULL)
    return;

  GtkTreePath *path = list_path_for (self, self->selected);
  if (path == NULL && reveal)
    {
      gtk_entry_set_text (GTK_ENTRY (self->search), "");
      apply_filter (self);
      path = list_path_for (self, self->selected);
    }
  if (path == NULL)
    return;

  self->syncing = TRUE;
  gtk_tree_view_set_cursor (GTK_TREE_VIEW (self->people_view), path, NULL, FALSE);
  self->syncing = FALSE;
  gtk_tree_path_free (path);

  /* Moving the cursor scrolls using the list's current size, which is wrong
   * while the window is still being laid out, as it is when the last session
   * is restored at launch. Scroll again once the list has its real size. */
  if (!list_has_room (self))
    self->scroll_pending = TRUE;
}

static void
update_people_count (KaWindow *self)
{
  guint total = self->tree != NULL ? self->tree->people->len : 0;
  guint shown = self->people_filter != NULL
    ? (guint) gtk_tree_model_iter_n_children (self->people_filter, NULL) : 0;
  char *text;

  if (self->terms == NULL)
    text = count_text (total, "person", "people");
  else if (shown == 0)
    text = g_strdup ("No one matches this search");
  else
    text = g_strdup_printf ("%u of %u people", shown, total);
  gtk_label_set_text (GTK_LABEL (self->people_count), text);
  g_free (text);
}

static void
apply_filter (KaWindow *self)
{
  char *folded = fold (gtk_entry_get_text (GTK_ENTRY (self->search)));
  char **terms = g_strsplit_set (g_strstrip (folded), " \t", -1);
  g_free (folded);

  /* Runs of spaces leave empty words behind. */
  guint n = 0;
  for (guint i = 0; terms[i] != NULL; i++)
    {
      if (*terms[i] != '\0')
        terms[n++] = terms[i];
      else
        g_free (terms[i]);
    }
  terms[n] = NULL;

  g_strfreev (self->terms);
  if (n == 0)
    {
      g_free (terms);
      self->terms = NULL;
    }
  else
    self->terms = terms;

  if (self->people_filter != NULL)
    gtk_tree_model_filter_refilter (GTK_TREE_MODEL_FILTER (self->people_filter));
  update_people_count (self);
  sync_list (self, FALSE);
}

static gboolean
person_row_visible (GtkTreeModel *model, GtkTreeIter *iter, gpointer user_data)
{
  KaWindow *self = user_data;
  char *key = NULL;
  gboolean visible = TRUE;

  if (self->terms == NULL)
    return TRUE;

  gtk_tree_model_get (model, iter, KA_PEOPLE_SEARCH, &key, -1);
  if (key == NULL)
    return TRUE;
  for (guint i = 0; self->terms[i] != NULL && visible; i++)
    visible = strstr (key, self->terms[i]) != NULL;
  g_free (key);
  return visible;
}

typedef struct {
  KaPerson *person;
  char *key;
} SortItem;

static int
compare_people (gconstpointer a, gconstpointer b)
{
  const SortItem *ia = a, *ib = b;
  const KaPerson *pa = ia->person, *pb = ib->person;

  /* People with no recorded name go after everyone else. */
  if ((ia->key == NULL) != (ib->key == NULL))
    return ia->key == NULL ? 1 : -1;
  if (ia->key != NULL)
    {
      int order = strcmp (ia->key, ib->key);
      if (order != 0)
        return order;
    }
  /* Namesakes: oldest first, then in file order. */
  if (pa->birth_year != pb->birth_year)
    {
      if (pa->birth_year == 0)
        return 1;
      if (pb->birth_year == 0)
        return -1;
      return pa->birth_year < pb->birth_year ? -1 : 1;
    }
  return pa->index < pb->index ? -1 : pa->index > pb->index ? 1 : 0;
}

static void
fill_people (KaWindow *self)
{
  GtkTreeView *view = GTK_TREE_VIEW (self->people_view);
  KaTree *tree = self->tree;
  guint n = tree->people->len;
  SortItem *items = g_new (SortItem, n);

  for (guint i = 0; i < n; i++)
    {
      KaPerson *person = g_ptr_array_index (tree->people, i);
      items[i].person = person;
      items[i].key = person->name_key != NULL ? g_utf8_collate_key (person->name_key, -1) : NULL;
    }
  qsort (items, n, sizeof (SortItem), compare_people);

  GtkListStore *store = gtk_list_store_new (KA_PEOPLE_N_COLUMNS, G_TYPE_POINTER, G_TYPE_STRING,
                                            G_TYPE_STRING, G_TYPE_STRING, G_TYPE_STRING);
  g_hash_table_remove_all (self->rows);
  for (guint i = 0; i < n; i++)
    {
      KaPerson *person = items[i].person;
      char *year = year_text (person);
      char *id = fold (person->id);
      GString *search = g_string_new (person->name_key != NULL ? person->name_key : "");

      g_string_append_printf (search, " %s", id);
      if (person->birth_year != 0)
        g_string_append_printf (search, " %d", person->birth_year);
      if (person->death_year != 0)
        g_string_append_printf (search, " %d", person->death_year);

      gtk_list_store_insert_with_values (store, NULL, -1,
                                         KA_PEOPLE_PERSON, person,
                                         KA_PEOPLE_NAME, person->name,
                                         KA_PEOPLE_YEAR, year,
                                         KA_PEOPLE_ID, person->id,
                                         KA_PEOPLE_SEARCH, search->str,
                                         -1);
      g_hash_table_insert (self->rows, person, GINT_TO_POINTER ((int) i));

      g_string_free (search, TRUE);
      g_free (id);
      g_free (year);
      g_free (items[i].key);
    }
  g_free (items);

  self->people_store = store;
  self->people_filter = gtk_tree_model_filter_new (GTK_TREE_MODEL (store), NULL);
  gtk_tree_model_filter_set_visible_func (GTK_TREE_MODEL_FILTER (self->people_filter),
                                          person_row_visible, self, NULL);
  gtk_tree_view_set_model (view, self->people_filter);
}

static void
clear_people (KaWindow *self)
{
  gtk_tree_view_set_model (GTK_TREE_VIEW (self->people_view), NULL);
  g_clear_object (&self->people_filter);
  g_clear_object (&self->people_store);
  g_hash_table_remove_all (self->rows);
}

static void
on_people_selection_changed (GtkTreeSelection *selection, gpointer user_data)
{
  KaWindow *self = user_data;
  GtkTreeModel *model;
  GtkTreeIter iter;
  KaPerson *person = NULL;

  if (self->syncing || !gtk_tree_selection_get_selected (selection, &model, &iter))
    return;
  gtk_tree_model_get (model, &iter, KA_PEOPLE_PERSON, &person, -1);
  if (person != NULL && person != self->selected)
    show_person (self, person);
}

/* One row per record: the name with its birth year beside it, the record ID
 * at the far end and, in the relatives panel, the relationship underneath.
 * Every row has the same height, so the view never has to measure rows:
 * trees with tens of thousands of people stay quick to fill and scroll. */
static void
add_person_column (GtkTreeView *view, int name_column, int year_column, int id_column,
                   int detail_column)
{
  GtkTreeViewColumn *column = gtk_tree_view_column_new ();
  GtkCellRenderer *cell = ka_person_cell_new (detail_column >= 0);

  gtk_tree_view_column_pack_start (column, cell, TRUE);
  gtk_tree_view_column_add_attribute (column, cell, "name", name_column);
  gtk_tree_view_column_add_attribute (column, cell, "year", year_column);
  gtk_tree_view_column_add_attribute (column, cell, "record-id", id_column);
  if (detail_column >= 0)
    gtk_tree_view_column_add_attribute (column, cell, "detail", detail_column);
  /* The width is only a minimum: the column expands to fill the pane. */
  gtk_tree_view_column_set_sizing (column, GTK_TREE_VIEW_COLUMN_FIXED);
  gtk_tree_view_column_set_fixed_width (column, 160);
  gtk_tree_view_column_set_expand (column, TRUE);
  gtk_tree_view_append_column (view, column);
  gtk_tree_view_set_fixed_height_mode (view, TRUE);
  gtk_tree_view_set_headers_visible (view, FALSE);
  gtk_tree_view_set_enable_search (view, FALSE);
}

static void
select_first_match (KaWindow *self, gboolean focus_list)
{
  GtkTreeView *view = GTK_TREE_VIEW (self->people_view);
  GtkTreeSelection *selection = gtk_tree_view_get_selection (view);
  GtkTreeIter iter;

  if (self->people_filter == NULL)
    return;
  if (!gtk_tree_selection_get_selected (selection, NULL, NULL) &&
      gtk_tree_model_get_iter_first (self->people_filter, &iter))
    {
      GtkTreePath *path = gtk_tree_model_get_path (self->people_filter, &iter);
      gtk_tree_view_set_cursor (view, path, NULL, FALSE);
      gtk_tree_path_free (path);
    }
  if (focus_list)
    gtk_widget_grab_focus (self->people_view);
}

static void
on_search_changed (GtkSearchEntry *entry, gpointer user_data)
{
  (void) entry;
  apply_filter (user_data);
}

static void
on_search_activate (GtkEntry *entry, gpointer user_data)
{
  (void) entry;
  /* The entry reports changes after a short delay; catch up before choosing. */
  apply_filter (user_data);
  select_first_match (user_data, FALSE);
}

static void
on_search_stop (GtkSearchEntry *entry, gpointer user_data)
{
  gtk_entry_set_text (GTK_ENTRY (entry), "");
  apply_filter (user_data);
}

static gboolean
on_search_key_press (GtkWidget *widget, GdkEventKey *event, gpointer user_data)
{
  (void) widget;
  if (event->keyval != GDK_KEY_Down && event->keyval != GDK_KEY_KP_Down)
    return FALSE;
  apply_filter (user_data);
  select_first_match (user_data, TRUE);
  return TRUE;
}

/* ---- moving to a relative ---------------------------------------------- */

static gboolean
navigate_idle (gpointer user_data)
{
  KaWindow *self = user_data;
  KaPerson *person = self->navigate_to;

  self->navigate_id = 0;
  self->navigate_to = NULL;
  if (person != NULL)
    ka_window_select_person (self, person);
  return G_SOURCE_REMOVE;
}

/* Showing a person rebuilds the chart, the relatives list and the name link
 * that the click came from, so do it once that widget has finished handling
 * the click. */
static void
navigate_later (KaWindow *self, KaPerson *person)
{
  self->navigate_to = person;
  if (self->navigate_id == 0)
    self->navigate_id = g_idle_add (navigate_idle, self);
}

static void
cancel_navigation (KaWindow *self)
{
  if (self->navigate_id != 0)
    g_source_remove (self->navigate_id);
  self->navigate_id = 0;
  self->navigate_to = NULL;
}

static void
on_chart_activate (KaPerson *person, gpointer user_data)
{
  navigate_later (user_data, person);
}

static KaPerson *
relative_at_path (GtkTreeView *view, GtkTreePath *path)
{
  GtkTreeModel *model = gtk_tree_view_get_model (view);
  GtkTreeIter iter;
  KaPerson *person = NULL;

  if (model != NULL && gtk_tree_model_get_iter (model, &iter, path))
    gtk_tree_model_get (model, &iter, KA_RELATIVES_PERSON, &person, -1);
  return person;
}

/* The relative whose row is at this position among the rows, or NULL. */
static KaPerson *
relative_at_position (GtkTreeView *view, int x, int y)
{
  GtkTreePath *path = NULL;
  KaPerson *person = NULL;

  if (gtk_tree_view_get_path_at_pos (view, x, y, &path, NULL, NULL, NULL))
    {
      person = relative_at_path (view, path);
      gtk_tree_path_free (path);
    }
  return person;
}

/* Enter or Space on a relative. Mouse clicks are handled below instead. */
static void
on_relative_activated (GtkTreeView *view, GtkTreePath *path, GtkTreeViewColumn *column,
                       gpointer user_data)
{
  (void) column;
  GdkEvent *event = gtk_get_current_event ();
  gboolean from_mouse = event != NULL && (event->type == GDK_BUTTON_PRESS ||
                                          event->type == GDK_2BUTTON_PRESS ||
                                          event->type == GDK_3BUTTON_PRESS ||
                                          event->type == GDK_BUTTON_RELEASE);
  g_clear_pointer (&event, gdk_event_free);
  if (from_mouse)
    return;

  KaPerson *person = relative_at_path (view, path);
  if (person != NULL)
    navigate_later (user_data, person);
}

/* A click on a relative opens them. The view's own single-click activation is
 * not used: it only fires for a row the pointer has moved over, and the next
 * person's relatives appear under a pointer that has not moved, so following
 * a line of relatives would stall on the second click. */
static gboolean
on_relatives_button_press (GtkWidget *widget, GdkEventButton *event, gpointer user_data)
{
  KaWindow *self = user_data;
  GtkTreeView *view = GTK_TREE_VIEW (widget);

  if (event->button != GDK_BUTTON_PRIMARY || event->window != gtk_tree_view_get_bin_window (view))
    return FALSE;

  /* The second press of a double-click lands on whoever now occupies that
   * place in the list. One double-click opens one person, not two. */
  if (event->type == GDK_BUTTON_PRESS)
    self->pressed_relative = relative_at_position (view, (int) event->x, (int) event->y);
  else
    self->pressed_relative = NULL;
  return FALSE;
}

static gboolean
on_relatives_button_release (GtkWidget *widget, GdkEventButton *event, gpointer user_data)
{
  KaWindow *self = user_data;
  GtkTreeView *view = GTK_TREE_VIEW (widget);

  if (event->button != GDK_BUTTON_PRIMARY || event->window != gtk_tree_view_get_bin_window (view))
    return FALSE;

  KaPerson *pressed = self->pressed_relative;
  self->pressed_relative = NULL;
  if (pressed != NULL && pressed == relative_at_position (view, (int) event->x, (int) event->y))
    navigate_later (self, pressed);
  return FALSE;
}

/* Highlights the relative under the pointer. The view does this itself as
 * the pointer moves, but not when a new list appears under a still pointer. */
static gboolean
hover_idle (gpointer user_data)
{
  KaWindow *self = user_data;
  GtkTreeView *view = GTK_TREE_VIEW (self->relatives_view);
  GtkTreeSelection *selection = gtk_tree_view_get_selection (view);
  GdkWindow *rows = gtk_tree_view_get_bin_window (view);
  GtkTreePath *path = NULL;

  self->hover_id = 0;
  if (rows != NULL)
    {
      GdkSeat *seat = gdk_display_get_default_seat (gdk_window_get_display (rows));
      int x, y;
      if (gdk_device_get_window_at_position (gdk_seat_get_pointer (seat), &x, &y) == rows)
        gtk_tree_view_get_path_at_pos (view, x, y, &path, NULL, NULL, NULL);
    }

  if (path != NULL && gtk_tree_path_get_depth (path) > 1)
    gtk_tree_selection_select_path (selection, path);
  else
    gtk_tree_selection_unselect_all (selection);
  g_clear_pointer (&path, gtk_tree_path_free);
  return G_SOURCE_REMOVE;
}

static gboolean
on_relatives_test_collapse (GtkTreeView *view, GtkTreeIter *iter, GtkTreePath *path,
                            gpointer user_data)
{
  (void) view;
  (void) iter;
  (void) path;
  (void) user_data;
  return TRUE;
}

static gboolean
relative_selectable (GtkTreeSelection *selection, GtkTreeModel *model, GtkTreePath *path,
                     gboolean selected, gpointer user_data)
{
  (void) selection;
  (void) model;
  (void) selected;
  (void) user_data;
  return gtk_tree_path_get_depth (path) > 1;
}

static gboolean
on_namesake_link (GtkLabel *label, const char *uri, gpointer user_data)
{
  (void) label;
  KaWindow *self = user_data;
  KaPerson *person = self->tree != NULL ? ka_tree_find (self->tree, uri) : NULL;
  if (person != NULL)
    navigate_later (self, person);
  return TRUE;
}

/* ---- opening a tree ---------------------------------------------------- */

static void
install_tree (KaWindow *self, KaTree *tree, const char *path)
{
  cancel_navigation (self);
  self->selected = NULL;
  ka_chart_set_person (self->chart, NULL);
  fill_relatives (self, NULL);
  clear_people (self);
  g_strfreev (self->terms);
  self->terms = NULL;

  ka_tree_free (self->tree);
  self->tree = tree;
  g_free (self->path);
  self->path = g_strdup (path);

  gtk_entry_set_text (GTK_ENTRY (self->search), "");
  fill_people (self);
  update_people_count (self);

  char *people = count_text (tree->people->len, "person", "people");
  char *families = count_text (tree->families->len, "family", "families");
  char *subtitle = g_strdup_printf ("%s \u00b7 %s", people, families);
  char *summary = g_strdup_printf (
    "<span size=\"large\" weight=\"bold\">Select a person</span>\n\n"
    "This tree has %s in %s.\nChoose someone from the list to see their relatives.",
    people, families);
  gtk_label_set_text (GTK_LABEL (self->subtitle_label), subtitle);
  gtk_widget_show (self->subtitle_label);
  gtk_label_set_markup (GTK_LABEL (self->summary_label), summary);
  g_free (summary);
  g_free (subtitle);
  g_free (families);
  g_free (people);

  gtk_stack_set_visible_child_name (GTK_STACK (self->detail_stack), "none");
  gtk_stack_set_visible_child_name (GTK_STACK (self->root_stack), "tree");
  update_title (self);
  gtk_widget_grab_focus (self->search);
  save_session_soon (self);

  if (tree->n_warnings == 0)
    set_notice (self, GTK_MESSAGE_INFO, NULL);
  else
    {
      const char *first = g_ptr_array_index (tree->warnings, 0);
      char *text = tree->n_warnings == 1
        ? g_strdup_printf ("This file has a problem, so the tree may be incomplete. %s", first)
        : g_strdup_printf ("This file has %u problems, so the tree may be incomplete. "
                           "The first: %s", tree->n_warnings, first);
      set_notice (self, GTK_MESSAGE_WARNING, text);
      g_free (text);
    }
}

/* Opens a tree. `reopening` is set when the viewer, not the user, chose the
 * file: it is the one that was open last time. */
static gboolean
open_tree (KaWindow *self, const char *given_path, gboolean reopening)
{
  char *path = g_canonicalize_filename (given_path, NULL);
  GError *error = NULL;
  KaTree *tree = ka_tree_load_file (path, &error);

  if (tree == NULL)
    {
      char *base = g_path_get_basename (path);
      char *shown = g_filename_display_name (reopening ? path : base);
      const char *reason = error->message;
      const char *joiner = ". ";
      char *text;

      if (error->domain == G_FILE_ERROR)
        {
          /* GLib words these as "Failed to open file “path”: reason". */
          const char *colon = g_strrstr (error->message, ": ");
          reason = colon != NULL ? colon + 2 : error->message;
          joiner = ": ";
        }
      text = g_strdup_printf ("%s\u201c%s\u201d%s could not be opened%s%s%s",
                              reopening ? "The tree that was open last time, " : "", shown,
                              reopening ? "," : "", joiner, reason,
                              error->domain == G_FILE_ERROR ? "." : "");
      set_notice (self, GTK_MESSAGE_ERROR, text);
      g_free (text);
      g_free (shown);
      g_free (base);
      g_free (path);
      g_error_free (error);
      return FALSE;
    }

  /* When this is the tree that was open last, here or in an earlier run, go
   * back to the person who was being looked at. */
  save_session_now (self);
  KaSession *session = ka_session_load ();
  gboolean remembered = ka_session_is_for (session, path) && session->person_id != NULL;

  install_tree (self, tree, path);
  if (remembered)
    {
      KaPerson *person = ka_session_find_person (session, tree);
      if (person != NULL)
        ka_window_select_person (self, person);
      else
        {
          char *text = g_strdup_printf (
            "%s%s%s (record %s) was open last time but could not be found in this tree.",
            self->notice != NULL ? self->notice : "", self->notice != NULL ? " " : "",
            session->person_name != NULL ? session->person_name : "An unnamed person",
            session->person_id);
          set_notice (self, GTK_MESSAGE_WARNING, text);
          g_free (text);
        }
    }

  ka_session_free (session);
  g_free (path);
  return TRUE;
}

gboolean
ka_window_open_path (KaWindow *self, const char *path)
{
  return open_tree (self, path, FALSE);
}

gboolean
ka_window_restore_session (KaWindow *self)
{
  KaSession *session = ka_session_load ();
  gboolean opened = session != NULL && open_tree (self, session->path, TRUE);
  ka_session_free (session);
  return opened;
}

static void
on_chooser_response (GtkNativeDialog *dialog, int response, gpointer user_data)
{
  KaWindow *self = user_data;
  char *path = NULL;

  if (response == GTK_RESPONSE_ACCEPT)
    path = gtk_file_chooser_get_filename (GTK_FILE_CHOOSER (dialog));
  g_clear_object (&self->chooser);

  if (path != NULL)
    ka_window_open_path (self, path);
  g_free (path);
}

static void
open_action (GSimpleAction *action, GVariant *parameter, gpointer user_data)
{
  (void) action;
  (void) parameter;
  KaWindow *self = user_data;

  if (self->chooser != NULL)
    return;

  self->chooser = gtk_file_chooser_native_new ("Open a family tree", GTK_WINDOW (self->window),
                                               GTK_FILE_CHOOSER_ACTION_OPEN, "_Open", "_Cancel");
  GtkFileChooser *chooser = GTK_FILE_CHOOSER (self->chooser);

  GtkFileFilter *gedcom = gtk_file_filter_new ();
  gtk_file_filter_set_name (gedcom, "GEDCOM family trees (*.ged)");
  gtk_file_filter_add_pattern (gedcom, "*.ged");
  gtk_file_filter_add_pattern (gedcom, "*.GED");
  gtk_file_filter_add_pattern (gedcom, "*.gedcom");
  gtk_file_chooser_add_filter (chooser, gedcom);

  GtkFileFilter *all = gtk_file_filter_new ();
  gtk_file_filter_set_name (all, "All files");
  gtk_file_filter_add_pattern (all, "*");
  gtk_file_chooser_add_filter (chooser, all);

  if (self->path != NULL)
    {
      char *folder = g_path_get_dirname (self->path);
      gtk_file_chooser_set_current_folder (chooser, folder);
      g_free (folder);
    }

  gtk_native_dialog_set_modal (GTK_NATIVE_DIALOG (self->chooser), TRUE);
  g_signal_connect (self->chooser, "response", G_CALLBACK (on_chooser_response), self);
  gtk_native_dialog_show (GTK_NATIVE_DIALOG (self->chooser));
}

static void
find_action (GSimpleAction *action, GVariant *parameter, gpointer user_data)
{
  (void) action;
  (void) parameter;
  KaWindow *self = user_data;
  if (self->tree != NULL)
    gtk_widget_grab_focus (self->search);
}

/* ---- construction ------------------------------------------------------ */

static GtkWidget *
message_label (const char *markup)
{
  GtkWidget *label = gtk_label_new (NULL);
  gtk_label_set_markup (GTK_LABEL (label), markup);
  gtk_label_set_justify (GTK_LABEL (label), GTK_JUSTIFY_CENTER);
  gtk_label_set_line_wrap (GTK_LABEL (label), TRUE);
  gtk_label_set_max_width_chars (GTK_LABEL (label), 48);
  gtk_widget_set_halign (label, GTK_ALIGN_CENTER);
  gtk_widget_set_valign (label, GTK_ALIGN_CENTER);
  g_object_set (label, "margin", 24, NULL);
  return label;
}

static GtkWidget *
build_welcome (void)
{
  GtkWidget *box = gtk_box_new (GTK_ORIENTATION_VERTICAL, 4);
  GtkWidget *label = message_label (
    "<span size=\"x-large\" weight=\"bold\">Kinship Atlas</span>\n\n"
    "Open a GEDCOM family tree to browse the people in it\nand see how they are related.");
  GtkWidget *button = gtk_button_new_with_mnemonic ("_Open a Family Tree\u2026");

  g_object_set (label, "margin-bottom", 8, NULL);
  gtk_actionable_set_action_name (GTK_ACTIONABLE (button), "win.open");
  gtk_style_context_add_class (gtk_widget_get_style_context (button), "suggested-action");
  gtk_widget_set_halign (button, GTK_ALIGN_CENTER);
  gtk_box_pack_start (GTK_BOX (box), label, FALSE, FALSE, 0);
  gtk_box_pack_start (GTK_BOX (box), button, FALSE, FALSE, 0);
  gtk_widget_set_valign (box, GTK_ALIGN_CENTER);
  return box;
}

static GtkWidget *
build_people_pane (KaWindow *self)
{
  GtkWidget *box = gtk_box_new (GTK_ORIENTATION_VERTICAL, 0);

  self->search = gtk_search_entry_new ();
  gtk_entry_set_placeholder_text (GTK_ENTRY (self->search), "Search by name, year or ID");
  g_object_set (self->search, "margin", 8, NULL);
  g_signal_connect (self->search, "search-changed", G_CALLBACK (on_search_changed), self);
  g_signal_connect (self->search, "activate", G_CALLBACK (on_search_activate), self);
  g_signal_connect (self->search, "stop-search", G_CALLBACK (on_search_stop), self);
  g_signal_connect (self->search, "key-press-event", G_CALLBACK (on_search_key_press), self);

  self->people_view = gtk_tree_view_new ();
  add_person_column (GTK_TREE_VIEW (self->people_view), KA_PEOPLE_NAME, KA_PEOPLE_YEAR,
                     KA_PEOPLE_ID, -1);
  g_signal_connect (gtk_tree_view_get_selection (GTK_TREE_VIEW (self->people_view)), "changed",
                    G_CALLBACK (on_people_selection_changed), self);
  g_signal_connect_after (self->people_view, "size-allocate",
                          G_CALLBACK (on_people_size_allocate), self);

  GtkWidget *scroller = gtk_scrolled_window_new (NULL, NULL);
  gtk_scrolled_window_set_policy (GTK_SCROLLED_WINDOW (scroller), GTK_POLICY_NEVER,
                                  GTK_POLICY_AUTOMATIC);
  gtk_container_add (GTK_CONTAINER (scroller), self->people_view);

  self->people_count = gtk_label_new (NULL);
  gtk_label_set_xalign (GTK_LABEL (self->people_count), 0.0f);
  gtk_style_context_add_class (gtk_widget_get_style_context (self->people_count), "dim-label");
  g_object_set (self->people_count, "margin", 8, "margin-start", 12, NULL);

  gtk_box_pack_start (GTK_BOX (box), self->search, FALSE, FALSE, 0);
  gtk_box_pack_start (GTK_BOX (box), gtk_separator_new (GTK_ORIENTATION_HORIZONTAL), FALSE, FALSE, 0);
  gtk_box_pack_start (GTK_BOX (box), scroller, TRUE, TRUE, 0);
  gtk_box_pack_start (GTK_BOX (box), gtk_separator_new (GTK_ORIENTATION_HORIZONTAL), FALSE, FALSE, 0);
  gtk_box_pack_start (GTK_BOX (box), self->people_count, FALSE, FALSE, 0);
  gtk_widget_set_size_request (box, 260, -1);
  return box;
}

static GtkWidget *
left_label (void)
{
  GtkWidget *label = gtk_label_new (NULL);
  gtk_label_set_xalign (GTK_LABEL (label), 0.0f);
  gtk_label_set_line_wrap (GTK_LABEL (label), TRUE);
  return label;
}

static GtkWidget *
build_person_pane (KaWindow *self)
{
  GtkWidget *heading = gtk_box_new (GTK_ORIENTATION_VERTICAL, 4);
  g_object_set (heading, "margin", 16, "margin-start", 20, "margin-end", 20, NULL);

  self->name_label = left_label ();
  self->facts_label = left_label ();
  self->namesake_label = left_label ();
  gtk_label_set_track_visited_links (GTK_LABEL (self->namesake_label), FALSE);
  gtk_widget_set_no_show_all (self->namesake_label, TRUE);
  g_signal_connect (self->namesake_label, "activate-link", G_CALLBACK (on_namesake_link), self);

  gtk_box_pack_start (GTK_BOX (heading), self->name_label, FALSE, FALSE, 0);
  gtk_box_pack_start (GTK_BOX (heading), self->facts_label, FALSE, FALSE, 0);
  gtk_box_pack_start (GTK_BOX (heading), self->namesake_label, FALSE, FALSE, 0);

  self->chart = ka_chart_new (on_chart_activate, self);
  self->chart_scroller = gtk_scrolled_window_new (NULL, NULL);
  gtk_container_add (GTK_CONTAINER (self->chart_scroller), ka_chart_get_widget (self->chart));
  gtk_style_context_add_class (
    gtk_widget_get_style_context (gtk_bin_get_child (GTK_BIN (self->chart_scroller))), "view");
  g_signal_connect (gtk_scrolled_window_get_hadjustment (GTK_SCROLLED_WINDOW (self->chart_scroller)),
                    "changed", G_CALLBACK (on_chart_adjustment_changed), self);
  g_signal_connect (gtk_scrolled_window_get_vadjustment (GTK_SCROLLED_WINDOW (self->chart_scroller)),
                    "changed", G_CALLBACK (on_chart_adjustment_changed), self);

  GtkWidget *box = gtk_box_new (GTK_ORIENTATION_VERTICAL, 0);
  gtk_box_pack_start (GTK_BOX (box), heading, FALSE, FALSE, 0);
  gtk_box_pack_start (GTK_BOX (box), gtk_separator_new (GTK_ORIENTATION_HORIZONTAL), FALSE, FALSE, 0);
  gtk_box_pack_start (GTK_BOX (box), self->chart_scroller, TRUE, TRUE, 0);

  gtk_widget_set_size_request (box, 320, -1);
  return box;
}

static GtkWidget *
build_relatives_pane (KaWindow *self)
{
  GtkWidget *heading = gtk_box_new (GTK_ORIENTATION_HORIZONTAL, 8);
  GtkWidget *title = gtk_label_new (NULL);
  gtk_label_set_markup (GTK_LABEL (title), "<b>Relatives</b>");
  self->relatives_count = gtk_label_new (NULL);
  gtk_style_context_add_class (gtk_widget_get_style_context (self->relatives_count), "dim-label");
  gtk_box_pack_start (GTK_BOX (heading), title, FALSE, FALSE, 0);
  gtk_box_pack_end (GTK_BOX (heading), self->relatives_count, FALSE, FALSE, 0);
  g_object_set (heading, "margin", 12, NULL);

  self->relatives_store = gtk_tree_store_new (KA_RELATIVES_N_COLUMNS, G_TYPE_POINTER,
                                              G_TYPE_STRING, G_TYPE_STRING, G_TYPE_STRING,
                                              G_TYPE_STRING);
  self->relatives_view = gtk_tree_view_new ();
  GtkTreeView *view = GTK_TREE_VIEW (self->relatives_view);
  add_person_column (view, KA_RELATIVES_NAME, KA_RELATIVES_YEAR, KA_RELATIVES_ID,
                     KA_RELATIVES_LABEL);
  gtk_tree_view_set_show_expanders (view, FALSE);
  gtk_tree_view_set_hover_selection (view, TRUE);
  gtk_tree_selection_set_select_function (gtk_tree_view_get_selection (view),
                                          relative_selectable, NULL, NULL);
  g_signal_connect (view, "row-activated", G_CALLBACK (on_relative_activated), self);
  g_signal_connect (view, "button-press-event", G_CALLBACK (on_relatives_button_press), self);
  g_signal_connect (view, "button-release-event", G_CALLBACK (on_relatives_button_release), self);
  g_signal_connect (view, "test-collapse-row", G_CALLBACK (on_relatives_test_collapse), NULL);

  GtkWidget *scroller = gtk_scrolled_window_new (NULL, NULL);
  gtk_scrolled_window_set_policy (GTK_SCROLLED_WINDOW (scroller), GTK_POLICY_NEVER,
                                  GTK_POLICY_AUTOMATIC);
  gtk_container_add (GTK_CONTAINER (scroller), self->relatives_view);

  self->relatives_stack = gtk_stack_new ();
  gtk_stack_add_named (GTK_STACK (self->relatives_stack), scroller, "list");
  gtk_stack_add_named (GTK_STACK (self->relatives_stack),
                       message_label ("No relatives are recorded for this person."), "empty");

  GtkWidget *box = gtk_box_new (GTK_ORIENTATION_VERTICAL, 0);
  gtk_box_pack_start (GTK_BOX (box), heading, FALSE, FALSE, 0);
  gtk_box_pack_start (GTK_BOX (box), gtk_separator_new (GTK_ORIENTATION_HORIZONTAL), FALSE, FALSE, 0);
  gtk_box_pack_start (GTK_BOX (box), self->relatives_stack, TRUE, TRUE, 0);
  gtk_widget_set_size_request (box, 300, -1);
  return box;
}

static void
on_window_destroy (GtkWidget *widget, gpointer user_data)
{
  (void) widget;
  KaWindow *self = user_data;
  cancel_navigation (self);
  if (self->save_id != 0)
    save_session_now (self);
  if (self->hover_id != 0)
    g_source_remove (self->hover_id);
  self->hover_id = 0;
  if (self->chooser != NULL)
    {
      gtk_native_dialog_destroy (GTK_NATIVE_DIALOG (self->chooser));
      g_clear_object (&self->chooser);
    }
}

static void
ka_window_free (gpointer data)
{
  KaWindow *self = data;
  g_clear_object (&self->people_filter);
  g_clear_object (&self->people_store);
  g_clear_object (&self->relatives_store);
  g_hash_table_unref (self->rows);
  g_strfreev (self->terms);
  ka_tree_free (self->tree);
  g_free (self->path);
  g_free (self->notice);
  g_free (self);
}

KaWindow *
ka_window_new (GtkApplication *application)
{
  static const GActionEntry actions[] = {
    { .name = "open", .activate = open_action },
    { .name = "find", .activate = find_action },
  };

  KaWindow *self = g_new0 (KaWindow, 1);
  self->rows = g_hash_table_new (NULL, NULL);

  self->window = g_object_new (GTK_TYPE_APPLICATION_WINDOW, "application", application, NULL);
  g_object_set_data_full (G_OBJECT (self->window), "ka-window", self, ka_window_free);
  g_signal_connect (self->window, "destroy", G_CALLBACK (on_window_destroy), self);
  gtk_window_set_default_size (GTK_WINDOW (self->window), 1180, 720);
  g_action_map_add_action_entries (G_ACTION_MAP (self->window), actions,
                                   G_N_ELEMENTS (actions), self);

  GtkWidget *header = gtk_header_bar_new ();
  GtkWidget *titles = gtk_box_new (GTK_ORIENTATION_VERTICAL, 0);
  self->title_label = gtk_label_new (NULL);
  self->subtitle_label = gtk_label_new (NULL);
  gtk_label_set_ellipsize (GTK_LABEL (self->title_label), PANGO_ELLIPSIZE_MIDDLE);
  gtk_style_context_add_class (gtk_widget_get_style_context (self->title_label), "title");
  gtk_style_context_add_class (gtk_widget_get_style_context (self->subtitle_label), "subtitle");
  gtk_widget_set_no_show_all (self->subtitle_label, TRUE);
  gtk_box_pack_start (GTK_BOX (titles), self->title_label, FALSE, FALSE, 0);
  gtk_box_pack_start (GTK_BOX (titles), self->subtitle_label, FALSE, FALSE, 0);
  gtk_widget_set_valign (titles, GTK_ALIGN_CENTER);
  gtk_header_bar_set_custom_title (GTK_HEADER_BAR (header), titles);
  gtk_header_bar_set_show_close_button (GTK_HEADER_BAR (header), TRUE);

  GtkWidget *open = gtk_button_new_with_mnemonic ("_Open\u2026");
  gtk_actionable_set_action_name (GTK_ACTIONABLE (open), "win.open");
  gtk_widget_set_tooltip_text (open, "Open a family tree (Ctrl+O)");
  gtk_header_bar_pack_start (GTK_HEADER_BAR (header), open);
  gtk_window_set_titlebar (GTK_WINDOW (self->window), header);

  self->notice_bar = gtk_info_bar_new ();
  self->notice_label = gtk_label_new (NULL);
  gtk_label_set_xalign (GTK_LABEL (self->notice_label), 0.0f);
  gtk_label_set_line_wrap (GTK_LABEL (self->notice_label), TRUE);
  gtk_container_add (GTK_CONTAINER (gtk_info_bar_get_content_area (GTK_INFO_BAR (self->notice_bar))),
                     self->notice_label);
  gtk_info_bar_set_show_close_button (GTK_INFO_BAR (self->notice_bar), TRUE);
  gtk_widget_set_no_show_all (self->notice_bar, TRUE);
  gtk_widget_show (self->notice_label);
  g_signal_connect (self->notice_bar, "response", G_CALLBACK (on_notice_response), self);

  GtkWidget *person = gtk_paned_new (GTK_ORIENTATION_HORIZONTAL);
  gtk_paned_pack1 (GTK_PANED (person), build_person_pane (self), TRUE, FALSE);
  gtk_paned_pack2 (GTK_PANED (person), build_relatives_pane (self), FALSE, FALSE);

  self->summary_label = message_label ("");
  self->detail_stack = gtk_stack_new ();
  gtk_stack_add_named (GTK_STACK (self->detail_stack), self->summary_label, "none");
  gtk_stack_add_named (GTK_STACK (self->detail_stack), person, "person");

  GtkWidget *panes = gtk_paned_new (GTK_ORIENTATION_HORIZONTAL);
  gtk_paned_pack1 (GTK_PANED (panes), build_people_pane (self), FALSE, FALSE);
  gtk_paned_pack2 (GTK_PANED (panes), self->detail_stack, TRUE, FALSE);

  self->root_stack = gtk_stack_new ();
  gtk_stack_add_named (GTK_STACK (self->root_stack), build_welcome (), "welcome");
  gtk_stack_add_named (GTK_STACK (self->root_stack), panes, "tree");

  GtkWidget *box = gtk_box_new (GTK_ORIENTATION_VERTICAL, 0);
  gtk_box_pack_start (GTK_BOX (box), self->notice_bar, FALSE, FALSE, 0);
  gtk_box_pack_start (GTK_BOX (box), self->root_stack, TRUE, TRUE, 0);
  gtk_container_add (GTK_CONTAINER (self->window), box);

  update_title (self);
  gtk_widget_show_all (box);
  gtk_widget_show_all (header);
  return self;
}

/* ---- public ------------------------------------------------------------ */

GtkWindow *
ka_window_get_window (KaWindow *self)
{
  return GTK_WINDOW (self->window);
}

void
ka_window_select_person (KaWindow *self, KaPerson *person)
{
  g_return_if_fail (person != NULL);
  if (person != self->selected)
    show_person (self, person);
  sync_list (self, TRUE);
}

void
ka_window_set_search (KaWindow *self, const char *text)
{
  gtk_entry_set_text (GTK_ENTRY (self->search), text);
  apply_filter (self);
}

KaTree *
ka_window_get_tree (KaWindow *self)
{
  return self->tree;
}

KaPerson *
ka_window_get_selected (KaWindow *self)
{
  return self->selected;
}

GtkTreeView *
ka_window_get_people_view (KaWindow *self)
{
  return GTK_TREE_VIEW (self->people_view);
}

GtkTreeView *
ka_window_get_relatives_view (KaWindow *self)
{
  return GTK_TREE_VIEW (self->relatives_view);
}

KaChart *
ka_window_get_chart (KaWindow *self)
{
  return self->chart;
}

const char *
ka_window_get_notice (KaWindow *self)
{
  return self->notice;
}
