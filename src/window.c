#include "window.h"

#include <string.h>

#include "compare.h"
#include "kinship.h"
#include "lineup.h"
#include "personcell.h"
#include "session.h"
#include "source.h"

#define APP_NAME "Kinship Atlas"
#define MAX_NAMESAKE_LINKS 6
#define MAX_PLACE_NAMES 3
#define MAX_LINEUPS_HEIGHT 360
#define MAX_SOURCES_HEIGHT 220
#define SOURCE_NOTE_CHARS 44
#define COMPARISON_WIDTH 760
#define MAX_COMPARISON_HEIGHT 554
#define RESULT_WIDTH 150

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
  GtkWidget *person_heading;
  GtkWidget *mark_button;
  struct _Sourcer *person_sources;  /* the selected person's sources */
  GPtrArray *sourcers;        /* Sourcer*: every button that counts a record's sources */
  GPtrArray *fits;            /* Fits*: the marks on every card on show */
  GtkWidget *lineups_scroller;
  GtkWidget *lineups_box;
  GHashTable *reopened;       /* KaPerson*: line-ups whose ruled-out cards are on show */
  struct _Comparer *comparer; /* the comparison of two records that is open, or NULL */
  GHashTable *compared;       /* KaPerson* -> KaPerson*[2]: the records last compared
                               * in that person's line-up */
  GtkWidget *lineup_focus;    /* where the keyboard goes after a line-up changes */
  KaPerson *lineup_focus_place;
  GtkWidget *chart_scroller;
  KaChart *chart;
  gboolean centre_x;
  gboolean centre_y;

  GtkWidget *relatives_stack;
  GtkWidget *relatives_view;
  GtkTreeStore *relatives_store;
  GtkWidget *relatives_count;
  GtkWidget *relatives_empty;

  GtkFileChooserNative *chooser;
  KaTree *tree;
  KaLineups *lineups;
  KaSources *sources;
  char *path;
  KaPerson *selected;
  KaPerson *navigate_to;
  gboolean navigate_redraw;   /* show the person again even if already selected */
  guint navigate_id;
  KaPerson *pressed_relative;
  guint hover_id;
  guint save_id;
};

static void apply_filter (KaWindow *self);
static gboolean hover_idle (gpointer user_data);
static void build_lineups (KaWindow *self, KaPerson *person);
static void close_comparison (KaWindow *self);
static void sourcer_set_person (struct _Sourcer *sourcer, KaPerson *person);
static void refresh_fits (KaWindow *self);
static void fit_lineups_height (KaWindow *self, int width);
static void add_class (GtkWidget *widget, const char *name);
static char *person_text (const KaPerson *person);
static GtkWidget *left_label (void);
static GtkWidget *message_label (const char *markup);
static GtkTreeStore *relatives_store_new (void);
static gboolean on_namesake_link (GtkLabel *label, const char *uri, gpointer user_data);
static GtkTreeViewColumn *add_person_column (GtkTreeView *view, int name_column,
                                             int year_column, int id_column,
                                             int detail_column);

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
 * the birth year, with the death year when that is recorded too, and whether
 * the record is uncertain or ruled out. */
static char *
year_text (const KaPerson *person)
{
  char *caption = ka_person_caption (person);
  return caption != NULL ? caption : g_strdup ("no dates");
}

/* The words of a search, case-folded, or NULL when there are none. */
static char **
search_terms (const char *text)
{
  char *folded = fold (text);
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

  if (n == 0)
    g_clear_pointer (&terms, g_free);
  return terms;
}

/* Whether a row of the people list has every word of a search. */
static gboolean
row_matches (GtkTreeModel *model, GtkTreeIter *iter, char **terms)
{
  char *key = NULL;
  gboolean matches = TRUE;

  if (terms == NULL)
    return TRUE;
  gtk_tree_model_get (model, iter, KA_PEOPLE_SEARCH, &key, -1);
  if (key == NULL)
    return TRUE;
  for (guint i = 0; terms[i] != NULL && matches; i++)
    matches = strstr (key, terms[i]) != NULL;
  g_free (key);
  return matches;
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

/* Adds a sentence to whatever notice is already showing. */
static void
add_notice (KaWindow *self, GtkMessageType type, const char *text)
{
  char *all = self->notice != NULL ? g_strdup_printf ("%s %s", self->notice, text)
                                   : g_strdup (text);
  set_notice (self, type, all);
  g_free (all);
}

/* The change itself was made, and shows; only the copy on disk is missing. */
static void
report_unsaved (KaWindow *self, const GError *error)
{
  char *text = g_strdup_printf ("This change could not be saved, so it will be gone the "
                                "next time the tree is opened. %s",
                                error != NULL ? error->message : "");
  set_notice (self, GTK_MESSAGE_ERROR, text);
  g_free (text);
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

/* Lists relatives (KaRelative*, sorted by group) under a heading per group. */
static void
fill_relatives_store (GtkTreeStore *store, GPtrArray *relatives)
{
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
}

static void
fill_relatives (KaWindow *self, KaPerson *person)
{
  GtkTreeView *view = GTK_TREE_VIEW (self->relatives_view);
  GtkTreeStore *store = self->relatives_store;
  GPtrArray *relatives = person != NULL ? ka_relatives (person) : g_ptr_array_new ();

  gtk_tree_view_set_model (view, NULL);
  fill_relatives_store (store, relatives);
  gtk_tree_view_set_model (view, GTK_TREE_MODEL (store));
  gtk_tree_view_expand_all (view);

  /* A press on the old list must not pair with a release on the new one. The
   * rows are laid out before anything of lower priority runs. */
  self->pressed_relative = NULL;
  if (self->hover_id == 0)
    self->hover_id = g_idle_add_full (G_PRIORITY_LOW, hover_idle, self, NULL);

  gtk_label_set_text (GTK_LABEL (self->relatives_empty),
                      person != NULL && person->standing == KA_STANDING_RULED_OUT
                      ? "This record was ruled out, so it has no place in the tree. "
                        "The record chosen instead has its relatives."
                      : "No relatives are recorded for this person.");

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
      char *caption = ka_person_caption (self->selected);
      title = g_strdup_printf ("%s (%s) - %s - %s", self->selected->name,
                               caption != NULL ? caption : self->selected->id,
                               shown, APP_NAME);
      g_free (caption);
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

  sourcer_set_person (self->person_sources, person);
  build_lineups (self, person);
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
  g_strfreev (self->terms);
  self->terms = search_terms (gtk_entry_get_text (GTK_ENTRY (self->search)));

  if (self->people_filter != NULL)
    gtk_tree_model_filter_refilter (GTK_TREE_MODEL_FILTER (self->people_filter));
  update_people_count (self);
  sync_list (self, FALSE);
}

static gboolean
person_row_visible (GtkTreeModel *model, GtkTreeIter *iter, gpointer user_data)
{
  KaWindow *self = user_data;
  return row_matches (model, iter, self->terms);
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

/* What a search of the people list looks through for one record. */
static char *
search_key (const KaPerson *person)
{
  char *id = fold (person->id);
  GString *search = g_string_new (person->name_key != NULL ? person->name_key : "");

  g_string_append_printf (search, " %s", id);
  if (person->birth_year != 0)
    g_string_append_printf (search, " %d", person->birth_year);
  if (person->death_year != 0)
    g_string_append_printf (search, " %d", person->death_year);
  if (person->standing == KA_STANDING_UNCERTAIN)
    g_string_append (search, " uncertain");
  else if (person->standing == KA_STANDING_RULED_OUT)
    g_string_append (search, " ruled out");

  g_free (id);
  return g_string_free (search, FALSE);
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
      char *search = search_key (person);

      gtk_list_store_insert_with_values (store, NULL, -1,
                                         KA_PEOPLE_PERSON, person,
                                         KA_PEOPLE_NAME, person->name,
                                         KA_PEOPLE_YEAR, year,
                                         KA_PEOPLE_ID, person->id,
                                         KA_PEOPLE_SEARCH, search,
                                         -1);
      g_hash_table_insert (self->rows, person, GINT_TO_POINTER ((int) i));

      g_free (search);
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

/* Brings the list up to date after records became uncertain, ruled out or
 * settled again. */
static void
refresh_people (KaWindow *self)
{
  GtkTreeModel *model = GTK_TREE_MODEL (self->people_store);
  GtkTreeIter iter;

  if (self->people_store == NULL)
    return;
  for (gboolean ok = gtk_tree_model_get_iter_first (model, &iter); ok;
       ok = gtk_tree_model_iter_next (model, &iter))
    {
      KaPerson *person;
      char *shown;
      gtk_tree_model_get (model, &iter, KA_PEOPLE_PERSON, &person, KA_PEOPLE_YEAR, &shown, -1);

      char *year = year_text (person);
      if (g_strcmp0 (year, shown) != 0)
        {
          char *search = search_key (person);
          gtk_list_store_set (self->people_store, &iter, KA_PEOPLE_YEAR, year,
                              KA_PEOPLE_SEARCH, search, -1);
          g_free (search);
        }
      g_free (year);
      g_free (shown);
    }
  update_people_count (self);
  sync_list (self, FALSE);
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
static GtkTreeViewColumn *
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
  return column;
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

/* Puts the keyboard on the line-up that was just changed: someone working
 * without a mouse would otherwise be left on a button that no longer exists. */
static void
focus_lineup (KaWindow *self)
{
  if (self->lineup_focus_place == NULL)
    return;

  if (self->lineup_focus != NULL)
    gtk_widget_grab_focus (self->lineup_focus);
  else if (gtk_widget_get_visible (self->mark_button))
    gtk_widget_grab_focus (self->mark_button);
  self->lineup_focus_place = NULL;
}

static gboolean
navigate_idle (gpointer user_data)
{
  KaWindow *self = user_data;
  KaPerson *person = self->navigate_to;
  gboolean redraw = self->navigate_redraw;

  self->navigate_id = 0;
  self->navigate_to = NULL;
  self->navigate_redraw = FALSE;
  /* A relative picked in the comparison is opened in the tree, which the
   * comparison would be in front of. */
  close_comparison (self);
  if (person != NULL && redraw && person == self->selected)
    {
      /* The same person, changed: a search that hides them stays as it is. */
      show_person (self, person);
      sync_list (self, FALSE);
    }
  else if (person != NULL)
    ka_window_select_person (self, person);
  if (redraw)
    focus_lineup (self);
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
  self->navigate_redraw = FALSE;
  self->lineup_focus_place = NULL;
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

/* ---- sources ----------------------------------------------------------- */

/* A record's sources are behind a button that counts them. There is one
 * above the chart for the selected person and one on each card of a line-up,
 * so that the records lined up can be compared by what backs each of them.
 * The button opens the record's sources, where one can be attached or
 * removed.
 *
 * A line-up has a button of the same kind for sources of its own: ones about
 * the uncertain person that cannot be attached to a record until it is known
 * which record that is. Every card is marked with whether each fits. Once a
 * record is chosen they go with it, and are listed and counted among that
 * record's sources for as long as it is the one chosen. */
typedef enum {
  SOURCER_PERSON,   /* the selected person's sources, above the chart */
  SOURCER_CARD,     /* the sources of the record on a card */
  SOURCER_LINEUP    /* the sources of a line-up itself */
} SourcerKind;

typedef struct _Sourcer {
  KaWindow *self;
  SourcerKind kind;
  KaPerson *person;      /* the record whose sources these are, or NULL */
  KaPerson *place;       /* for a line-up's own sources: the uncertain person */
  GtkWidget *count;      /* the label of the button */
  GtkWidget *popover;
  GtkWidget *title;
  GtkWidget *list;
  GtkWidget *rows;
  GtkWidget *empty;
  GtkWidget *year;
  GtkWidget *note;
  GtkWidget *message;
  GtkWidget *undo;
  GtkWidget *reveal;     /* the row to scroll to once the list is laid out */
  int removed_year;      /* the source that "Undo" puts back */
  char *removed_note;
  KaPerson *removed_from;
} Sourcer;

typedef struct {
  Sourcer *sourcer;
  GtkWidget *row;
  int year;
  char *note;
  KaPerson *from;        /* the uncertain person of the line-up the source was
                          * added to, or NULL for one attached to the record */
} SourceRow;

static void
source_row_free (gpointer data, GClosure *closure)
{
  (void) closure;
  SourceRow *row = data;
  g_free (row->note);
  g_free (row);
}

static void
sourcer_free (gpointer data)
{
  Sourcer *sourcer = data;
  g_free (sourcer->removed_note);
  g_free (sourcer);
}

static void
on_sourcer_destroy (GtkWidget *button, gpointer user_data)
{
  (void) button;
  Sourcer *sourcer = user_data;
  g_ptr_array_remove (sourcer->self->sourcers, sourcer);
  sourcer->person = NULL;
  sourcer->place = NULL;
}

/* The line-up whose own sources these are. It is looked up each time, in
 * case it has gone since the button was made. */
static KaLineup *
sourcer_lineup (const Sourcer *sourcer)
{
  return sourcer->kind == SOURCER_LINEUP
    ? ka_lineups_for_place (sourcer->self->lineups, sourcer->place) : NULL;
}

/* Whether there is still something to list sources of and add them to. */
static gboolean
sourcer_is_live (const Sourcer *sourcer)
{
  if (sourcer->kind == SOURCER_LINEUP)
    return sourcer_lineup (sourcer) != NULL;
  return sourcer->person != NULL && sourcer->self->sources != NULL;
}

/* The sources to list (KaHeldSource*): a record's own together with those
 * that came to it from a line-up it was chosen in, or a line-up's own. Free
 * with g_ptr_array_unref. */
static GPtrArray *
sourcer_sources (const Sourcer *sourcer)
{
  KaWindow *self = sourcer->self;
  if (sourcer->kind != SOURCER_LINEUP)
    return ka_lineups_sources_of (self->lineups, self->sources, sourcer->person);

  GPtrArray *held = g_ptr_array_new_with_free_func (g_free);
  KaLineup *lineup = sourcer_lineup (sourcer);
  for (guint i = 0; lineup != NULL && i < lineup->sources->len; i++)
    {
      const KaSource *source = g_ptr_array_index (lineup->sources, i);
      KaHeldSource *entry = g_new0 (KaHeldSource, 1);
      entry->year = source->year;
      entry->note = source->note;
      entry->lineup = lineup;
      g_ptr_array_add (held, entry);
    }
  return held;
}

static guint
sourcer_n_sources (const Sourcer *sourcer)
{
  GPtrArray *held = sourcer_sources (sourcer);
  guint n = held->len;
  g_ptr_array_unref (held);
  return n;
}

static gboolean
sourcer_has_source (const Sourcer *sourcer, int year, const char *note)
{
  GPtrArray *held = sourcer_sources (sourcer);
  gboolean found = FALSE;
  for (guint i = 0; i < held->len && !found; i++)
    {
      const KaHeldSource *source = g_ptr_array_index (held, i);
      found = source->year == year && strcmp (source->note, note) == 0;
    }
  g_ptr_array_unref (held);
  return found;
}

/* The line-up about `from` when its sources are part of this list: the
 * line-up's own list, or the list of the record chosen in it. */
static KaLineup *
sourcer_lineup_from (const Sourcer *sourcer, KaPerson *from)
{
  KaLineup *lineup = from != NULL ? ka_lineups_for_place (sourcer->self->lineups, from) : NULL;
  if (lineup == NULL)
    return NULL;
  if (sourcer->kind == SOURCER_LINEUP)
    return from == sourcer->place ? lineup : NULL;
  return ka_lineup_get_chosen (lineup) == sourcer->person ? lineup : NULL;
}

/* Adds a source where `from` says: to the line-up about that person, or to
 * the record itself. A source that came from a line-up which has since gone,
 * or changed its choice, goes to the record. */
static gboolean
sourcer_add_source (Sourcer *sourcer, KaPerson *from, int year, const char *note,
                    GError **error)
{
  KaWindow *self = sourcer->self;
  KaLineup *lineup = sourcer_lineup_from (sourcer, from);

  if (lineup != NULL)
    return ka_lineups_add_source (self->lineups, lineup, year, note, error);
  if (sourcer->kind == SOURCER_LINEUP)
    return TRUE;
  return ka_sources_attach (self->sources, sourcer->person, year, note, error);
}

/* Takes a source out of the list. A record may have it twice over, attached
 * to it and come from a line-up, and then loses both. */
static gboolean
sourcer_remove_source (Sourcer *sourcer, int year, const char *note, GError **error)
{
  KaWindow *self = sourcer->self;
  if (sourcer->kind == SOURCER_LINEUP)
    return ka_lineups_remove_source (self->lineups, sourcer_lineup (sourcer), year, note, error);

  gboolean saved = ka_sources_remove (self->sources, sourcer->person, year, note, error);
  GPtrArray *lineups = ka_lineups_involving (self->lineups, sourcer->person);
  for (guint i = 0; i < lineups->len; i++)
    {
      KaLineup *lineup = g_ptr_array_index (lineups, i);
      if (ka_lineup_get_chosen (lineup) == sourcer->person &&
          !ka_lineups_remove_source (self->lineups, lineup, year, note, saved ? error : NULL))
        saved = FALSE;
    }
  g_ptr_array_unref (lineups);
  return saved;
}

static void
sourcer_update_count (Sourcer *sourcer)
{
  guint n = sourcer_n_sources (sourcer);
  char *text;

  if (sourcer->kind == SOURCER_LINEUP)
    text = g_strdup ("Add a Sourc_e\u2026");
  else if (sourcer->kind == SOURCER_PERSON)
    text = g_strdup_printf ("_Sources (%u)", n);
  else if (n == 0)
    text = g_strdup ("No _sources");
  else
    text = g_strdup_printf ("%u _source%s", n, n == 1 ? "" : "s");
  gtk_label_set_text_with_mnemonic (GTK_LABEL (sourcer->count), text);
  g_free (text);
}

/* Says something under the list: what is wrong with what was typed, or that
 * a source was removed and can be put back. */
static void
sourcer_say (Sourcer *sourcer, const char *text, gboolean undo)
{
  gtk_label_set_text (GTK_LABEL (sourcer->message), text != NULL ? text : "");
  gtk_widget_set_visible (sourcer->message, text != NULL);
  gtk_widget_set_visible (sourcer->undo, undo);
  if (!undo)
    {
      g_clear_pointer (&sourcer->removed_note, g_free);
      sourcer->removed_from = NULL;
    }
}

static void
sourcer_show_list (Sourcer *sourcer)
{
  gboolean any = sourcer_n_sources (sourcer) > 0;
  gtk_widget_set_visible (sourcer->list, any);
  gtk_widget_set_visible (sourcer->empty, !any);
}

/* A source was attached, added to a line-up or removed. A source of a
 * line-up is also a source of the record chosen in it and a mark on every
 * card, so every count and every mark on show is brought up to date. That is
 * done where they are: the list the change was made in stays open. */
static void
sources_changed (KaWindow *self, gboolean saved, GError *error)
{
  if (!saved)
    report_unsaved (self, error);
  g_clear_error (&error);

  for (guint i = 0; i < self->sourcers->len; i++)
    sourcer_update_count (g_ptr_array_index (self->sourcers, i));
  refresh_fits (self);
}

static void
on_source_remove_clicked (GtkButton *button, gpointer user_data)
{
  (void) button;
  SourceRow *row = user_data;
  Sourcer *sourcer = row->sourcer;
  GError *error = NULL;

  if (!sourcer_is_live (sourcer))
    return;
  gboolean saved = sourcer_remove_source (sourcer, row->year, row->note, &error);

  /* The row is in the middle of handling this press, so it is only put out
   * of sight. The list is made again when it next changes or is opened. */
  gtk_widget_hide (row->row);
  sourcer_show_list (sourcer);

  g_free (sourcer->removed_note);
  sourcer->removed_year = row->year;
  sourcer->removed_note = g_strdup (row->note);
  sourcer->removed_from = row->from;
  char *text = g_strdup_printf ("Removed the source from %d.", row->year);
  sourcer_say (sourcer, text, TRUE);
  g_free (text);

  sources_changed (sourcer->self, saved, error);
  gtk_widget_grab_focus (sourcer->undo);
}

/* A line of a listed source, wrapped at a fixed width. */
static GtkWidget *
source_label (const char *name)
{
  GtkWidget *label = left_label ();
  gtk_label_set_line_wrap_mode (GTK_LABEL (label), PANGO_WRAP_WORD_CHAR);
  gtk_label_set_width_chars (GTK_LABEL (label), SOURCE_NOTE_CHARS);
  gtk_label_set_max_width_chars (GTK_LABEL (label), SOURCE_NOTE_CHARS);
  gtk_widget_set_name (label, name);
  return label;
}

static GtkWidget *
build_source_row (Sourcer *sourcer, const KaHeldSource *source)
{
  SourceRow *row = g_new0 (SourceRow, 1);
  row->sourcer = sourcer;
  row->year = source->year;
  row->note = g_strdup (source->note);
  row->from = source->lineup != NULL ? source->lineup->place->person : NULL;
  row->row = gtk_box_new (GTK_ORIENTATION_HORIZONTAL, 8);
  gtk_widget_set_name (row->row, "source");

  char *year_markup = g_strdup_printf ("<b>%d</b>", source->year);
  GtkWidget *year = gtk_label_new (NULL);
  gtk_label_set_markup (GTK_LABEL (year), year_markup);
  gtk_widget_set_valign (year, GTK_ALIGN_START);
  gtk_widget_set_name (year, "source-year");
  g_free (year_markup);

  /* The note is shown whole, on as many lines as it needs. Every note has
   * the same fixed width, so that the height of the list can be known before
   * the list is given its place. */
  GtkWidget *note = source_label ("source-note");
  gtk_label_set_text (GTK_LABEL (note), source->note);

  /* Under it, the record the source is attached to: with namesakes lined up
   * side by side, each source says which of them it sits with. A line-up's
   * own sources sit with none of them until one is chosen, and then with
   * that one. */
  KaPerson *with = sourcer->kind != SOURCER_LINEUP ? sourcer->person
                                                   : ka_lineup_get_chosen (source->lineup);
  char *who = with != NULL ? person_text (with) : NULL;
  char *record_markup = who == NULL
    ? g_strdup ("<small>In this line-up, not attached to a record</small>")
    : g_markup_printf_escaped (source->lineup == NULL ? "<small>Attached to %s</small>"
                               : sourcer->kind == SOURCER_LINEUP
                               ? "<small>Attached to %s, the record chosen</small>"
                               : "<small>Attached to %s \u00b7 from the line-up</small>",
                               who);
  GtkWidget *record = source_label ("source-record");
  gtk_label_set_markup (GTK_LABEL (record), record_markup);
  add_class (record, "dim-label");
  g_free (record_markup);
  g_free (who);

  GtkWidget *text = gtk_box_new (GTK_ORIENTATION_VERTICAL, 0);
  gtk_box_pack_start (GTK_BOX (text), note, FALSE, FALSE, 0);
  gtk_box_pack_start (GTK_BOX (text), record, FALSE, FALSE, 0);

  GtkWidget *remove = gtk_button_new_with_label ("\u2715");
  gtk_widget_set_name (remove, "source-remove");
  gtk_widget_set_tooltip_text (remove, "Remove this source from the record");
  atk_object_set_name (gtk_widget_get_accessible (remove), "Remove this source");
  gtk_button_set_relief (GTK_BUTTON (remove), GTK_RELIEF_NONE);
  gtk_widget_set_valign (remove, GTK_ALIGN_START);
  g_signal_connect_data (remove, "clicked", G_CALLBACK (on_source_remove_clicked), row,
                         source_row_free, 0);

  gtk_box_pack_start (GTK_BOX (row->row), year, FALSE, FALSE, 0);
  gtk_box_pack_start (GTK_BOX (row->row), text, FALSE, FALSE, 0);
  gtk_box_pack_end (GTK_BOX (row->row), remove, FALSE, FALSE, 0);
  return row->row;
}

/* Lists the record's sources. The one with `year` and `note`, if any, has
 * just been attached: a long list is scrolled to show it. */
static void
sourcer_fill (Sourcer *sourcer, int year, const char *note)
{
  GList *old = gtk_container_get_children (GTK_CONTAINER (sourcer->rows));
  for (GList *l = old; l != NULL; l = l->next)
    gtk_widget_destroy (l->data);
  g_list_free (old);
  sourcer->reveal = NULL;

  GPtrArray *held = sourcer_sources (sourcer);
  for (guint i = 0; i < held->len; i++)
    {
      const KaHeldSource *source = g_ptr_array_index (held, i);
      GtkWidget *row = build_source_row (sourcer, source);
      gtk_box_pack_start (GTK_BOX (sourcer->rows), row, FALSE, FALSE, 0);
      if (note != NULL && source->year == year && strcmp (source->note, note) == 0)
        sourcer->reveal = row;
    }
  g_ptr_array_unref (held);
  gtk_widget_show_all (sourcer->rows);
  sourcer_show_list (sourcer);
}

/* Where a row is in the list is only known once the list is laid out. */
static void
on_source_rows_size_allocate (GtkWidget *rows, GdkRectangle *allocation, gpointer user_data)
{
  (void) rows;
  Sourcer *sourcer = user_data;
  GtkAllocation row;

  if (sourcer->reveal == NULL)
    return;
  gtk_widget_get_allocation (sourcer->reveal, &row);
  sourcer->reveal = NULL;
  gtk_adjustment_clamp_page (
    gtk_scrolled_window_get_vadjustment (GTK_SCROLLED_WINDOW (sourcer->list)),
    row.y - allocation->y, row.y - allocation->y + row.height);
}

static void
sourcer_attach (Sourcer *sourcer)
{
  int year = ka_source_parse_year (gtk_entry_get_text (GTK_ENTRY (sourcer->year)));
  char *note = ka_source_clean_note (gtk_entry_get_text (GTK_ENTRY (sourcer->note)));
  GError *error = NULL;

  if (!sourcer_is_live (sourcer))
    {
      g_free (note);
      return;
    }

  if (year == 0)
    {
      sourcer_say (sourcer, "Give the year the source dates from as a number, such as 1851.",
                   FALSE);
      gtk_widget_grab_focus (sourcer->year);
    }
  else if (note == NULL)
    {
      sourcer_say (sourcer, "Add a note saying what the source is.", FALSE);
      gtk_widget_grab_focus (sourcer->note);
    }
  else
    {
      gboolean added = !sourcer_has_source (sourcer, year, note);
      gboolean saved = !added || sourcer_add_source (sourcer, sourcer->place, year, note, &error);
      const char *already = sourcer->kind == SOURCER_LINEUP
        ? "This line-up already has that source." : "This record already has that source.";

      gtk_entry_set_text (GTK_ENTRY (sourcer->year), "");
      gtk_entry_set_text (GTK_ENTRY (sourcer->note), "");
      sourcer_say (sourcer, added ? NULL : already, FALSE);
      sourcer_fill (sourcer, year, note);
      sources_changed (sourcer->self, saved, error);
      gtk_widget_grab_focus (sourcer->year);
    }
  g_free (note);
}

static void
on_source_attach_clicked (GtkButton *button, gpointer user_data)
{
  (void) button;
  sourcer_attach (user_data);
}

/* Enter after the year goes on to the note; Enter after both attaches. */
static void
on_source_year_activate (GtkEntry *entry, gpointer user_data)
{
  Sourcer *sourcer = user_data;
  char *note = ka_source_clean_note (gtk_entry_get_text (GTK_ENTRY (sourcer->note)));

  if (note == NULL && ka_source_parse_year (gtk_entry_get_text (entry)) != 0)
    gtk_widget_grab_focus (sourcer->note);
  else
    sourcer_attach (sourcer);
  g_free (note);
}

static void
on_source_note_activate (GtkEntry *entry, gpointer user_data)
{
  (void) entry;
  sourcer_attach (user_data);
}

static void
on_source_undo_clicked (GtkButton *button, gpointer user_data)
{
  (void) button;
  Sourcer *sourcer = user_data;
  GError *error = NULL;

  if (!sourcer_is_live (sourcer) || sourcer->removed_note == NULL)
    return;
  gboolean saved = sourcer_add_source (sourcer, sourcer->removed_from, sourcer->removed_year,
                                       sourcer->removed_note, &error);
  sourcer_fill (sourcer, sourcer->removed_year, sourcer->removed_note);
  sourcer_say (sourcer, NULL, FALSE);
  sources_changed (sourcer->self, saved, error);
  gtk_widget_grab_focus (sourcer->year);
}

static void
on_sourcer_show (GtkWidget *popover, gpointer user_data)
{
  (void) popover;
  Sourcer *sourcer = user_data;

  KaPerson *about = sourcer->kind == SOURCER_LINEUP ? sourcer->place : sourcer->person;
  if (about != NULL)
    {
      char *who = person_text (about);
      char *title = g_markup_printf_escaped (
        sourcer->kind == SOURCER_LINEUP ? "<b>Sources about the person the tree calls %s</b>"
                                        : "<b>Sources for %s</b>", who);
      gtk_label_set_markup (GTK_LABEL (sourcer->title), title);
      g_free (title);
      g_free (who);
    }
  gtk_entry_set_text (GTK_ENTRY (sourcer->year), "");
  gtk_entry_set_text (GTK_ENTRY (sourcer->note), "");
  sourcer_say (sourcer, NULL, FALSE);
  sourcer_fill (sourcer, 0, NULL);
  gtk_widget_grab_focus (sourcer->year);
}

static void
on_sourcer_closed (GtkPopover *popover, gpointer user_data)
{
  (void) popover;
  sourcer_say (user_data, NULL, FALSE);
}

/* The button above the chart follows the selected person. */
static void
sourcer_set_person (Sourcer *sourcer, KaPerson *person)
{
  if (person != sourcer->person)
    gtk_popover_popdown (GTK_POPOVER (sourcer->popover));
  sourcer->person = person;
  sourcer_update_count (sourcer);
}

static GtkWidget *
form_label (const char *text, GtkWidget *entry)
{
  GtkWidget *label = gtk_label_new_with_mnemonic (text);
  gtk_label_set_mnemonic_widget (GTK_LABEL (label), entry);
  return label;
}

/* `who` is the record whose sources the button is for, or for a line-up's
 * own sources the uncertain person. */
static GtkWidget *
build_sourcer (KaWindow *self, SourcerKind kind, KaPerson *who, Sourcer **made)
{
  gboolean lineup = kind == SOURCER_LINEUP;
  Sourcer *sourcer = g_new0 (Sourcer, 1);
  sourcer->self = self;
  sourcer->kind = kind;
  sourcer->person = lineup ? NULL : who;
  sourcer->place = lineup ? who : NULL;

  GtkWidget *button = gtk_menu_button_new ();
  sourcer->count = gtk_label_new (NULL);
  gtk_label_set_mnemonic_widget (GTK_LABEL (sourcer->count), button);
  gtk_container_add (GTK_CONTAINER (button), sourcer->count);
  gtk_widget_set_name (button, lineup ? "lineup-sources"
                               : kind == SOURCER_CARD ? "candidate-sources" : "person-sources");
  gtk_widget_set_tooltip_text (button, lineup
                               ? "Add a source about this person before it is known which "
                                 "record it belongs to, and see on each card whether its "
                                 "year fits the record\u2019s birth"
                               : "See the sources attached to this record, or attach one");
  g_object_set_data_full (G_OBJECT (button), "ka-sourcer", sourcer, sourcer_free);
  g_ptr_array_add (self->sourcers, sourcer);
  g_signal_connect (button, "destroy", G_CALLBACK (on_sourcer_destroy), sourcer);

  sourcer->title = left_label ();
  gtk_widget_set_name (sourcer->title, "sources-title");
  gtk_label_set_max_width_chars (GTK_LABEL (sourcer->title), 44);

  sourcer->rows = gtk_box_new (GTK_ORIENTATION_VERTICAL, 6);
  gtk_widget_set_name (sourcer->rows, "sources-list");
  sourcer->list = gtk_scrolled_window_new (NULL, NULL);
  GtkScrolledWindow *list = GTK_SCROLLED_WINDOW (sourcer->list);
  /* The list is shown whole, up to a limit, and scrolls beyond that. */
  gtk_scrolled_window_set_policy (list, GTK_POLICY_NEVER, GTK_POLICY_AUTOMATIC);
  gtk_scrolled_window_set_propagate_natural_height (list, TRUE);
  gtk_scrolled_window_set_max_content_height (list, MAX_SOURCES_HEIGHT);
  gtk_scrolled_window_set_overlay_scrolling (list, FALSE);
  gtk_container_add (GTK_CONTAINER (list), sourcer->rows);
  g_signal_connect (sourcer->rows, "size-allocate", G_CALLBACK (on_source_rows_size_allocate),
                    sourcer);
  /* Tabbing to a source that is out of sight brings it into view. */
  gtk_container_set_focus_vadjustment (GTK_CONTAINER (sourcer->rows),
                                       gtk_scrolled_window_get_vadjustment (list));
  gtk_widget_set_no_show_all (sourcer->list, TRUE);

  sourcer->empty = left_label ();
  gtk_label_set_text (GTK_LABEL (sourcer->empty), lineup
                      ? "No sources have been added to this line-up yet. The year of one "
                        "added here is checked against the birth of the record on each "
                        "card, and it goes with the record that is chosen."
                      : "No sources are attached to this record yet.");
  gtk_label_set_max_width_chars (GTK_LABEL (sourcer->empty), SOURCE_NOTE_CHARS);
  gtk_widget_set_name (sourcer->empty, "sources-empty");
  add_class (sourcer->empty, "dim-label");
  gtk_widget_set_no_show_all (sourcer->empty, TRUE);

  sourcer->year = gtk_entry_new ();
  gtk_widget_set_name (sourcer->year, "source-year-entry");
  gtk_entry_set_width_chars (GTK_ENTRY (sourcer->year), 5);
  gtk_entry_set_max_width_chars (GTK_ENTRY (sourcer->year), 5);
  gtk_entry_set_input_purpose (GTK_ENTRY (sourcer->year), GTK_INPUT_PURPOSE_DIGITS);
  gtk_widget_set_tooltip_text (sourcer->year, "The year the source dates from, such as 1851");
  g_signal_connect (sourcer->year, "activate", G_CALLBACK (on_source_year_activate), sourcer);

  sourcer->note = gtk_entry_new ();
  gtk_widget_set_name (sourcer->note, "source-note-entry");
  gtk_entry_set_width_chars (GTK_ENTRY (sourcer->note), 24);
  gtk_widget_set_tooltip_text (sourcer->note, "What the source is, and what it says");
  g_signal_connect (sourcer->note, "activate", G_CALLBACK (on_source_note_activate), sourcer);

  GtkWidget *attach = gtk_button_new_with_label (lineup ? "Add" : "Attach");
  gtk_widget_set_name (attach, "source-attach");
  gtk_widget_set_tooltip_text (attach, lineup
                               ? "Add a source with this year and note to the line-up"
                               : "Attach a source with this year and note to the record");
  g_signal_connect (attach, "clicked", G_CALLBACK (on_source_attach_clicked), sourcer);

  GtkWidget *form = gtk_box_new (GTK_ORIENTATION_HORIZONTAL, 6);
  gtk_box_pack_start (GTK_BOX (form), form_label ("_Year", sourcer->year), FALSE, FALSE, 0);
  gtk_box_pack_start (GTK_BOX (form), sourcer->year, FALSE, FALSE, 0);
  gtk_box_pack_start (GTK_BOX (form), form_label ("_Note", sourcer->note), FALSE, FALSE, 0);
  gtk_box_pack_start (GTK_BOX (form), sourcer->note, TRUE, TRUE, 0);
  gtk_box_pack_start (GTK_BOX (form), attach, FALSE, FALSE, 0);

  sourcer->message = left_label ();
  gtk_widget_set_name (sourcer->message, "sources-message");
  gtk_label_set_max_width_chars (GTK_LABEL (sourcer->message), 36);
  gtk_widget_set_no_show_all (sourcer->message, TRUE);
  sourcer->undo = gtk_button_new_with_label ("Undo");
  gtk_widget_set_name (sourcer->undo, "sources-undo");
  gtk_widget_set_tooltip_text (sourcer->undo, "Put the removed source back");
  gtk_widget_set_no_show_all (sourcer->undo, TRUE);
  g_signal_connect (sourcer->undo, "clicked", G_CALLBACK (on_source_undo_clicked), sourcer);

  GtkWidget *said = gtk_box_new (GTK_ORIENTATION_HORIZONTAL, 8);
  gtk_box_pack_start (GTK_BOX (said), sourcer->message, TRUE, TRUE, 0);
  gtk_box_pack_end (GTK_BOX (said), sourcer->undo, FALSE, FALSE, 0);

  GtkWidget *box = gtk_box_new (GTK_ORIENTATION_VERTICAL, 8);
  g_object_set (box, "margin", 10, NULL);
  gtk_box_pack_start (GTK_BOX (box), sourcer->title, FALSE, FALSE, 0);
  gtk_box_pack_start (GTK_BOX (box), sourcer->list, FALSE, FALSE, 0);
  gtk_box_pack_start (GTK_BOX (box), sourcer->empty, FALSE, FALSE, 0);
  gtk_box_pack_start (GTK_BOX (box), form, FALSE, FALSE, 0);
  gtk_box_pack_start (GTK_BOX (box), said, FALSE, FALSE, 0);
  gtk_widget_show_all (box);

  sourcer->popover = gtk_popover_new (button);
  gtk_widget_set_name (sourcer->popover, "sources");
  gtk_container_add (GTK_CONTAINER (sourcer->popover), box);
  g_signal_connect (sourcer->popover, "show", G_CALLBACK (on_sourcer_show), sourcer);
  g_signal_connect (sourcer->popover, "closed", G_CALLBACK (on_sourcer_closed), sourcer);
  gtk_menu_button_set_popover (GTK_MENU_BUTTON (button), sourcer->popover);

  sourcer_update_count (sourcer);
  if (made != NULL)
    *made = sourcer;
  return button;
}

/* ---- uncertain people -------------------------------------------------- */

/* A person marked as uncertain gets a line-up: the records that might be that
 * person, side by side as cards. Choosing a card puts that record in the
 * uncertain person's place in the tree; the other cards stay, marked as ruled
 * out. A line-up is shown on the page of everyone in it. */

static void
install_style (void)
{
  static gboolean installed;
  if (installed)
    return;
  installed = TRUE;

  GtkCssProvider *provider = gtk_css_provider_new ();
  gtk_css_provider_load_from_data (
    provider,
    ".ka-lineup { border-top: 1px solid @borders; margin-top: 10px; padding-top: 10px; }"
    ".ka-card { border: 1px solid @borders; border-radius: 8px; padding: 8px 10px; }"
    ".ka-card.chosen { border: 2px solid @theme_selected_bg_color; padding: 7px 9px;"
    "  background-color: alpha(@theme_selected_bg_color, 0.12); }"
    ".ka-card.ruled-out { border-style: dashed; }"
    ".ka-card.ruled-out .ka-fact { opacity: 0.55; }"
    ".ka-card button { padding: 2px 8px; }"
    "button#lineup-ruled-out { padding: 2px 6px; margin-bottom: 4px; }"
    ".ka-card button#candidate-remove { padding: 0 5px; min-height: 20px; min-width: 16px; }"
    "button#source-remove { padding: 0 5px; min-height: 20px; min-width: 16px; }"
    /* A list of one short source is no taller than that source. */
    "popover#sources scrollbar.vertical slider { min-height: 10px; }",
    -1, NULL);
  gtk_style_context_add_provider_for_screen (gdk_screen_get_default (),
                                             GTK_STYLE_PROVIDER (provider),
                                             GTK_STYLE_PROVIDER_PRIORITY_APPLICATION);
  g_object_unref (provider);
}

static void
add_class (GtkWidget *widget, const char *name)
{
  gtk_style_context_add_class (gtk_widget_get_style_context (widget), name);
}

/* "Ada Moss b. 1850 (I1)": enough to tell the record from its namesakes. */
static char *
person_text (const KaPerson *person)
{
  char *lifespan = ka_person_lifespan (person);
  char *text = lifespan != NULL
    ? g_strdup_printf ("%s %s (%s)", person->name, lifespan, person->id)
    : g_strdup_printf ("%s (%s)", person->name, person->id);
  g_free (lifespan);
  return text;
}

static void
append_people (GString *text, const char *relation, GPtrArray *people)
{
  if (people->len == 0)
    return;

  g_string_append_printf (text, "%s%s ", text->len > 0 ? " \u00b7 " : "", relation);
  guint named = people->len <= MAX_PLACE_NAMES ? people->len : MAX_PLACE_NAMES - 1;
  for (guint i = 0; i < named; i++)
    {
      char *who = person_text (g_ptr_array_index (people, i));
      g_string_append_printf (text, "%s%s",
                              i == 0 ? "" : i + 1 == people->len ? " and " : ", ", who);
      g_free (who);
    }
  if (named < people->len)
    g_string_append_printf (text, " and %u more", people->len - named);
}

static void
collect (GPtrArray *into, GPtrArray *people, KaPerson *except, KaPerson *also_except)
{
  for (guint i = 0; i < people->len; i++)
    {
      KaPerson *person = g_ptr_array_index (people, i);
      if (person != except && person != also_except && !g_ptr_array_find (into, person, NULL))
        g_ptr_array_add (into, person);
    }
}

/* Describes the uncertain place by the relatives the file gives it, which is
 * what stays the same whichever record ends up there. */
static char *
place_text (const KaLineup *lineup)
{
  KaPerson *place = lineup->place->person;
  KaPerson *occupant = ka_lineup_get_occupant (lineup);
  GPtrArray *parents = g_ptr_array_new ();
  GPtrArray *partners = g_ptr_array_new ();
  GPtrArray *children = g_ptr_array_new ();
  GString *text = g_string_new (NULL);

  for (guint i = 0; i < place->recorded_parent_families->len; i++)
    {
      KaFamily *family = g_ptr_array_index (place->recorded_parent_families, i);
      collect (parents, family->partners, place, occupant);
    }
  for (guint i = 0; i < place->recorded_own_families->len; i++)
    {
      KaFamily *family = g_ptr_array_index (place->recorded_own_families, i);
      collect (partners, family->partners, place, occupant);
      collect (children, family->children, place, occupant);
    }

  append_people (text, "child of", parents);
  append_people (text, "partner of", partners);
  append_people (text, "parent of", children);
  if (text->len == 0)
    g_string_append (text, "The file gives this person no parents, partners or children.");
  else
    g_string_prepend (text, "This person's place in the tree: ");

  g_ptr_array_unref (parents);
  g_ptr_array_unref (partners);
  g_ptr_array_unref (children);
  return g_string_free (text, FALSE);
}

static char *
lineup_title (const KaLineup *lineup)
{
  KaPerson *place = lineup->place->person;
  KaPerson *chosen = ka_lineup_get_chosen (lineup);
  char *who = person_text (place);
  char *title;

  if (chosen == NULL)
    title = g_markup_printf_escaped (
      "<b>Uncertain</b> \u00b7 Which record is the person the tree calls %s?", who);
  else if (chosen == place)
    title = g_markup_printf_escaped (
      "<b>Decided</b> \u00b7 %s is the right record and stays in the tree.", who);
  else
    {
      char *other = person_text (chosen);
      title = g_markup_printf_escaped ("<b>Decided</b> \u00b7 %s takes the place of %s.",
                                       other, who);
      g_free (other);
    }
  g_free (who);
  return title;
}

/* Redraws everything after a line-up changed. The view follows the uncertain
 * place: if it was showing whoever stood there, it shows whoever does now. */
static void
lineup_changed (KaWindow *self, KaPerson *place, KaPerson *occupant_before, gboolean saved,
                GError *error)
{
  KaLineup *lineup = ka_lineups_for_place (self->lineups, place);
  KaPerson *occupant = lineup != NULL ? ka_lineup_get_occupant (lineup) : place;
  KaPerson *show = self->selected == occupant_before ? occupant : self->selected;

  if (!saved)
    report_unsaved (self, error);
  g_clear_error (&error);

  refresh_people (self);

  /* The buttons are replaced once the one that was pressed has finished
   * handling the press. Until then they describe a line-up that has changed,
   * so that comes before anything is drawn again. */
  gtk_widget_set_sensitive (self->lineups_box, FALSE);
  gtk_widget_set_sensitive (self->mark_button, FALSE);
  cancel_navigation (self);
  self->navigate_to = show;
  self->navigate_redraw = TRUE;
  self->navigate_id = g_idle_add_full (G_PRIORITY_HIGH_IDLE, navigate_idle, self, NULL);
  self->lineup_focus_place = place;
}

static void
on_mark_clicked (GtkButton *button, gpointer user_data)
{
  (void) button;
  KaWindow *self = user_data;
  KaPerson *person = self->selected;
  GError *error = NULL;

  if (person == NULL || self->lineups == NULL ||
      ka_lineups_for_place (self->lineups, person) != NULL)
    return;
  gboolean saved = ka_lineups_mark (self->lineups, person, &error);
  lineup_changed (self, person, person, saved, error);
}

/* What a button in a line-up acts on. The line-up is looked up again when the
 * button is pressed, in case it has changed since the button was made. */
typedef struct {
  KaWindow *self;
  KaPerson *place;
  KaLineupRecord *record;   /* compared, never read: it may no longer exist */
  guint index;
} CardAction;

static void
card_action_free (gpointer data, GClosure *closure)
{
  (void) closure;
  g_free (data);
}

static void
connect_action (GtkWidget *button, GCallback callback, KaWindow *self, KaLineup *lineup,
                guint index)
{
  CardAction *action = g_new0 (CardAction, 1);
  action->self = self;
  action->place = lineup->place->person;
  action->index = index;
  if (index < lineup->candidates->len)
    action->record = g_ptr_array_index (lineup->candidates, index);
  g_signal_connect_data (button, "clicked", callback, action, card_action_free, 0);
}

static KaLineup *
action_lineup (const CardAction *action, gboolean for_card)
{
  KaLineup *lineup = ka_lineups_for_place (action->self->lineups, action->place);
  if (lineup == NULL)
    return NULL;
  if (for_card && (action->index >= lineup->candidates->len ||
                   g_ptr_array_index (lineup->candidates, action->index) != action->record))
    return NULL;
  return lineup;
}

static void
on_choose_clicked (GtkButton *button, gpointer user_data)
{
  (void) button;
  CardAction *action = user_data;
  KaLineup *lineup = action_lineup (action, TRUE);
  GError *error = NULL;

  if (lineup == NULL)
    return;
  KaPerson *before = ka_lineup_get_occupant (lineup);
  gboolean saved = ka_lineups_choose (action->self->lineups, lineup, (int) action->index, &error);
  /* A new pick starts with the others folded away again. */
  g_hash_table_remove (action->self->reopened, action->place);
  lineup_changed (action->self, action->place, before, saved, error);
}

static void
on_remove_clicked (GtkButton *button, gpointer user_data)
{
  (void) button;
  CardAction *action = user_data;
  KaLineup *lineup = action_lineup (action, TRUE);
  GError *error = NULL;

  if (lineup == NULL)
    return;
  KaPerson *before = ka_lineup_get_occupant (lineup);
  if (lineup->chosen == (int) action->index)
    g_hash_table_remove (action->self->reopened, action->place);
  gboolean saved = ka_lineups_remove_candidate (action->self->lineups, lineup, action->index,
                                                &error);
  lineup_changed (action->self, action->place, before, saved, error);
}

static void
on_undo_clicked (GtkButton *button, gpointer user_data)
{
  (void) button;
  CardAction *action = user_data;
  KaLineup *lineup = action_lineup (action, FALSE);
  GError *error = NULL;

  if (lineup == NULL)
    return;
  KaPerson *before = ka_lineup_get_occupant (lineup);
  gboolean saved = ka_lineups_choose (action->self->lineups, lineup, -1, &error);
  g_hash_table_remove (action->self->reopened, action->place);
  lineup_changed (action->self, action->place, before, saved, error);
}

static void
on_discard_clicked (GtkButton *button, gpointer user_data)
{
  (void) button;
  CardAction *action = user_data;
  KaLineup *lineup = action_lineup (action, FALSE);
  GError *error = NULL;

  if (lineup == NULL)
    return;
  KaPerson *before = ka_lineup_get_occupant (lineup);
  gboolean saved = ka_lineups_discard (action->self->lineups, lineup, action->self->sources,
                                       &error);
  g_hash_table_remove (action->self->reopened, action->place);
  g_hash_table_remove (action->self->compared, action->place);
  lineup_changed (action->self, action->place, before, saved, error);
}

/* The relatives of one record in a line-up, shown from its card. Looking does
 * not open the record or touch the choice, so a record that was ruled out
 * can be checked against the one that was chosen from where the user is. */
typedef struct {
  KaWindow *self;
  KaPerson *place;
  KaLineupRecord *record;   /* compared, never read: it may no longer exist */
  guint index;
  GtkWidget *title;
  GtkWidget *note;
  GtkWidget *stack;
  GtkWidget *view;
  GtkTreeStore *store;
} Viewer;

static void
viewer_free (gpointer data)
{
  Viewer *viewer = data;
  g_clear_object (&viewer->store);
  g_free (viewer);
}

static void
on_viewer_show (GtkWidget *popover, gpointer user_data)
{
  (void) popover;
  Viewer *viewer = user_data;
  KaWindow *self = viewer->self;
  KaLineup *lineup = ka_lineups_for_place (self->lineups, viewer->place);
  GtkTreeView *view = GTK_TREE_VIEW (viewer->view);

  gtk_tree_view_set_model (view, NULL);
  gtk_tree_store_clear (viewer->store);
  if (lineup == NULL || viewer->index >= lineup->candidates->len ||
      g_ptr_array_index (lineup->candidates, viewer->index) != viewer->record ||
      viewer->record->person == NULL)
    return;

  KaPerson *person = viewer->record->person;
  KaPerson *occupant = ka_lineup_get_occupant (lineup);
  GPtrArray *relatives = ka_lineups_relatives (self->lineups, lineup, viewer->index);

  char *who = person_text (person);
  char *title = g_markup_printf_escaped ("<b>Relatives of %s</b>", who);
  gtk_label_set_markup (GTK_LABEL (viewer->title), title);
  g_free (title);
  g_free (who);

  /* With another record in the uncertain place, these two cards show what
   * the records had before the choice moved it. */
  const char *note = NULL;
  if (occupant != viewer->place && person == viewer->place)
    note = "As they were before this record was ruled out. The chosen record has them now.";
  else if (occupant != viewer->place && person == occupant)
    note = "This record\u2019s own relatives, without those it gained by being chosen.";
  gtk_label_set_text (GTK_LABEL (viewer->note), note != NULL ? note : "");
  gtk_widget_set_visible (viewer->note, note != NULL);

  fill_relatives_store (viewer->store, relatives);
  gtk_tree_view_set_model (view, GTK_TREE_MODEL (viewer->store));
  gtk_tree_view_expand_all (view);
  gtk_stack_set_visible_child_name (GTK_STACK (viewer->stack),
                                    relatives->len > 0 ? "list" : "empty");
  g_ptr_array_unref (relatives);
}

static GtkWidget *
build_viewer (KaWindow *self, KaLineup *lineup, guint index)
{
  Viewer *viewer = g_new0 (Viewer, 1);
  viewer->self = self;
  viewer->place = lineup->place->person;
  viewer->record = g_ptr_array_index (lineup->candidates, index);
  viewer->index = index;
  viewer->store = relatives_store_new ();

  GtkWidget *button = gtk_menu_button_new ();
  gtk_container_add (GTK_CONTAINER (button), gtk_label_new_with_mnemonic ("_Relatives"));
  gtk_widget_set_name (button, "candidate-relatives");
  g_object_set_data_full (G_OBJECT (button), "ka-viewer", viewer, viewer_free);

  viewer->title = left_label ();
  viewer->note = left_label ();
  gtk_widget_set_name (viewer->title, "relatives-title");
  gtk_widget_set_name (viewer->note, "relatives-note");
  gtk_label_set_max_width_chars (GTK_LABEL (viewer->note), 40);
  add_class (viewer->note, "dim-label");
  gtk_widget_set_no_show_all (viewer->note, TRUE);

  /* The same rows as the relatives panel, to read rather than to follow. */
  viewer->view = gtk_tree_view_new ();
  gtk_widget_set_name (viewer->view, "relatives-list");
  GtkTreeView *view = GTK_TREE_VIEW (viewer->view);
  add_person_column (view, KA_RELATIVES_NAME, KA_RELATIVES_YEAR, KA_RELATIVES_ID,
                     KA_RELATIVES_LABEL);
  gtk_tree_view_set_show_expanders (view, FALSE);
  gtk_tree_selection_set_mode (gtk_tree_view_get_selection (view), GTK_SELECTION_NONE);
  g_signal_connect (view, "test-collapse-row", G_CALLBACK (on_relatives_test_collapse), NULL);

  GtkWidget *scroller = gtk_scrolled_window_new (NULL, NULL);
  gtk_scrolled_window_set_policy (GTK_SCROLLED_WINDOW (scroller), GTK_POLICY_NEVER,
                                  GTK_POLICY_AUTOMATIC);
  gtk_scrolled_window_set_shadow_type (GTK_SCROLLED_WINDOW (scroller), GTK_SHADOW_IN);
  gtk_container_add (GTK_CONTAINER (scroller), viewer->view);

  viewer->stack = gtk_stack_new ();
  gtk_stack_add_named (GTK_STACK (viewer->stack), scroller, "list");
  gtk_stack_add_named (GTK_STACK (viewer->stack),
                       message_label ("No relatives are recorded for this record."), "empty");
  gtk_widget_set_size_request (viewer->stack, 320, 320);

  GtkWidget *box = gtk_box_new (GTK_ORIENTATION_VERTICAL, 6);
  g_object_set (box, "margin", 10, NULL);
  gtk_box_pack_start (GTK_BOX (box), viewer->title, FALSE, FALSE, 0);
  gtk_box_pack_start (GTK_BOX (box), viewer->note, FALSE, FALSE, 0);
  gtk_box_pack_start (GTK_BOX (box), viewer->stack, TRUE, TRUE, 0);
  gtk_widget_show_all (box);

  GtkWidget *popover = gtk_popover_new (button);
  gtk_widget_set_name (popover, "candidate-relatives-list");
  gtk_container_add (GTK_CONTAINER (popover), box);
  g_signal_connect (popover, "show", G_CALLBACK (on_viewer_show), viewer);
  gtk_menu_button_set_popover (GTK_MENU_BUTTON (button), popover);
  return button;
}

/* The marks on one card: for each source of the line-up, whether its year
 * fits the birth of the card's record. */
typedef struct {
  KaWindow *self;
  KaPerson *place;
  KaLineupRecord *record;   /* compared, never read: it may no longer exist */
  guint index;
  GtkWidget *box;
} Fits;

static void
on_fits_destroy (GtkWidget *box, gpointer user_data)
{
  (void) box;
  Fits *fits = user_data;
  g_ptr_array_remove (fits->self->fits, fits);
}

static void
fill_fits (Fits *fits)
{
  KaLineup *lineup = ka_lineups_for_place (fits->self->lineups, fits->place);
  GList *old = gtk_container_get_children (GTK_CONTAINER (fits->box));
  for (GList *l = old; l != NULL; l = l->next)
    gtk_widget_destroy (l->data);
  g_list_free (old);

  guint n = 0;
  if (lineup != NULL && fits->index < lineup->candidates->len &&
      g_ptr_array_index (lineup->candidates, fits->index) == fits->record)
    n = lineup->sources->len;

  char *born = n > 0 ? ka_lineup_get_birth (lineup, fits->index) : NULL;
  for (guint i = 0; i < n; i++)
    {
      const KaSource *source = g_ptr_array_index (lineup->sources, i);
      char *text = NULL;

      switch (ka_lineup_source_fits (lineup, fits->index, source->year))
        {
        case KA_FIT_YES:
          text = g_strdup_printf ("\u2713 %d fits: born %s", source->year, born);
          break;
        case KA_FIT_NO:
          text = g_strdup_printf ("\u2717 %d does not fit: born %s", source->year, born);
          break;
        case KA_FIT_MAYBE:
          text = g_strdup_printf ("? %d may fit: born %s", source->year, born);
          break;
        case KA_FIT_UNKNOWN:
          text = g_strdup_printf ("? %d cannot be checked: no birth year", source->year);
          break;
        }

      char *markup = g_markup_printf_escaped ("<small>%s</small>", text);
      char *about = g_strdup_printf ("%d \u00b7 %s", source->year, source->note);
      GtkWidget *label = gtk_label_new (NULL);
      gtk_label_set_markup (GTK_LABEL (label), markup);
      gtk_label_set_xalign (GTK_LABEL (label), 0.0f);
      gtk_label_set_line_wrap (GTK_LABEL (label), TRUE);
      gtk_label_set_max_width_chars (GTK_LABEL (label), 24);
      gtk_widget_set_name (label, "candidate-fit");
      gtk_widget_set_tooltip_text (label, about);
      gtk_box_pack_start (GTK_BOX (fits->box), label, FALSE, FALSE, 0);
      gtk_widget_show (label);
      g_free (about);
      g_free (markup);
      g_free (text);
    }
  g_free (born);
  gtk_widget_set_visible (fits->box, n > 0);
}

static void
refresh_fits (KaWindow *self)
{
  for (guint i = 0; i < self->fits->len; i++)
    fill_fits (g_ptr_array_index (self->fits, i));
  /* The cards have grown or shrunk where they stand, and the line-ups with
   * them. */
  if (self->fits->len > 0)
    fit_lineups_height (self, gtk_widget_get_allocated_width (self->lineups_box));
}

static GtkWidget *
build_fits (KaWindow *self, KaLineup *lineup, guint index)
{
  Fits *fits = g_new0 (Fits, 1);
  fits->self = self;
  fits->place = lineup->place->person;
  fits->record = g_ptr_array_index (lineup->candidates, index);
  fits->index = index;
  fits->box = gtk_box_new (GTK_ORIENTATION_VERTICAL, 0);
  gtk_widget_set_name (fits->box, "candidate-fits");
  /* A card with no marks is exactly as tall as it was without them. */
  gtk_widget_set_no_show_all (fits->box, TRUE);
  g_object_set_data_full (G_OBJECT (fits->box), "ka-fits", fits, g_free);
  g_ptr_array_add (self->fits, fits);
  g_signal_connect (fits->box, "destroy", G_CALLBACK (on_fits_destroy), fits);
  fill_fits (fits);
  return fits->box;
}

static GtkWidget *
card_label (const char *name, const char *markup, gboolean fact)
{
  GtkWidget *label = gtk_label_new (NULL);
  gtk_label_set_markup (GTK_LABEL (label), markup);
  gtk_label_set_xalign (GTK_LABEL (label), 0.0f);
  /* A long name is cut short rather than making every card wide. */
  gtk_label_set_ellipsize (GTK_LABEL (label), PANGO_ELLIPSIZE_END);
  gtk_label_set_max_width_chars (GTK_LABEL (label), 24);
  gtk_widget_set_name (label, name);
  if (fact)
    add_class (label, "ka-fact");
  return label;
}

/* One record in a line-up: its name, birth year and record ID, where it
 * stands, how many sources it has, whether the line-up's own sources fit
 * its birth, and the buttons to choose it or take it out. */
static GtkWidget *
build_card (KaWindow *self, KaLineup *lineup, guint index, GtkWidget **choose_button)
{
  KaLineupRecord *record = g_ptr_array_index (lineup->candidates, index);
  KaPerson *person = record->person;
  gboolean decided = ka_lineup_get_chosen (lineup) != NULL;
  gboolean chosen = decided && lineup->chosen == (int) index;
  const char *name = person != NULL ? person->name
                   : record->name != NULL ? record->name : "Unnamed person";
  const char *id = person != NULL ? person->id : record->id;
  char *year;

  if (person != NULL)
    {
      year = ka_person_lifespan (person);
      if (year == NULL)
        year = g_strdup ("no dates");
    }
  else
    {
      int born = ka_date_year (record->birth);
      year = born != 0 ? g_strdup_printf ("b. %d", born) : g_strdup ("no dates");
    }

  /* The name opens the record, except on the record's own page. */
  char *name_markup = person != NULL && person != self->selected
    ? g_markup_printf_escaped ("<b><a href=\"%s\">%s</a></b>", person->id, name)
    : g_markup_printf_escaped ("<b>%s</b>", name);
  char *year_markup = g_markup_escape_text (year, -1);
  char *id_markup = g_markup_printf_escaped ("<small>Record %s</small>", id);

  /* A record that is already this person's ancestor or descendant cannot be
   * this person. Its card stays, saying why, with nothing to choose. */
  char *obstacle = ka_lineup_get_obstacle (lineup, index);

  const char *status;
  if (person == NULL)
    status = lineup->chosen == (int) index ? "Chosen, but no longer in this tree"
                                           : "No longer in this tree";
  else if (obstacle != NULL)
    status = "\u2717 Cannot be this person";
  else if (chosen)
    status = "\u2713 Chosen";
  else if (decided)
    status = "\u2717 Ruled out";
  else if (person == lineup->place->person)
    status = "In the tree now";
  else
    status = "Possible match";
  char *status_markup = g_markup_printf_escaped ("<small><b>%s</b></small>", status);

  GtkWidget *name_label = card_label ("candidate-name", name_markup, TRUE);
  GtkWidget *status_label = card_label ("candidate-status", status_markup, FALSE);
  gtk_label_set_track_visited_links (GTK_LABEL (name_label), FALSE);
  gtk_widget_set_tooltip_text (name_label, name);
  g_signal_connect (name_label, "activate-link", G_CALLBACK (on_namesake_link), self);

  GtkWidget *buttons = gtk_box_new (GTK_ORIENTATION_HORIZONTAL, 6);
  gtk_widget_set_margin_top (buttons, 4);
  if (person != NULL && !chosen && obstacle == NULL)
    {
      GtkWidget *choose = gtk_button_new_with_mnemonic ("_Choose");
      gtk_widget_set_name (choose, "candidate-choose");
      gtk_widget_set_tooltip_text (choose, decided
                                   ? "Put this record in the uncertain person's place instead"
                                   : "Put this record in the uncertain person's place in "
                                     "the tree");
      connect_action (choose, G_CALLBACK (on_choose_clicked), self, lineup, index);
      gtk_box_pack_start (GTK_BOX (buttons), choose, FALSE, FALSE, 0);
      if (*choose_button == NULL)
        *choose_button = choose;
    }
  if (person != NULL)
    gtk_box_pack_start (GTK_BOX (buttons), build_viewer (self, lineup, index), FALSE, FALSE, 0);

  /* Taking a card out is the small cross in its corner, out of the way of
   * the buttons that are pressed more often. */
  GtkWidget *remove = gtk_button_new_with_label ("\u2715");
  gtk_widget_set_name (remove, "candidate-remove");
  gtk_widget_set_tooltip_text (remove, "Take this record out of the line-up");
  atk_object_set_name (gtk_widget_get_accessible (remove), "Remove from the line-up");
  gtk_button_set_relief (GTK_BUTTON (remove), GTK_RELIEF_NONE);
  gtk_widget_set_valign (remove, GTK_ALIGN_START);
  connect_action (remove, G_CALLBACK (on_remove_clicked), self, lineup, index);

  GtkWidget *top = gtk_box_new (GTK_ORIENTATION_HORIZONTAL, 4);
  gtk_box_pack_start (GTK_BOX (top), name_label, TRUE, TRUE, 0);
  gtk_box_pack_end (GTK_BOX (top), remove, FALSE, FALSE, 0);

  /* How many sources the record has goes beside its year and ID, where it
   * can be read across the cards without making them any taller or wider. */
  GtkWidget *facts = gtk_box_new (GTK_ORIENTATION_VERTICAL, 2);
  gtk_box_pack_start (GTK_BOX (facts), card_label ("candidate-year", year_markup, TRUE),
                      FALSE, FALSE, 0);
  gtk_box_pack_start (GTK_BOX (facts), card_label ("candidate-record", id_markup, TRUE),
                      FALSE, FALSE, 0);
  GtkWidget *middle = gtk_box_new (GTK_ORIENTATION_HORIZONTAL, 6);
  gtk_box_pack_start (GTK_BOX (middle), facts, TRUE, TRUE, 0);
  if (person != NULL)
    {
      GtkWidget *sources = build_sourcer (self, SOURCER_CARD, person, NULL);
      gtk_widget_set_valign (sources, GTK_ALIGN_CENTER);
      gtk_box_pack_end (GTK_BOX (middle), sources, FALSE, FALSE, 0);
    }

  GtkWidget *box = gtk_box_new (GTK_ORIENTATION_VERTICAL, 2);
  gtk_box_pack_start (GTK_BOX (box), top, FALSE, FALSE, 0);
  gtk_box_pack_start (GTK_BOX (box), middle, FALSE, FALSE, 0);
  gtk_box_pack_start (GTK_BOX (box), status_label, FALSE, FALSE, 0);
  if (obstacle != NULL)
    {
      char *relation = g_utf8_strdown (obstacle, -1);
      char *reason = g_markup_printf_escaped (
        "<small>Already this person\u2019s %s in the tree.</small>", relation);
      GtkWidget *reason_label = card_label ("candidate-reason", reason, FALSE);
      gtk_label_set_ellipsize (GTK_LABEL (reason_label), PANGO_ELLIPSIZE_NONE);
      gtk_label_set_line_wrap (GTK_LABEL (reason_label), TRUE);
      gtk_box_pack_start (GTK_BOX (box), reason_label, FALSE, FALSE, 0);
      g_free (reason);
      g_free (relation);
    }
  gtk_box_pack_start (GTK_BOX (box), build_fits (self, lineup, index), FALSE, FALSE, 0);
  /* At the foot of the card, so that the buttons of cards with more or less
   * to say are level with each other. */
  gtk_box_pack_end (GTK_BOX (box), buttons, FALSE, FALSE, 0);
  gtk_widget_set_size_request (box, 150, -1);

  char *card_name = g_strdup_printf ("candidate-%s", id);
  gtk_widget_set_name (box, card_name);
  add_class (box, "ka-card");
  if (chosen)
    add_class (box, "chosen");
  else if (decided || person == NULL || obstacle != NULL)
    add_class (box, "ruled-out");

  g_free (obstacle);
  g_free (card_name);
  g_free (status_markup);
  g_free (id_markup);
  g_free (year_markup);
  g_free (name_markup);
  g_free (year);
  return box;
}

/* The list behind "Add a Record": everyone in the tree who is not in the
 * line-up yet, narrowed by a search. */
typedef struct {
  KaWindow *self;
  KaPerson *place;
  GtkWidget *popover;
  GtkWidget *entry;
  GtkWidget *view;
  GtkTreeModel *filter;
  char **terms;
} Adder;

static void
adder_free (gpointer data)
{
  Adder *adder = data;
  g_clear_object (&adder->filter);
  g_strfreev (adder->terms);
  g_free (adder);
}

static gboolean
adder_row_visible (GtkTreeModel *model, GtkTreeIter *iter, gpointer user_data)
{
  Adder *adder = user_data;
  KaLineup *lineup = ka_lineups_for_place (adder->self->lineups, adder->place);
  KaPerson *person = NULL;

  gtk_tree_model_get (model, iter, KA_PEOPLE_PERSON, &person, -1);
  if (person == NULL || lineup == NULL || ka_lineup_has_candidate (lineup, person))
    return FALSE;
  return row_matches (model, iter, adder->terms);
}

static void
adder_add (Adder *adder, GtkTreePath *path)
{
  KaWindow *self = adder->self;
  KaLineup *lineup = ka_lineups_for_place (self->lineups, adder->place);
  GtkTreeIter iter;
  KaPerson *person = NULL;
  GError *error = NULL;

  if (lineup == NULL || adder->filter == NULL ||
      !gtk_tree_model_get_iter (adder->filter, &iter, path))
    return;
  gtk_tree_model_get (adder->filter, &iter, KA_PEOPLE_PERSON, &person, -1);
  if (person == NULL)
    return;

  KaPerson *before = ka_lineup_get_occupant (lineup);
  gboolean saved = ka_lineups_add_candidate (self->lineups, lineup, person, &error);
  gtk_popover_popdown (GTK_POPOVER (adder->popover));
  lineup_changed (self, adder->place, before, saved, error);
}

static void
on_adder_show (GtkWidget *popover, gpointer user_data)
{
  (void) popover;
  Adder *adder = user_data;

  g_clear_object (&adder->filter);
  g_clear_pointer (&adder->terms, g_strfreev);
  gtk_entry_set_text (GTK_ENTRY (adder->entry), "");
  if (adder->self->people_store == NULL)
    return;

  adder->filter = gtk_tree_model_filter_new (GTK_TREE_MODEL (adder->self->people_store), NULL);
  gtk_tree_model_filter_set_visible_func (GTK_TREE_MODEL_FILTER (adder->filter),
                                          adder_row_visible, adder, NULL);
  gtk_tree_view_set_model (GTK_TREE_VIEW (adder->view), adder->filter);
  gtk_widget_grab_focus (adder->entry);
}

static void
on_adder_closed (GtkPopover *popover, gpointer user_data)
{
  (void) popover;
  Adder *adder = user_data;
  gtk_tree_view_set_model (GTK_TREE_VIEW (adder->view), NULL);
  g_clear_object (&adder->filter);
}

static void
on_adder_search_changed (GtkSearchEntry *entry, gpointer user_data)
{
  Adder *adder = user_data;
  g_strfreev (adder->terms);
  adder->terms = search_terms (gtk_entry_get_text (GTK_ENTRY (entry)));
  if (adder->filter != NULL)
    gtk_tree_model_filter_refilter (GTK_TREE_MODEL_FILTER (adder->filter));
}

/* Moves the keyboard from the search box to the first record listed. */
static gboolean
adder_focus_list (Adder *adder)
{
  GtkTreeIter iter;
  if (adder->filter == NULL || !gtk_tree_model_get_iter_first (adder->filter, &iter))
    return FALSE;

  GtkTreePath *path = gtk_tree_model_get_path (adder->filter, &iter);
  gtk_tree_view_set_cursor (GTK_TREE_VIEW (adder->view), path, NULL, FALSE);
  gtk_tree_path_free (path);
  gtk_widget_grab_focus (adder->view);
  return TRUE;
}

/* Enter adds the record when the search has narrowed the list to one. */
static void
on_adder_search_activate (GtkEntry *entry, gpointer user_data)
{
  Adder *adder = user_data;
  on_adder_search_changed (GTK_SEARCH_ENTRY (entry), adder);

  if (adder->filter != NULL && gtk_tree_model_iter_n_children (adder->filter, NULL) == 1)
    {
      GtkTreePath *first = gtk_tree_path_new_first ();
      adder_add (adder, first);
      gtk_tree_path_free (first);
    }
  else
    adder_focus_list (adder);
}

static gboolean
on_adder_search_key_press (GtkWidget *widget, GdkEventKey *event, gpointer user_data)
{
  if (event->keyval != GDK_KEY_Down && event->keyval != GDK_KEY_KP_Down)
    return FALSE;
  on_adder_search_changed (GTK_SEARCH_ENTRY (widget), user_data);
  adder_focus_list (user_data);
  return TRUE;
}

static void
on_adder_row_activated (GtkTreeView *view, GtkTreePath *path, GtkTreeViewColumn *column,
                        gpointer user_data)
{
  (void) view;
  (void) column;
  adder_add (user_data, path);
}

static GtkWidget *
build_adder (KaWindow *self, KaLineup *lineup)
{
  Adder *adder = g_new0 (Adder, 1);
  adder->self = self;
  adder->place = lineup->place->person;

  GtkWidget *button = gtk_menu_button_new ();
  GtkWidget *label = gtk_label_new_with_mnemonic ("_Add a Record\u2026");
  gtk_container_add (GTK_CONTAINER (button), label);
  gtk_widget_set_name (button, "lineup-add");
  g_object_set_data_full (G_OBJECT (button), "ka-adder", adder, adder_free);

  adder->entry = gtk_search_entry_new ();
  gtk_entry_set_placeholder_text (GTK_ENTRY (adder->entry), "Search by name, year or ID");
  g_signal_connect (adder->entry, "search-changed", G_CALLBACK (on_adder_search_changed), adder);
  g_signal_connect (adder->entry, "activate", G_CALLBACK (on_adder_search_activate), adder);
  g_signal_connect (adder->entry, "key-press-event", G_CALLBACK (on_adder_search_key_press),
                    adder);

  adder->view = gtk_tree_view_new ();
  add_person_column (GTK_TREE_VIEW (adder->view), KA_PEOPLE_NAME, KA_PEOPLE_YEAR, KA_PEOPLE_ID,
                     -1);
  gtk_tree_view_set_activate_on_single_click (GTK_TREE_VIEW (adder->view), TRUE);
  g_signal_connect (adder->view, "row-activated", G_CALLBACK (on_adder_row_activated), adder);

  GtkWidget *scroller = gtk_scrolled_window_new (NULL, NULL);
  gtk_scrolled_window_set_policy (GTK_SCROLLED_WINDOW (scroller), GTK_POLICY_NEVER,
                                  GTK_POLICY_AUTOMATIC);
  gtk_scrolled_window_set_shadow_type (GTK_SCROLLED_WINDOW (scroller), GTK_SHADOW_IN);
  gtk_widget_set_size_request (scroller, 320, 240);
  gtk_container_add (GTK_CONTAINER (scroller), adder->view);

  GtkWidget *box = gtk_box_new (GTK_ORIENTATION_VERTICAL, 8);
  g_object_set (box, "margin", 10, NULL);
  gtk_box_pack_start (GTK_BOX (box), adder->entry, FALSE, FALSE, 0);
  gtk_box_pack_start (GTK_BOX (box), scroller, TRUE, TRUE, 0);
  gtk_widget_show_all (box);

  adder->popover = gtk_popover_new (button);
  gtk_container_add (GTK_CONTAINER (adder->popover), box);
  g_signal_connect (adder->popover, "show", G_CALLBACK (on_adder_show), adder);
  g_signal_connect (adder->popover, "closed", G_CALLBACK (on_adder_closed), adder);
  gtk_menu_button_set_popover (GTK_MENU_BUTTON (button), adder->popover);
  return button;
}

/* Once a record is chosen, the cards that were not are folded into one line
 * that names them, so that the choice is what shows. A click on the line
 * puts the cards back beside the chosen one, and another folds them again. */
typedef struct {
  KaWindow *self;
  KaPerson *place;
  GtkWidget *label;
  GPtrArray *cards;   /* GtkWidget*, owned by the line-up */
  char *names;
} Fold;

static void
fold_free (gpointer data)
{
  Fold *fold = data;
  g_ptr_array_unref (fold->cards);
  g_free (fold->names);
  g_free (fold);
}

static void
fold_update (Fold *fold)
{
  gboolean open = g_hash_table_contains (fold->self->reopened, fold->place);
  char *text = g_strdup_printf ("%s Ruled out: %s", open ? "\u25be" : "\u25b8", fold->names);

  gtk_label_set_text (GTK_LABEL (fold->label), text);
  for (guint i = 0; i < fold->cards->len; i++)
    gtk_widget_set_visible (g_ptr_array_index (fold->cards, i), open);
  g_free (text);
}

static void
on_fold_clicked (GtkButton *button, gpointer user_data)
{
  Fold *fold = user_data;

  if (!g_hash_table_remove (fold->self->reopened, fold->place))
    g_hash_table_add (fold->self->reopened, fold->place);
  fold_update (fold);
  gtk_widget_set_tooltip_text (GTK_WIDGET (button),
                               g_hash_table_contains (fold->self->reopened, fold->place)
                               ? "Fold these cards away again" : "Show these cards again");
}

/* "Ada Moss b. 1904 (I5)", or the name and ID a record had when it was last
 * in the tree. */
static char *
record_text (const KaLineupRecord *record)
{
  if (record->person != NULL)
    return person_text (record->person);
  return g_strdup_printf ("%s (%s)", record->name != NULL ? record->name : "Unnamed person",
                          record->id);
}

static GtkWidget *
build_fold (KaWindow *self, KaLineup *lineup, GPtrArray *cards)
{
  Fold *fold = g_new0 (Fold, 1);
  GString *names = g_string_new (NULL);
  guint n = 0, total = cards->len;

  /* Name the first few; a long line is cut short at its end. */
  for (guint i = 0; i < lineup->candidates->len; i++)
    {
      if (lineup->chosen == (int) i)
        continue;
      n++;
      if (n > MAX_PLACE_NAMES && total > MAX_PLACE_NAMES + 1)
        continue;
      char *who = record_text (g_ptr_array_index (lineup->candidates, i));
      g_string_append_printf (names, "%s%s", n == 1 ? "" : n == total ? " and " : ", ", who);
      g_free (who);
    }
  if (total > MAX_PLACE_NAMES + 1)
    g_string_append_printf (names, " and %u more", total - MAX_PLACE_NAMES);

  fold->self = self;
  fold->place = lineup->place->person;
  fold->cards = g_ptr_array_ref (cards);
  fold->names = g_string_free (names, FALSE);
  fold->label = gtk_label_new (NULL);
  gtk_label_set_xalign (GTK_LABEL (fold->label), 0.0f);
  gtk_label_set_ellipsize (GTK_LABEL (fold->label), PANGO_ELLIPSIZE_END);

  GtkWidget *button = gtk_button_new ();
  gtk_container_add (GTK_CONTAINER (button), fold->label);
  gtk_widget_set_name (button, "lineup-ruled-out");
  gtk_button_set_relief (GTK_BUTTON (button), GTK_RELIEF_NONE);
  gtk_widget_set_tooltip_text (button, g_hash_table_contains (self->reopened, fold->place)
                                       ? "Fold these cards away again"
                                       : "Show these cards again");
  g_object_set_data_full (G_OBJECT (button), "ka-fold", fold, fold_free);
  g_signal_connect (button, "clicked", G_CALLBACK (on_fold_clicked), fold);

  /* The cards are shown and hidden by the line alone. */
  for (guint i = 0; i < cards->len; i++)
    gtk_widget_set_no_show_all (g_ptr_array_index (cards, i), TRUE);
  fold_update (fold);
  return button;
}

/* ---- comparing two records --------------------------------------------- */

/* Two records of a line-up set side by side in a window of their own: the
 * parents and siblings of each, and the events of each life. A row holds
 * what the two have in common; what only one of them has is a row with
 * nothing beside it, marked as a difference. Each record is shown with the
 * household it has in its own right, so the comparison reads the same
 * whatever has been chosen, and looking changes nothing.
 *
 * Under those are the sources of each record, every one in the column of
 * the record it is attached to and in a row to itself: a source of one
 * namesake is never read as the other's, or as a match for one of hers. */
typedef struct _Comparer {
  KaWindow *self;
  KaPerson *place;       /* the uncertain person of the line-up */
  KaPerson *sides[2];    /* the records compared */
  GtkWidget *dialog;
  GtkWidget *pickers[2];
  GtkWidget *headings[2];
  GtkWidget *apart;      /* in a line, what tells the two apart */
  GtkWidget *note;
  GtkWidget *summary;
  GtkWidget *view;
  GtkTreeStore *store;
  gboolean filling;
  KaPerson *pressed;     /* the relative the mouse went down on */
} Comparer;

#define NOTHING "\u2014"

/* The records of a line-up that can be compared: the ones still in the
 * tree (KaPerson*). Free with g_ptr_array_unref. */
static GPtrArray *
comparable_records (const KaLineup *lineup)
{
  GPtrArray *people = g_ptr_array_new ();
  for (guint i = 0; i < lineup->candidates->len; i++)
    {
      KaPerson *person = ((KaLineupRecord *) g_ptr_array_index (lineup->candidates, i))->person;
      if (person != NULL)
        g_ptr_array_add (people, person);
    }
  return people;
}

static char *
match_text (const KaCompareRow *row, KaPerson *const *sides)
{
  gboolean relative = row->section != KA_SECTION_EVENTS;

  switch (row->match)
    {
    case KA_MATCH_SAME:
      return g_strdup (relative ? "= Same record" : "= Same");
    case KA_MATCH_EACH_OTHER:
      return g_strdup ("= Each other");
    case KA_MATCH_CLOSE:
      return g_strdup (relative ? "\u2248 Same name" : "\u2248 Same year");
    case KA_MATCH_DIFFERENT:
      return g_strdup ("\u2260 Different");
    case KA_MATCH_ONLY_FIRST:
      return g_strdup_printf ("\u2260 Only %s", sides[0]->id);
    case KA_MATCH_ONLY_SECOND:
      return g_strdup_printf ("\u2260 Only %s", sides[1]->id);
    case KA_MATCH_APART:
      return g_strdup_printf ("Attached to %s", sides[row->sides[0].text != NULL ? 0 : 1]->id);
    }
  return NULL;
}

/* A source in full, for a row that has room for one line of its note. */
static char *
source_tooltip (const KaCompareRow *row, KaPerson *const *sides)
{
  int side = row->sides[0].text != NULL ? 0 : 1;
  char *who = person_text (sides[side]);
  char *markup = g_markup_printf_escaped ("%d \u00b7 %s\nAttached to %s%s", row->year,
                                          row->sides[side].text, who,
                                          row->from_lineup ? " \u00b7 from the line-up" : "");
  g_free (who);
  return markup;
}

static char *
comparison_summary (GPtrArray *rows)
{
  guint different = 0, close = 0, same = 0;

  /* Sources are listed, not compared: they count for nothing here. */
  for (guint i = 0; i < rows->len; i++)
    {
      KaMatch match = ((KaCompareRow *) g_ptr_array_index (rows, i))->match;
      if (ka_match_is_difference (match))
        different++;
      else if (match == KA_MATCH_CLOSE)
        close++;
      else if (match != KA_MATCH_APART)
        same++;
    }
  if (different + close + same == 0)
    return g_strdup ("Nothing is recorded of either record\u2019s parents, siblings or life "
                     "events.");

  GString *text = g_string_new (NULL);
  if (different == 0)
    g_string_append (text, "No differences");
  else
    g_string_append_printf (text, "%u difference%s", different, different == 1 ? "" : "s");
  if (close > 0)
    g_string_append_printf (text, " \u00b7 %u close match%s", close, close == 1 ? "" : "es");
  if (same > 0)
    g_string_append_printf (text, " \u00b7 %u the same", same);
  return g_string_free (text, FALSE);
}

/* One record's half of a row: a relative as the relatives panel lists them,
 * or what is recorded of a life event with which event it is underneath, or
 * the year of a source with its note underneath. A source is on one side
 * only, and the other is left blank: no dash, which would say that the
 * other record lacks something. */
static void
set_comparison_side (GtkTreeStore *store, GtkTreeIter *iter, int side, const KaCompareRow *row)
{
  const KaCompareSide *half = &row->sides[side];
  int first = side == 0 ? KA_COMPARISON_FIRST_NAME : KA_COMPARISON_SECOND_NAME;

  if (row->section == KA_SECTION_SOURCES)
    {
      char *year = half->text != NULL ? g_strdup_printf ("%d", row->year) : g_strdup ("");
      gtk_tree_store_set (store, iter, first, year, first + 3, half->text, -1);
      g_free (year);
      return;
    }

  char *year = half->person != NULL ? year_text (half->person) : NULL;
  gtk_tree_store_set (store, iter,
                      first, half->person != NULL ? half->person->name
                             : half->text != NULL ? half->text : NOTHING,
                      first + 1, year,
                      first + 2, half->person != NULL ? half->person->id : NULL,
                      first + 3, half->person != NULL ? half->text : row->detail,
                      -1);
  g_free (year);
}

static void
comparer_fill (Comparer *comparer)
{
  KaWindow *self = comparer->self;
  KaLineup *lineup = ka_lineups_for_place (self->lineups, comparer->place);
  GtkTreeView *view = GTK_TREE_VIEW (comparer->view);
  GtkTreeStore *store = comparer->store;
  int at[2] = { -1, -1 };

  for (guint i = 0; lineup != NULL && i < lineup->candidates->len; i++)
    {
      KaPerson *person = ((KaLineupRecord *) g_ptr_array_index (lineup->candidates, i))->person;
      for (int side = 0; side < 2; side++)
        if (person != NULL && person == comparer->sides[side])
          at[side] = (int) i;
    }

  gtk_tree_view_set_model (view, NULL);
  gtk_tree_store_clear (store);
  GPtrArray *rows = at[0] >= 0 && at[1] >= 0
    ? ka_lineups_compare (self->lineups, self->sources, lineup, (guint) at[0], (guint) at[1])
    : NULL;
  if (rows == NULL)
    return;

  comparer->filling = TRUE;
  for (int side = 0; side < 2; side++)
    {
      char *who = person_text (comparer->sides[side]);
      gtk_label_set_text (GTK_LABEL (comparer->headings[side]), who);
      gtk_widget_set_tooltip_text (comparer->headings[side], who);
      gtk_combo_box_set_active_id (GTK_COMBO_BOX (comparer->pickers[side]),
                                   comparer->sides[side]->id);
      g_free (who);
    }
  comparer->filling = FALSE;

  for (int section = 0; section < KA_N_SECTIONS; section++)
    {
      GtkTreeIter heading, iter;
      gboolean any = FALSE;

      gtk_tree_store_insert_with_values (store, &heading, NULL, -1,
                                         KA_COMPARISON_FIRST_DETAIL, ka_section_title (section),
                                         -1);
      for (guint i = 0; i < rows->len; i++)
        {
          const KaCompareRow *row = g_ptr_array_index (rows, i);
          if ((int) row->section != section)
            continue;

          char *result = match_text (row, comparer->sides);
          char *tooltip = row->section == KA_SECTION_SOURCES
            ? source_tooltip (row, comparer->sides) : NULL;
          gtk_tree_store_insert_with_values (store, &iter, &heading, -1,
                                             KA_COMPARISON_RESULT, result,
                                             KA_COMPARISON_DIFFERENT,
                                             ka_match_is_difference (row->match),
                                             KA_COMPARISON_TOOLTIP, tooltip,
                                             -1);
          set_comparison_side (store, &iter, 0, row);
          set_comparison_side (store, &iter, 1, row);
          g_free (tooltip);
          g_free (result);
          any = TRUE;
        }
      /* A section with nothing in it says so, rather than going missing. */
      if (!any)
        gtk_tree_store_insert_with_values (store, NULL, &heading, -1,
                                           KA_COMPARISON_FIRST_NAME, NOTHING,
                                           KA_COMPARISON_SECOND_NAME, NOTHING,
                                           KA_COMPARISON_RESULT, "None for either",
                                           -1);
    }

  /* Another record in the uncertain place has changed who the parents and
   * siblings of these two are in the tree; here they are as they were. */
  KaPerson *occupant = ka_lineup_get_occupant (lineup);
  gboolean moved = FALSE;
  for (int side = 0; side < 2; side++)
    moved |= occupant != comparer->place && (comparer->sides[side] == comparer->place ||
                                             comparer->sides[side] == occupant);
  gtk_widget_set_visible (comparer->note, moved);

  char *summary = comparison_summary (rows);
  gtk_label_set_text (GTK_LABEL (comparer->summary), summary);
  g_free (summary);

  /* It is kept to its line; what does not fit is in the tooltip. */
  char *apart = ka_compare_tells_apart (comparer->sides[0], comparer->sides[1], rows);
  gtk_label_set_text (GTK_LABEL (comparer->apart), apart);
  gtk_widget_set_tooltip_text (comparer->apart, apart);
  g_free (apart);

  gtk_tree_view_set_model (view, GTK_TREE_MODEL (store));
  gtk_tree_view_expand_all (view);
  g_ptr_array_unref (rows);
}

/* The two records are the ones the line-up is compared on next time, so
 * that following a relative into the tree and coming back picks up where
 * the comparison was. */
static void
remember_compared (Comparer *comparer)
{
  KaPerson **pair = g_new (KaPerson *, 2);
  pair[0] = comparer->sides[0];
  pair[1] = comparer->sides[1];
  g_hash_table_insert (comparer->self->compared, comparer->place, pair);
}

/* Picking the record that is already on the other side swaps the two. */
static void
on_comparer_picked (GtkComboBox *picker, gpointer user_data)
{
  Comparer *comparer = user_data;
  int side = GTK_WIDGET (picker) == comparer->pickers[0] ? 0 : 1;
  const char *id = gtk_combo_box_get_active_id (picker);
  KaPerson *person = id != NULL && comparer->self->tree != NULL
    ? ka_tree_find (comparer->self->tree, id) : NULL;

  if (comparer->filling || person == NULL || person == comparer->sides[side])
    return;
  if (person == comparer->sides[1 - side])
    comparer->sides[1 - side] = comparer->sides[side];
  comparer->sides[side] = person;
  remember_compared (comparer);
  comparer_fill (comparer);
}

/* The parent or sibling in one record's column of a row, or NULL: for the
 * column at the end, and for a row that is not about a relative. */
static KaPerson *
comparison_relative (Comparer *comparer, GtkTreePath *path, GtkTreeViewColumn *column)
{
  GtkTreeView *view = GTK_TREE_VIEW (comparer->view);
  GtkTreeModel *model = GTK_TREE_MODEL (comparer->store);
  int id_column = column == NULL ? -1
                : column == gtk_tree_view_get_column (view, 0) ? KA_COMPARISON_FIRST_ID
                : column == gtk_tree_view_get_column (view, 1) ? KA_COMPARISON_SECOND_ID : -1;
  GtkTreeIter iter;
  char *id = NULL;

  if (id_column < 0 || path == NULL || comparer->self->tree == NULL ||
      !gtk_tree_model_get_iter (model, &iter, path))
    return NULL;
  gtk_tree_model_get (model, &iter, id_column, &id, -1);
  KaPerson *person = id != NULL ? ka_tree_find (comparer->self->tree, id) : NULL;
  g_free (id);
  return person;
}

/* The relative under the pointer, at a position among the rows. */
static KaPerson *
comparison_relative_at (Comparer *comparer, int x, int y)
{
  GtkTreePath *path = NULL;
  GtkTreeViewColumn *column = NULL;
  KaPerson *person = NULL;

  if (gtk_tree_view_get_path_at_pos (GTK_TREE_VIEW (comparer->view), x, y, &path, &column,
                                     NULL, NULL))
    person = comparison_relative (comparer, path, column);
  g_clear_pointer (&path, gtk_tree_path_free);
  return person;
}

/* Opens a relative in the tree. The comparison is put away as that is
 * done, and comes back on the same two records when it is asked for. */
static void
comparison_follow (Comparer *comparer, KaPerson *person)
{
  navigate_later (comparer->self, person);
}

/* Enter or Space on a relative. Mouse clicks are handled below instead, as
 * they are in the relatives panel. */
static void
on_comparison_row_activated (GtkTreeView *view, GtkTreePath *path, GtkTreeViewColumn *column,
                             gpointer user_data)
{
  (void) view;
  Comparer *comparer = user_data;
  GdkEvent *event = gtk_get_current_event ();
  gboolean from_mouse = event != NULL && (event->type == GDK_BUTTON_PRESS ||
                                          event->type == GDK_2BUTTON_PRESS ||
                                          event->type == GDK_3BUTTON_PRESS ||
                                          event->type == GDK_BUTTON_RELEASE);
  g_clear_pointer (&event, gdk_event_free);
  if (from_mouse)
    return;

  KaPerson *person = comparison_relative (comparer, path, column);
  if (person != NULL)
    comparison_follow (comparer, person);
}

static gboolean
on_comparison_button_press (GtkWidget *widget, GdkEventButton *event, gpointer user_data)
{
  Comparer *comparer = user_data;

  if (event->button != GDK_BUTTON_PRIMARY ||
      event->window != gtk_tree_view_get_bin_window (GTK_TREE_VIEW (widget)))
    return FALSE;

  /* One double-click opens one person. */
  comparer->pressed = event->type == GDK_BUTTON_PRESS
    ? comparison_relative_at (comparer, (int) event->x, (int) event->y) : NULL;
  return FALSE;
}

static gboolean
on_comparison_button_release (GtkWidget *widget, GdkEventButton *event, gpointer user_data)
{
  Comparer *comparer = user_data;

  if (event->button != GDK_BUTTON_PRIMARY ||
      event->window != gtk_tree_view_get_bin_window (GTK_TREE_VIEW (widget)))
    return FALSE;

  KaPerson *pressed = comparer->pressed;
  comparer->pressed = NULL;
  if (pressed != NULL &&
      pressed == comparison_relative_at (comparer, (int) event->x, (int) event->y))
    comparison_follow (comparer, pressed);
  return FALSE;
}

/* The pointer shows which cells can be followed: the people, not the dates
 * or the sources. */
static gboolean
on_comparison_motion (GtkWidget *widget, GdkEventMotion *event, gpointer user_data)
{
  Comparer *comparer = user_data;
  GdkWindow *rows = gtk_tree_view_get_bin_window (GTK_TREE_VIEW (widget));

  if (event->window != rows)
    return FALSE;

  GdkCursor *cursor = comparison_relative_at (comparer, (int) event->x, (int) event->y) != NULL
    ? gdk_cursor_new_from_name (gdk_window_get_display (rows), "pointer") : NULL;
  gdk_window_set_cursor (rows, cursor);
  g_clear_object (&cursor);
  return FALSE;
}

/* Pointing at a relative says that a click opens them; pointing at a
 * source shows it in full. */
static gboolean
on_comparison_query_tooltip (GtkWidget *widget, int x, int y, gboolean keyboard,
                             GtkTooltip *tooltip, gpointer user_data)
{
  Comparer *comparer = user_data;
  GtkTreeView *view = GTK_TREE_VIEW (widget);
  GtkTreeModel *model;
  GtkTreePath *path = NULL;
  GtkTreeViewColumn *column = NULL;
  GtkTreeIter iter;
  gboolean shown = FALSE;

  if (!gtk_tree_view_get_tooltip_context (view, &x, &y, keyboard, &model, &path, &iter))
    return FALSE;
  if (keyboard)
    gtk_tree_view_get_cursor (view, NULL, &column);
  else
    gtk_tree_view_get_path_at_pos (view, x, y, NULL, &column, NULL, NULL);

  KaPerson *person = comparison_relative (comparer, path, column);
  char *source = NULL;
  gtk_tree_model_get (model, &iter, KA_COMPARISON_TOOLTIP, &source, -1);
  if (person != NULL)
    {
      char *who = person_text (person);
      char *text = g_strdup_printf ("Open %s in the tree", who);
      gtk_tooltip_set_text (tooltip, text);
      gtk_tree_view_set_tooltip_cell (view, tooltip, path, column, NULL);
      shown = TRUE;
      g_free (text);
      g_free (who);
    }
  else if (source != NULL)
    {
      gtk_tooltip_set_markup (tooltip, source);
      gtk_tree_view_set_tooltip_row (view, tooltip, path);
      shown = TRUE;
    }
  g_free (source);
  gtk_tree_path_free (path);
  return shown;
}

static void
on_comparer_destroy (GtkWidget *dialog, gpointer user_data)
{
  (void) dialog;
  Comparer *comparer = user_data;
  if (comparer->self->comparer == comparer)
    comparer->self->comparer = NULL;
  g_clear_object (&comparer->store);
  g_free (comparer);
}

static void
close_comparison (KaWindow *self)
{
  if (self->comparer != NULL)
    gtk_widget_destroy (self->comparer->dialog);
}

static void
embolden_difference (GtkTreeViewColumn *column, GtkCellRenderer *cell, GtkTreeModel *model,
                     GtkTreeIter *iter, gpointer user_data)
{
  (void) column;
  (void) user_data;
  gboolean different = FALSE;

  gtk_tree_model_get (model, iter, KA_COMPARISON_DIFFERENT, &different, -1);
  g_object_set (cell, "weight", different ? PANGO_WEIGHT_BOLD : PANGO_WEIGHT_NORMAL, NULL);
}

/* A column for one of the two records, headed by the record itself. */
static void
add_comparison_column (Comparer *comparer, int side, const GdkRGBA *flag)
{
  int first = side == 0 ? KA_COMPARISON_FIRST_NAME : KA_COMPARISON_SECOND_NAME;
  GtkTreeViewColumn *column = add_person_column (GTK_TREE_VIEW (comparer->view), first,
                                                 first + 1, first + 2, first + 3);
  GList *cells = gtk_cell_layout_get_cells (GTK_CELL_LAYOUT (column));

  /* A cell that can be activated takes the keyboard: the arrow keys move
   * between the two records of a row as well as between the rows. */
  g_object_set (cells->data, "cell-background-rgba", flag,
                "mode", GTK_CELL_RENDERER_MODE_ACTIVATABLE, NULL);
  gtk_tree_view_column_add_attribute (column, cells->data, "cell-background-set",
                                      KA_COMPARISON_DIFFERENT);
  g_list_free (cells);

  /* The record ID is at the end, and is what tells two namesakes apart. */
  GtkWidget *heading = gtk_label_new (NULL);
  gtk_label_set_xalign (GTK_LABEL (heading), 0.0f);
  gtk_label_set_ellipsize (GTK_LABEL (heading), PANGO_ELLIPSIZE_MIDDLE);
  gtk_widget_set_margin_start (heading, 6);
  gtk_widget_show (heading);
  gtk_tree_view_column_set_widget (column, heading);
  comparer->headings[side] = heading;
}

static void
show_comparison (KaWindow *self, KaLineup *lineup)
{
  GPtrArray *records = comparable_records (lineup);
  if (records->len < 2)
    {
      g_ptr_array_unref (records);
      return;
    }
  close_comparison (self);

  Comparer *comparer = g_new0 (Comparer, 1);
  comparer->self = self;
  comparer->place = lineup->place->person;
  comparer->sides[0] = g_ptr_array_index (records, 0);
  comparer->sides[1] = g_ptr_array_index (records, 1);

  /* The pair it was last compared on, if both are still lined up. The
   * records are only looked for, never read: they may be long gone. */
  KaPerson **last = g_hash_table_lookup (self->compared, comparer->place);
  if (last != NULL && last[0] != last[1] && g_ptr_array_find (records, last[0], NULL) &&
      g_ptr_array_find (records, last[1], NULL))
    {
      comparer->sides[0] = last[0];
      comparer->sides[1] = last[1];
    }
  remember_compared (comparer);
  comparer->store = gtk_tree_store_new (KA_COMPARISON_N_COLUMNS,
                                        G_TYPE_STRING, G_TYPE_STRING, G_TYPE_STRING,
                                        G_TYPE_STRING, G_TYPE_STRING, G_TYPE_STRING,
                                        G_TYPE_STRING, G_TYPE_STRING, G_TYPE_STRING,
                                        G_TYPE_BOOLEAN, G_TYPE_STRING);
  self->comparer = comparer;

  comparer->dialog = g_object_new (GTK_TYPE_DIALOG,
                                   "use-header-bar", TRUE,
                                   "title", "Compare Households",
                                   "transient-for", self->window,
                                   "modal", TRUE,
                                   "destroy-with-parent", TRUE,
                                   NULL);
  gtk_widget_set_name (comparer->dialog, "comparison");
  gtk_window_set_default_size (GTK_WINDOW (comparer->dialog), COMPARISON_WIDTH, -1);
  g_signal_connect (comparer->dialog, "destroy", G_CALLBACK (on_comparer_destroy), comparer);

  char *who = person_text (comparer->place);
  char *about = g_strdup_printf ("Line-up for %s", who);
  GtkWidget *header = gtk_dialog_get_header_bar (GTK_DIALOG (comparer->dialog));
  if (header != NULL)
    gtk_header_bar_set_subtitle (GTK_HEADER_BAR (header), about);
  g_free (about);
  g_free (who);

  /* With more than two records lined up, which two is a choice to make. */
  GtkWidget *pick = gtk_box_new (GTK_ORIENTATION_HORIZONTAL, 8);
  for (int side = 0; side < 2; side++)
    {
      GtkWidget *picker = gtk_combo_box_text_new ();
      GtkWidget *label = gtk_label_new_with_mnemonic (side == 0 ? "_Compare" : "_with");
      for (guint i = 0; i < records->len; i++)
        {
          KaPerson *person = g_ptr_array_index (records, i);
          char *text = person_text (person);
          gtk_combo_box_text_append (GTK_COMBO_BOX_TEXT (picker), person->id, text);
          g_free (text);
        }
      gtk_widget_set_name (picker, side == 0 ? "comparison-pick-first" : "comparison-pick-second");
      gtk_label_set_mnemonic_widget (GTK_LABEL (label), picker);
      g_signal_connect (picker, "changed", G_CALLBACK (on_comparer_picked), comparer);
      gtk_box_pack_start (GTK_BOX (pick), label, FALSE, FALSE, 0);
      gtk_box_pack_start (GTK_BOX (pick), picker, FALSE, FALSE, 0);
      comparer->pickers[side] = picker;
    }
  gtk_widget_show_all (pick);
  gtk_widget_set_no_show_all (pick, TRUE);
  gtk_widget_set_visible (pick, records->len > 2);
  g_ptr_array_unref (records);

  comparer->apart = gtk_label_new (NULL);
  gtk_label_set_xalign (GTK_LABEL (comparer->apart), 0.0f);
  gtk_label_set_ellipsize (GTK_LABEL (comparer->apart), PANGO_ELLIPSIZE_END);
  gtk_widget_set_name (comparer->apart, "comparison-apart");

  comparer->summary = left_label ();
  gtk_widget_set_name (comparer->summary, "comparison-summary");
  comparer->note = left_label ();
  gtk_label_set_text (GTK_LABEL (comparer->note),
                      "Each record\u2019s own parents and siblings, as they were before a "
                      "record was chosen for this place.");
  gtk_widget_set_name (comparer->note, "comparison-note");
  add_class (comparer->note, "dim-label");
  gtk_widget_set_no_show_all (comparer->note, TRUE);

  /* The rows of the relatives panel, twice over, with what the comparison
   * makes of each pair at the end. A difference is tinted across the row
   * and says so in words. */
  GdkRGBA flag;
  gdk_rgba_parse (&flag, "rgba(229, 165, 10, 0.2)");
  comparer->view = gtk_tree_view_new ();
  gtk_widget_set_name (comparer->view, "comparison-list");
  GtkTreeView *view = GTK_TREE_VIEW (comparer->view);
  add_comparison_column (comparer, 0, &flag);
  add_comparison_column (comparer, 1, &flag);

  GtkCellRenderer *result = gtk_cell_renderer_text_new ();
  g_object_set (result, "xpad", 12, "ellipsize", PANGO_ELLIPSIZE_END,
                "cell-background-rgba", &flag, NULL);
  GtkTreeViewColumn *column = gtk_tree_view_column_new_with_attributes (
    "Compared", result,
    "text", KA_COMPARISON_RESULT,
    "cell-background-set", KA_COMPARISON_DIFFERENT,
    NULL);
  gtk_tree_view_column_set_cell_data_func (column, result, embolden_difference, NULL, NULL);
  gtk_tree_view_column_set_sizing (column, GTK_TREE_VIEW_COLUMN_FIXED);
  gtk_tree_view_column_set_fixed_width (column, RESULT_WIDTH);
  gtk_tree_view_append_column (view, column);

  gtk_tree_view_set_headers_visible (view, TRUE);
  gtk_tree_view_set_show_expanders (view, FALSE);
  gtk_tree_selection_set_mode (gtk_tree_view_get_selection (view), GTK_SELECTION_NONE);
  gtk_widget_set_has_tooltip (comparer->view, TRUE);
  g_signal_connect (view, "test-collapse-row", G_CALLBACK (on_relatives_test_collapse), NULL);
  g_signal_connect (view, "query-tooltip", G_CALLBACK (on_comparison_query_tooltip), comparer);
  g_signal_connect (view, "row-activated", G_CALLBACK (on_comparison_row_activated), comparer);
  g_signal_connect (view, "button-press-event", G_CALLBACK (on_comparison_button_press),
                    comparer);
  g_signal_connect (view, "button-release-event", G_CALLBACK (on_comparison_button_release),
                    comparer);
  g_signal_connect (view, "motion-notify-event", G_CALLBACK (on_comparison_motion), comparer);

  /* Beside the count of differences, where it costs the rows no room. */
  const char *how = "Click a relative, or press Enter on one, to open them in the tree";
  GtkWidget *hint = gtk_label_new (how);
  gtk_label_set_xalign (GTK_LABEL (hint), 1.0f);
  gtk_label_set_ellipsize (GTK_LABEL (hint), PANGO_ELLIPSIZE_END);
  gtk_widget_set_tooltip_text (hint, how);
  gtk_widget_set_name (hint, "comparison-hint");
  add_class (hint, "dim-label");
  GtkWidget *above = gtk_box_new (GTK_ORIENTATION_HORIZONTAL, 16);
  gtk_box_pack_start (GTK_BOX (above), comparer->summary, FALSE, FALSE, 0);
  gtk_box_pack_end (GTK_BOX (above), hint, TRUE, TRUE, 0);

  GtkWidget *scroller = gtk_scrolled_window_new (NULL, NULL);
  gtk_scrolled_window_set_policy (GTK_SCROLLED_WINDOW (scroller), GTK_POLICY_NEVER,
                                  GTK_POLICY_AUTOMATIC);
  gtk_scrolled_window_set_shadow_type (GTK_SCROLLED_WINDOW (scroller), GTK_SHADOW_IN);
  /* The window opens tall enough for every row, up to a limit, and the rows
   * scroll beyond that. */
  gtk_scrolled_window_set_propagate_natural_height (GTK_SCROLLED_WINDOW (scroller), TRUE);
  gtk_scrolled_window_set_max_content_height (GTK_SCROLLED_WINDOW (scroller),
                                              MAX_COMPARISON_HEIGHT);
  gtk_scrolled_window_set_overlay_scrolling (GTK_SCROLLED_WINDOW (scroller), FALSE);
  gtk_container_add (GTK_CONTAINER (scroller), comparer->view);

  GtkWidget *box = gtk_dialog_get_content_area (GTK_DIALOG (comparer->dialog));
  gtk_box_set_spacing (GTK_BOX (box), 8);
  g_object_set (box, "margin", 12, NULL);
  gtk_box_pack_start (GTK_BOX (box), comparer->apart, FALSE, FALSE, 0);
  gtk_box_pack_start (GTK_BOX (box), pick, FALSE, FALSE, 0);
  gtk_box_pack_start (GTK_BOX (box), above, FALSE, FALSE, 0);
  gtk_box_pack_start (GTK_BOX (box), comparer->note, FALSE, FALSE, 0);
  gtk_box_pack_start (GTK_BOX (box), scroller, TRUE, TRUE, 0);
  gtk_widget_show_all (box);

  comparer_fill (comparer);
  gtk_widget_grab_focus (comparer->view);
  gtk_window_present (GTK_WINDOW (comparer->dialog));
}

static void
on_compare_clicked (GtkButton *button, gpointer user_data)
{
  CardAction *action = user_data;
  KaLineup *lineup = action_lineup (action, FALSE);

  if (lineup == NULL)
    return;
  /* Where the keyboard is again once the comparison is put away. */
  gtk_widget_grab_focus (GTK_WIDGET (button));
  show_comparison (action->self, lineup);
}

static GtkWidget *
build_lineup (KaWindow *self, KaLineup *lineup)
{
  KaPerson *place = lineup->place->person;
  gboolean decided = ka_lineup_get_chosen (lineup) != NULL;
  char *title_markup = lineup_title (lineup);
  char *place_markup = place_text (lineup);
  char *name = g_strdup_printf ("lineup-%s", place->id);

  GtkWidget *title = left_label ();
  gtk_label_set_markup (GTK_LABEL (title), title_markup);
  gtk_widget_set_name (title, "lineup-title");

  GtkWidget *where = left_label ();
  gtk_label_set_text (GTK_LABEL (where), place_markup);
  gtk_widget_set_name (where, "lineup-place");
  add_class (where, "dim-label");

  /* The cards sit side by side and scroll sideways when there are many. */
  GtkWidget *cards = gtk_box_new (GTK_ORIENTATION_HORIZONTAL, 10);
  GtkWidget *first_choose = NULL;
  GPtrArray *ruled_out = g_ptr_array_new ();
  for (guint i = 0; i < lineup->candidates->len; i++)
    {
      GtkWidget *card = build_card (self, lineup, i, &first_choose);
      gtk_widget_show_all (card);
      gtk_box_pack_start (GTK_BOX (cards), card, FALSE, TRUE, 0);
      if (decided && lineup->chosen != (int) i)
        g_ptr_array_add (ruled_out, card);
    }
  GtkWidget *fold = ruled_out->len > 0 ? build_fold (self, lineup, ruled_out) : NULL;
  g_ptr_array_unref (ruled_out);
  if (lineup->candidates->len == 0)
    {
      GtkWidget *empty = left_label ();
      gtk_label_set_text (GTK_LABEL (empty), "No records are lined up yet.");
      add_class (empty, "dim-label");
      gtk_box_pack_start (GTK_BOX (cards), empty, FALSE, FALSE, 0);
    }
  gtk_widget_set_name (cards, "lineup-cards");
  gtk_box_set_homogeneous (GTK_BOX (cards), TRUE);
  gtk_widget_set_halign (cards, GTK_ALIGN_START);
  g_object_set (cards, "margin-top", 6, "margin-bottom", 6, NULL);

  GtkWidget *scroller = gtk_scrolled_window_new (NULL, NULL);
  gtk_scrolled_window_set_policy (GTK_SCROLLED_WINDOW (scroller), GTK_POLICY_AUTOMATIC,
                                  GTK_POLICY_NEVER);
  gtk_container_add (GTK_CONTAINER (scroller), cards);
  /* Tabbing to a card that is out of sight brings it into view. */
  gtk_container_set_focus_hadjustment (
    GTK_CONTAINER (cards), gtk_scrolled_window_get_hadjustment (GTK_SCROLLED_WINDOW (scroller)));

  GtkWidget *add = build_adder (self, lineup);

  /* Its label gives way in a narrow pane, so that one more button asks for
   * no more room than the line-up had. */
  GPtrArray *comparable = comparable_records (lineup);
  GtkWidget *compare = gtk_button_new ();
  GtkWidget *compare_label = gtk_label_new_with_mnemonic ("Compare _Households");
  gtk_label_set_ellipsize (GTK_LABEL (compare_label), PANGO_ELLIPSIZE_END);
  gtk_container_add (GTK_CONTAINER (compare), compare_label);
  gtk_widget_set_name (compare, "lineup-compare");
  gtk_widget_set_sensitive (compare, comparable->len >= 2);
  gtk_widget_set_tooltip_text (compare, comparable->len >= 2
                               ? "Set two of these records side by side: the parents, "
                                 "siblings and life events of each, with the differences "
                                 "marked"
                               : "Two records that are in the tree have to be lined up "
                                 "before their households can be compared");
  connect_action (compare, G_CALLBACK (on_compare_clicked), self, lineup, G_MAXUINT);
  g_ptr_array_unref (comparable);

  GtkWidget *undo = gtk_button_new_with_mnemonic ("_Undo Choice");
  gtk_widget_set_name (undo, "lineup-undo");
  gtk_widget_set_tooltip_text (undo, "Go back to undecided: the uncertain person returns "
                                     "to the tree and nobody is ruled out");
  connect_action (undo, G_CALLBACK (on_undo_clicked), self, lineup, G_MAXUINT);
  gtk_widget_set_no_show_all (undo, TRUE);
  gtk_widget_set_visible (undo, lineup->chosen >= 0);

  GtkWidget *discard = gtk_button_new_with_mnemonic ("_Discard Line-up");
  gtk_widget_set_name (discard, "lineup-discard");
  gtk_widget_set_tooltip_text (discard, "Remove the uncertain mark and this line-up, and "
                                        "show the tree as the file has it. Sources added "
                                        "to the line-up are kept, attached to the record "
                                        "chosen or else to this person\u2019s own record");
  connect_action (discard, G_CALLBACK (on_discard_clicked), self, lineup, G_MAXUINT);

  GtkWidget *actions = gtk_box_new (GTK_ORIENTATION_HORIZONTAL, 6);
  gtk_box_pack_start (GTK_BOX (actions), add, FALSE, FALSE, 0);
  gtk_box_pack_start (GTK_BOX (actions), compare, FALSE, FALSE, 0);
  gtk_box_pack_start (GTK_BOX (actions), undo, FALSE, FALSE, 0);
  gtk_box_pack_end (GTK_BOX (actions), discard, FALSE, FALSE, 0);

  /* Beside the description of the uncertain person: a source about that
   * person, for the cards to be checked against. There it adds nothing to
   * the height of a line-up whose description runs to two lines. */
  GtkWidget *sources = build_sourcer (self, SOURCER_LINEUP, place, NULL);
  gtk_widget_set_valign (sources, GTK_ALIGN_START);
  gtk_widget_set_valign (where, GTK_ALIGN_START);
  GtkWidget *about = gtk_box_new (GTK_ORIENTATION_HORIZONTAL, 12);
  gtk_box_pack_start (GTK_BOX (about), where, TRUE, TRUE, 0);
  gtk_box_pack_start (GTK_BOX (about), sources, FALSE, FALSE, 0);

  GtkWidget *box = gtk_box_new (GTK_ORIENTATION_VERTICAL, 2);
  gtk_widget_set_name (box, name);
  add_class (box, "ka-lineup");
  gtk_box_pack_start (GTK_BOX (box), title, FALSE, FALSE, 0);
  gtk_box_pack_start (GTK_BOX (box), about, FALSE, FALSE, 0);
  gtk_box_pack_start (GTK_BOX (box), scroller, FALSE, FALSE, 0);
  if (fold != NULL)
    gtk_box_pack_start (GTK_BOX (box), fold, FALSE, FALSE, 0);
  gtk_box_pack_start (GTK_BOX (box), actions, FALSE, FALSE, 0);

  if (place == self->lineup_focus_place)
    self->lineup_focus = decided ? undo : first_choose != NULL ? first_choose : add;

  g_free (name);
  g_free (place_markup);
  g_free (title_markup);
  return box;
}

/* Line-ups are shown whole, up to a limit: with several of them the chart
 * below must still have room, so beyond that they scroll. Their height
 * depends on how their text wraps, which is only known once they have a
 * width. */
static void
fit_lineups_height (KaWindow *self, int width)
{
  GtkScrolledWindow *scroller = GTK_SCROLLED_WINDOW (self->lineups_scroller);
  int height;

  gtk_widget_get_preferred_height_for_width (self->lineups_box, width, NULL, &height);
  height = MIN (height, MAX_LINEUPS_HEIGHT);
  if (height != gtk_scrolled_window_get_min_content_height (scroller))
    gtk_scrolled_window_set_min_content_height (scroller, height);
}

static void
on_lineups_size_allocate (GtkWidget *box, GdkRectangle *allocation, gpointer user_data)
{
  (void) box;
  fit_lineups_height (user_data, allocation->width);
}

/* Shows the line-ups `person` appears in, and offers to mark them as
 * uncertain when they are not already. */
static void
build_lineups (KaWindow *self, KaPerson *person)
{
  GList *old = gtk_container_get_children (GTK_CONTAINER (self->lineups_box));
  for (GList *l = old; l != NULL; l = l->next)
    gtk_widget_destroy (l->data);
  g_list_free (old);
  self->lineup_focus = NULL;
  /* A comparison is of the line-ups as they were. */
  close_comparison (self);

  GPtrArray *lineups = ka_lineups_involving (self->lineups, person);
  for (guint i = 0; i < lineups->len; i++)
    gtk_box_pack_start (GTK_BOX (self->lineups_box),
                        build_lineup (self, g_ptr_array_index (lineups, i)), FALSE, FALSE, 0);

  gtk_widget_show_all (self->lineups_box);
  gtk_widget_set_sensitive (self->lineups_box, TRUE);
  gtk_widget_set_visible (self->lineups_scroller, lineups->len > 0);
  gtk_widget_set_sensitive (self->mark_button, TRUE);
  gtk_widget_set_visible (self->mark_button,
                          person != NULL && ka_lineups_for_place (self->lineups, person) == NULL);
  g_ptr_array_unref (lineups);
}

/* ---- opening a tree ---------------------------------------------------- */

static void
install_tree (KaWindow *self, KaTree *tree, const char *path)
{
  cancel_navigation (self);
  self->selected = NULL;
  ka_chart_set_person (self->chart, NULL);
  fill_relatives (self, NULL);
  build_lineups (self, NULL);
  sourcer_set_person (self->person_sources, NULL);
  g_hash_table_remove_all (self->reopened);
  g_hash_table_remove_all (self->compared);
  clear_people (self);
  g_strfreev (self->terms);
  self->terms = NULL;

  ka_lineups_free (self->lineups);
  ka_sources_free (self->sources);
  ka_tree_free (self->tree);
  self->tree = tree;
  g_free (self->path);
  self->path = g_strdup (path);
  self->lineups = ka_lineups_open (tree, path);
  self->sources = ka_sources_open (tree, path);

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

  guint unmatched = ka_lineups_get_unmatched (self->lineups);
  if (unmatched > 0)
    {
      char *text = unmatched == 1
        ? g_strdup ("A saved line-up is about a person who could not be found in this tree. "
                    "It has been kept, but is not shown.")
        : g_strdup_printf ("%u saved line-ups are about people who could not be found in this "
                           "tree. They have been kept, but are not shown.", unmatched);
      add_notice (self, GTK_MESSAGE_WARNING, text);
      g_free (text);
    }

  guint adrift = ka_sources_get_unmatched (self->sources);
  if (adrift > 0)
    {
      char *text = adrift == 1
        ? g_strdup ("A saved source is attached to a record that could not be found in this "
                    "tree. It has been kept, but is not shown.")
        : g_strdup_printf ("%u saved sources are attached to records that could not be found "
                           "in this tree. They have been kept, but are not shown.", adrift);
      add_notice (self, GTK_MESSAGE_WARNING, text);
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
            "%s (record %s) was open last time but could not be found in this tree.",
            session->person_name != NULL ? session->person_name : "An unnamed person",
            session->person_id);
          add_notice (self, GTK_MESSAGE_WARNING, text);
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
  GtkWidget *facts = gtk_box_new (GTK_ORIENTATION_VERTICAL, 4);
  GtkWidget *top = gtk_box_new (GTK_ORIENTATION_HORIZONTAL, 12);
  g_object_set (heading, "margin", 16, "margin-start", 20, "margin-end", 20, NULL);
  self->person_heading = heading;

  self->name_label = left_label ();
  self->facts_label = left_label ();
  self->namesake_label = left_label ();
  gtk_label_set_track_visited_links (GTK_LABEL (self->namesake_label), FALSE);
  gtk_widget_set_no_show_all (self->namesake_label, TRUE);
  g_signal_connect (self->namesake_label, "activate-link", G_CALLBACK (on_namesake_link), self);

  self->mark_button = gtk_button_new_with_mnemonic ("_Mark as Uncertain");
  gtk_widget_set_name (self->mark_button, "mark-uncertain");
  gtk_widget_set_tooltip_text (self->mark_button,
                               "Say that you are not sure who this person is, and line up "
                               "the records that might be them");
  gtk_widget_set_valign (self->mark_button, GTK_ALIGN_START);
  gtk_widget_set_no_show_all (self->mark_button, TRUE);
  g_signal_connect (self->mark_button, "clicked", G_CALLBACK (on_mark_clicked), self);

  self->lineups_box = gtk_box_new (GTK_ORIENTATION_VERTICAL, 0);
  self->lineups_scroller = gtk_scrolled_window_new (NULL, NULL);
  gtk_scrolled_window_set_policy (GTK_SCROLLED_WINDOW (self->lineups_scroller),
                                  GTK_POLICY_NEVER, GTK_POLICY_AUTOMATIC);
  gtk_scrolled_window_set_overlay_scrolling (GTK_SCROLLED_WINDOW (self->lineups_scroller), FALSE);
  gtk_container_add (GTK_CONTAINER (self->lineups_scroller), self->lineups_box);
  gtk_container_set_focus_vadjustment (
    GTK_CONTAINER (self->lineups_box),
    gtk_scrolled_window_get_vadjustment (GTK_SCROLLED_WINDOW (self->lineups_scroller)));
  g_signal_connect (self->lineups_box, "size-allocate", G_CALLBACK (on_lineups_size_allocate),
                    self);
  gtk_widget_set_no_show_all (self->lineups_scroller, TRUE);

  gtk_box_pack_start (GTK_BOX (facts), self->name_label, FALSE, FALSE, 0);
  gtk_box_pack_start (GTK_BOX (facts), self->facts_label, FALSE, FALSE, 0);
  gtk_box_pack_start (GTK_BOX (facts), self->namesake_label, FALSE, FALSE, 0);
  GtkWidget *buttons = gtk_box_new (GTK_ORIENTATION_VERTICAL, 6);
  gtk_widget_set_valign (buttons, GTK_ALIGN_START);
  gtk_box_pack_start (GTK_BOX (buttons), self->mark_button, FALSE, FALSE, 0);
  gtk_box_pack_start (GTK_BOX (buttons), build_sourcer (self, SOURCER_PERSON, NULL, &self->person_sources),
                      FALSE, FALSE, 0);

  gtk_box_pack_start (GTK_BOX (top), facts, TRUE, TRUE, 0);
  gtk_box_pack_start (GTK_BOX (top), buttons, FALSE, FALSE, 0);
  gtk_box_pack_start (GTK_BOX (heading), top, FALSE, FALSE, 0);
  gtk_box_pack_start (GTK_BOX (heading), self->lineups_scroller, FALSE, FALSE, 0);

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

static GtkTreeStore *
relatives_store_new (void)
{
  return gtk_tree_store_new (KA_RELATIVES_N_COLUMNS, G_TYPE_POINTER, G_TYPE_STRING,
                             G_TYPE_STRING, G_TYPE_STRING, G_TYPE_STRING);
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

  self->relatives_store = relatives_store_new ();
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
  self->relatives_empty = message_label ("");
  gtk_stack_add_named (GTK_STACK (self->relatives_stack), self->relatives_empty, "empty");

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
  close_comparison (self);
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
  g_hash_table_unref (self->reopened);
  g_hash_table_unref (self->compared);
  g_strfreev (self->terms);
  g_ptr_array_unref (self->sourcers);
  g_ptr_array_unref (self->fits);
  ka_lineups_free (self->lineups);
  ka_sources_free (self->sources);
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
  self->reopened = g_hash_table_new (NULL, NULL);
  self->compared = g_hash_table_new_full (NULL, NULL, NULL, g_free);
  self->sourcers = g_ptr_array_new ();
  self->fits = g_ptr_array_new ();
  install_style ();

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

GtkWidget *
ka_window_get_comparison (KaWindow *self)
{
  return self->comparer != NULL ? self->comparer->dialog : NULL;
}

GtkWidget *
ka_window_get_person_heading (KaWindow *self)
{
  return self->person_heading;
}

const char *
ka_window_get_notice (KaWindow *self)
{
  return self->notice;
}
