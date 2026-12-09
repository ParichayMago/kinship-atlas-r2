#include "lineup.h"

#include <errno.h>
#include "kinship.h"
#include <glib/gstdio.h>
#include <string.h>

#define TREE_GROUP "tree"
#define LINEUP_PREFIX "lineup-"
/* More namesakes than this are not lined up unasked: the user adds the ones
 * worth comparing. */
#define MAX_SUGGESTED 6

struct _KaLineups {
  KaTree *tree;
  char *tree_uri;
  char *file;
  GPtrArray *lineups;   /* KaLineup* */
  gboolean out_of_date; /* the file describes records as they used to be */
};

/* ---- records ----------------------------------------------------------- */

static void
record_free (gpointer data)
{
  KaLineupRecord *record = data;
  if (record == NULL)
    return;
  g_free (record->id);
  g_free (record->name);
  g_free (record->birth);
  g_free (record);
}

static KaLineupRecord *
record_for (KaPerson *person)
{
  KaLineupRecord *record = g_new0 (KaLineupRecord, 1);
  record->id = g_strdup (person->id);
  record->name = person->name_key != NULL ? g_strdup (person->name) : NULL;
  record->birth = g_strdup (person->birth_date);
  record->person = person;
  return record;
}

static void
lineup_free (gpointer data)
{
  KaLineup *lineup = data;
  record_free (lineup->place);
  g_ptr_array_unref (lineup->candidates);
  g_ptr_array_unref (lineup->sources);
  g_free (lineup);
}

static KaLineup *
lineup_new (KaLineupRecord *place)
{
  KaLineup *lineup = g_new0 (KaLineup, 1);
  lineup->place = place;
  lineup->candidates = g_ptr_array_new_with_free_func (record_free);
  lineup->sources = ka_source_list_new ();
  lineup->chosen = -1;
  return lineup;
}

static int
candidate_index (const KaLineup *lineup, const KaPerson *person)
{
  for (guint i = 0; i < lineup->candidates->len; i++)
    if (((KaLineupRecord *) g_ptr_array_index (lineup->candidates, i))->person == person)
      return (int) i;
  return -1;
}

gboolean
ka_lineup_has_candidate (const KaLineup *lineup, const KaPerson *person)
{
  return candidate_index (lineup, person) >= 0;
}

KaPerson *
ka_lineup_get_chosen (const KaLineup *lineup)
{
  if (lineup->chosen < 0 || (guint) lineup->chosen >= lineup->candidates->len)
    return NULL;
  return ((KaLineupRecord *) g_ptr_array_index (lineup->candidates, lineup->chosen))->person;
}

char *
ka_lineup_get_obstacle (const KaLineup *lineup, guint index)
{
  g_return_val_if_fail (index < lineup->candidates->len, NULL);

  KaPerson *place = lineup->place->person;
  KaPerson *person = ((KaLineupRecord *) g_ptr_array_index (lineup->candidates, index))->person;
  if (place == NULL || person == NULL || person == place)
    return NULL;
  return ka_place_lineage (place, person);
}

static const char *
candidate_birth (const KaLineup *lineup, guint index)
{
  const KaLineupRecord *record = g_ptr_array_index (lineup->candidates, index);
  return record->person != NULL ? record->person->birth_date : record->birth;
}

KaFit
ka_lineup_source_fits (const KaLineup *lineup, guint index, int year)
{
  g_return_val_if_fail (index < lineup->candidates->len, KA_FIT_UNKNOWN);
  return ka_source_fits_birth (year, candidate_birth (lineup, index));
}

char *
ka_lineup_get_birth (const KaLineup *lineup, guint index)
{
  g_return_val_if_fail (index < lineup->candidates->len, NULL);
  return ka_date_short (candidate_birth (lineup, index));
}

KaPerson *
ka_lineup_get_occupant (const KaLineup *lineup)
{
  KaPerson *chosen = ka_lineup_get_chosen (lineup);
  return chosen != NULL ? chosen : lineup->place->person;
}

/* ---- the tree ---------------------------------------------------------- */

static void
apply (KaLineups *lineups)
{
  KaTree *tree = lineups->tree;
  GHashTable *occupants = g_hash_table_new (NULL, NULL);

  for (guint i = 0; i < tree->people->len; i++)
    ((KaPerson *) g_ptr_array_index (tree->people, i))->standing = KA_STANDING_SETTLED;

  for (guint i = 0; i < lineups->lineups->len; i++)
    {
      KaLineup *lineup = g_ptr_array_index (lineups->lineups, i);
      KaPerson *place = lineup->place->person;
      KaPerson *chosen = ka_lineup_get_chosen (lineup);

      if (place == NULL)
        continue;
      if (chosen == NULL)
        place->standing = KA_STANDING_UNCERTAIN;
      else if (chosen != place)
        {
          place->standing = KA_STANDING_RULED_OUT;
          g_hash_table_insert (occupants, place, chosen);
        }
    }

  /* A record that lost its own place but was chosen for another is still in
   * the tree. */
  GHashTableIter iter;
  gpointer occupant;
  g_hash_table_iter_init (&iter, occupants);
  while (g_hash_table_iter_next (&iter, NULL, &occupant))
    if (((KaPerson *) occupant)->standing == KA_STANDING_RULED_OUT)
      ((KaPerson *) occupant)->standing = KA_STANDING_SETTLED;

  ka_tree_set_occupants (tree, occupants);
  g_hash_table_unref (occupants);
}

/* Puts the choices read from the file into force one at a time, so that
 * each is checked against the tree as the earlier ones leave it. A choice
 * that would make someone their own ancestor is dropped: the file may have
 * changed, or been written before such choices were refused. */
static void
restore_choices (KaLineups *lineups)
{
  guint n = lineups->lineups->len;
  int *chosen = g_new (int, n);

  for (guint i = 0; i < n; i++)
    {
      KaLineup *lineup = g_ptr_array_index (lineups->lineups, i);
      chosen[i] = lineup->chosen;
      lineup->chosen = -1;
    }
  apply (lineups);

  for (guint i = 0; i < n; i++)
    {
      KaLineup *lineup = g_ptr_array_index (lineups->lineups, i);
      if (chosen[i] < 0 || lineup->place->person == NULL)
        {
          lineup->chosen = chosen[i];
          continue;
        }

      char *obstacle = ka_lineup_get_obstacle (lineup, (guint) chosen[i]);
      if (obstacle != NULL)
        lineups->out_of_date = TRUE;
      else
        {
          lineup->chosen = chosen[i];
          if (ka_lineup_get_occupant (lineup) != lineup->place->person)
            apply (lineups);
        }
      g_free (obstacle);
    }

  apply (lineups);
  g_free (chosen);
}

/* ---- the file ---------------------------------------------------------- */

char *
ka_lineups_file (const char *tree_path)
{
  return ka_tree_notes_file (tree_path, "lineups");
}

static void
set_string_list (GKeyFile *keys, const char *group, const char *key, GPtrArray *values)
{
  g_key_file_set_string_list (keys, group, key, (const char *const *) values->pdata,
                              values->len);
}

static gboolean
save (KaLineups *lineups, GError **error)
{
  if (lineups->lineups->len == 0)
    {
      if (g_remove (lineups->file) != 0 && g_file_test (lineups->file, G_FILE_TEST_EXISTS))
        {
          g_set_error (error, G_FILE_ERROR, G_FILE_ERROR_FAILED,
                       "The saved line-ups for this tree could not be removed.");
          return FALSE;
        }
      return TRUE;
    }

  GKeyFile *keys = g_key_file_new ();
  g_key_file_set_string (keys, TREE_GROUP, "file", lineups->tree_uri);

  for (guint i = 0; i < lineups->lineups->len; i++)
    {
      KaLineup *lineup = g_ptr_array_index (lineups->lineups, i);
      char *group = g_strdup_printf (LINEUP_PREFIX "%u", i + 1);
      GPtrArray *ids = g_ptr_array_new ();
      GPtrArray *names = g_ptr_array_new ();
      GPtrArray *births = g_ptr_array_new ();

      g_key_file_set_string (keys, group, "person-id", lineup->place->id);
      if (lineup->place->name != NULL)
        g_key_file_set_string (keys, group, "person-name", lineup->place->name);
      if (lineup->place->birth != NULL)
        g_key_file_set_string (keys, group, "person-born", lineup->place->birth);

      for (guint j = 0; j < lineup->candidates->len; j++)
        {
          KaLineupRecord *record = g_ptr_array_index (lineup->candidates, j);
          g_ptr_array_add (ids, record->id);
          g_ptr_array_add (names, record->name != NULL ? record->name : "");
          g_ptr_array_add (births, record->birth != NULL ? record->birth : "");
        }
      set_string_list (keys, group, "candidate-ids", ids);
      set_string_list (keys, group, "candidate-names", names);
      set_string_list (keys, group, "candidate-born", births);
      /* Counted from one, so that the file reads naturally; 0 is undecided. */
      g_key_file_set_integer (keys, group, "chosen", lineup->chosen + 1);

      if (lineup->sources->len > 0)
        {
          GPtrArray *years = g_ptr_array_new_with_free_func (g_free);
          GPtrArray *notes = g_ptr_array_new ();
          for (guint j = 0; j < lineup->sources->len; j++)
            {
              const KaSource *source = g_ptr_array_index (lineup->sources, j);
              g_ptr_array_add (years, g_strdup_printf ("%d", source->year));
              g_ptr_array_add (notes, source->note);
            }
          set_string_list (keys, group, "source-years", years);
          set_string_list (keys, group, "source-notes", notes);
          g_ptr_array_unref (years);
          g_ptr_array_unref (notes);
        }

      g_ptr_array_unref (ids);
      g_ptr_array_unref (names);
      g_ptr_array_unref (births);
      g_free (group);
    }

  char *folder = g_path_get_dirname (lineups->file);
  gboolean saved = FALSE;
  if (g_mkdir_with_parents (folder, 0700) != 0)
    {
      int problem = errno;
      g_set_error (error, G_FILE_ERROR, g_file_error_from_errno (problem),
                   "The folder %s could not be created: %s", folder, g_strerror (problem));
    }
  else
    saved = g_key_file_save_to_file (keys, lineups->file, error);

  g_free (folder);
  g_key_file_unref (keys);
  return saved;
}

static char *
non_empty (char *text)
{
  if (text != NULL && *text == '\0')
    g_clear_pointer (&text, g_free);
  return text;
}

static KaLineupRecord *
record_read (KaLineups *lineups, const char *id, const char *name, const char *birth)
{
  KaLineupRecord *record = g_new0 (KaLineupRecord, 1);
  record->id = g_strdup (id);
  record->name = non_empty (g_strdup (name));
  record->birth = non_empty (g_strdup (birth));
  record->person = ka_tree_recognise (lineups->tree, record->id, record->name, record->birth);

  /* A record recognised under another ID, or with its name or birth date
   * corrected, is remembered as it is now: the next change to the file is
   * then measured from here, and a card for a record that later disappears
   * shows the ID it last had. */
  if (record->person != NULL)
    {
      KaLineupRecord *now = record_for (record->person);
      if (strcmp (now->id, record->id) != 0 || g_strcmp0 (now->name, record->name) != 0 ||
          g_strcmp0 (now->birth, record->birth) != 0)
        {
          lineups->out_of_date = TRUE;
          record_free (record);
          return now;
        }
      record_free (now);
    }
  return record;
}

static KaLineup *
lineup_read (KaLineups *lineups, GKeyFile *keys, const char *group)
{
  char *id = non_empty (g_key_file_get_string (keys, group, "person-id", NULL));
  if (id == NULL)
    return NULL;

  char *name = g_key_file_get_string (keys, group, "person-name", NULL);
  char *birth = g_key_file_get_string (keys, group, "person-born", NULL);
  KaLineup *lineup = lineup_new (record_read (lineups, id, name, birth));
  g_free (id);
  g_free (name);
  g_free (birth);

  gsize n_ids = 0, n_names = 0, n_births = 0;
  char **ids = g_key_file_get_string_list (keys, group, "candidate-ids", &n_ids, NULL);
  char **names = g_key_file_get_string_list (keys, group, "candidate-names", &n_names, NULL);
  char **births = g_key_file_get_string_list (keys, group, "candidate-born", &n_births, NULL);
  int chosen = g_key_file_get_integer (keys, group, "chosen", NULL) - 1;

  for (gsize i = 0; i < n_ids; i++)
    {
      if (*ids[i] == '\0')
        continue;
      KaLineupRecord *record = record_read (lineups, ids[i], i < n_names ? names[i] : NULL,
                                            i < n_births ? births[i] : NULL);
      /* Two entries that turn out to be one record are one candidate. */
      int known = record->person != NULL ? candidate_index (lineup, record->person) : -1;
      if (known >= 0)
        {
          if ((int) i == chosen)
            lineup->chosen = known;
          record_free (record);
          continue;
        }
      if ((int) i == chosen)
        lineup->chosen = (int) lineup->candidates->len;
      g_ptr_array_add (lineup->candidates, record);
    }

  gsize n_years = 0, n_notes = 0;
  char **years = g_key_file_get_string_list (keys, group, "source-years", &n_years, NULL);
  char **notes = g_key_file_get_string_list (keys, group, "source-notes", &n_notes, NULL);
  for (gsize i = 0; i < n_years && i < n_notes; i++)
    {
      int year = ka_source_parse_year (years[i]);
      char *note = ka_source_clean_note (notes[i]);
      if (year != 0 && note != NULL)
        ka_source_list_add (lineup->sources, year, note);
      g_free (note);
    }

  g_strfreev (years);
  g_strfreev (notes);
  g_strfreev (ids);
  g_strfreev (names);
  g_strfreev (births);
  return lineup;
}

KaLineups *
ka_lineups_open (KaTree *tree, const char *tree_path)
{
  KaLineups *lineups = g_new0 (KaLineups, 1);
  char *absolute = g_canonicalize_filename (tree_path, NULL);

  lineups->tree = tree;
  lineups->tree_uri = g_filename_to_uri (absolute, NULL, NULL);
  if (lineups->tree_uri == NULL)
    lineups->tree_uri = g_strdup (absolute);
  lineups->file = ka_lineups_file (absolute);
  lineups->lineups = g_ptr_array_new_with_free_func (lineup_free);
  g_free (absolute);

  GKeyFile *keys = g_key_file_new ();
  if (g_key_file_load_from_file (keys, lineups->file, G_KEY_FILE_NONE, NULL))
    {
      char **groups = g_key_file_get_groups (keys, NULL);
      for (guint i = 0; groups[i] != NULL; i++)
        {
          if (!g_str_has_prefix (groups[i], LINEUP_PREFIX))
            continue;
          KaLineup *lineup = lineup_read (lineups, keys, groups[i]);
          if (lineup == NULL)
            continue;
          /* One line-up per person. */
          if (lineup->place->person != NULL &&
              ka_lineups_for_place (lineups, lineup->place->person) != NULL)
            {
              lineup_free (lineup);
              continue;
            }
          g_ptr_array_add (lineups->lineups, lineup);
        }
      g_strfreev (groups);
    }
  g_key_file_unref (keys);

  restore_choices (lineups);
  /* Not being able to bring the file up to date loses nothing: it is read
   * the same way next time. */
  if (lineups->out_of_date)
    save (lineups, NULL);
  return lineups;
}

void
ka_lineups_free (KaLineups *lineups)
{
  if (lineups == NULL)
    return;
  g_ptr_array_unref (lineups->lineups);
  g_free (lineups->tree_uri);
  g_free (lineups->file);
  g_free (lineups);
}

/* ---- looking things up ------------------------------------------------- */

guint
ka_lineups_get_unmatched (KaLineups *lineups)
{
  guint unmatched = 0;
  for (guint i = 0; i < lineups->lineups->len; i++)
    if (((KaLineup *) g_ptr_array_index (lineups->lineups, i))->place->person == NULL)
      unmatched++;
  return unmatched;
}

KaLineup *
ka_lineups_for_place (KaLineups *lineups, KaPerson *person)
{
  if (lineups == NULL || person == NULL)
    return NULL;
  for (guint i = 0; i < lineups->lineups->len; i++)
    {
      KaLineup *lineup = g_ptr_array_index (lineups->lineups, i);
      if (lineup->place->person == person)
        return lineup;
    }
  return NULL;
}

GPtrArray *
ka_lineups_involving (KaLineups *lineups, KaPerson *person)
{
  GPtrArray *found = g_ptr_array_new ();
  if (lineups == NULL || person == NULL)
    return found;

  KaLineup *own = ka_lineups_for_place (lineups, person);
  if (own != NULL)
    g_ptr_array_add (found, own);
  for (guint i = 0; i < lineups->lineups->len; i++)
    {
      KaLineup *lineup = g_ptr_array_index (lineups->lineups, i);
      if (lineup != own && lineup->place->person != NULL &&
          candidate_index (lineup, person) >= 0)
        g_ptr_array_add (found, lineup);
    }
  return found;
}

static void
hold (GPtrArray *held, const KaSource *source, KaLineup *lineup)
{
  /* It goes after the others of its year, unless it is already there. */
  guint at = held->len;
  for (guint i = 0; i < held->len; i++)
    {
      const KaHeldSource *other = g_ptr_array_index (held, i);
      if (other->year == source->year && strcmp (other->note, source->note) == 0)
        return;
      if (other->year > source->year && at == held->len)
        at = i;
    }

  KaHeldSource *entry = g_new0 (KaHeldSource, 1);
  entry->year = source->year;
  entry->note = source->note;
  entry->lineup = lineup;
  g_ptr_array_insert (held, (int) at, entry);
}

GPtrArray *
ka_lineups_sources_of (KaLineups *lineups, KaSources *sources, const KaPerson *person)
{
  GPtrArray *held = g_ptr_array_new_with_free_func (g_free);
  if (person == NULL)
    return held;

  guint n = sources != NULL ? ka_sources_count (sources, person) : 0;
  for (guint i = 0; i < n; i++)
    hold (held, ka_sources_get (sources, person, i), NULL);

  for (guint i = 0; lineups != NULL && i < lineups->lineups->len; i++)
    {
      KaLineup *lineup = g_ptr_array_index (lineups->lineups, i);
      if (lineup->place->person == NULL || ka_lineup_get_chosen (lineup) != person)
        continue;
      for (guint j = 0; j < lineup->sources->len; j++)
        hold (held, g_ptr_array_index (lineup->sources, j), lineup);
    }
  return held;
}

GPtrArray *
ka_lineups_relatives (KaLineups *lineups, KaLineup *lineup, guint index)
{
  g_return_val_if_fail (index < lineup->candidates->len, NULL);

  KaPerson *person = ((KaLineupRecord *) g_ptr_array_index (lineup->candidates, index))->person;
  if (person == NULL)
    return NULL;
  if (ka_lineup_get_occupant (lineup) == lineup->place->person)
    return ka_relatives (person);

  /* Another record stands in the uncertain place. Look at the tree with the
   * line-up undecided, then put the choice back exactly as it was. */
  int chosen = lineup->chosen;
  lineup->chosen = -1;
  apply (lineups);
  GPtrArray *relatives = ka_relatives (person);
  lineup->chosen = chosen;
  apply (lineups);
  return relatives;
}

/* ---- changes ----------------------------------------------------------- */

static gboolean
changed (KaLineups *lineups, GError **error)
{
  apply (lineups);
  return save (lineups, error);
}

gboolean
ka_lineups_mark (KaLineups *lineups, KaPerson *person, GError **error)
{
  if (ka_lineups_for_place (lineups, person) != NULL)
    return TRUE;

  /* A line-up about a person who was not recognised when the tree was opened
   * would otherwise come back as a second one for this record's ID. */
  for (guint i = lineups->lineups->len; i > 0; i--)
    {
      KaLineup *old = g_ptr_array_index (lineups->lineups, i - 1);
      if (old->place->person == NULL && strcmp (old->place->id, person->id) == 0)
        g_ptr_array_remove_index (lineups->lineups, i - 1);
    }

  KaLineup *lineup = lineup_new (record_for (person));
  g_ptr_array_add (lineup->candidates, record_for (person));

  GPtrArray *namesakes = ka_tree_namesakes (lineups->tree, person);
  if (namesakes->len <= MAX_SUGGESTED)
    for (guint i = 0; i < namesakes->len; i++)
      g_ptr_array_add (lineup->candidates, record_for (g_ptr_array_index (namesakes, i)));
  g_ptr_array_unref (namesakes);

  g_ptr_array_add (lineups->lineups, lineup);
  return changed (lineups, error);
}

gboolean
ka_lineups_add_candidate (KaLineups *lineups, KaLineup *lineup, KaPerson *person,
                          GError **error)
{
  if (candidate_index (lineup, person) >= 0)
    return TRUE;
  g_ptr_array_add (lineup->candidates, record_for (person));
  return changed (lineups, error);
}

gboolean
ka_lineups_remove_candidate (KaLineups *lineups, KaLineup *lineup, guint index, GError **error)
{
  g_return_val_if_fail (index < lineup->candidates->len, TRUE);

  g_ptr_array_remove_index (lineup->candidates, index);
  if (lineup->chosen == (int) index)
    lineup->chosen = -1;
  else if (lineup->chosen > (int) index)
    lineup->chosen--;
  return changed (lineups, error);
}

gboolean
ka_lineups_choose (KaLineups *lineups, KaLineup *lineup, int index, GError **error)
{
  g_return_val_if_fail (index < (int) lineup->candidates->len, TRUE);

  if (index >= 0)
    {
      char *obstacle = ka_lineup_get_obstacle (lineup, (guint) index);
      if (obstacle != NULL)
        {
          g_free (obstacle);
          return TRUE;
        }
    }

  lineup->chosen = index < 0 ? -1 : index;
  return changed (lineups, error);
}

gboolean
ka_lineups_add_source (KaLineups *lineups, KaLineup *lineup, int year, const char *note,
                       GError **error)
{
  g_return_val_if_fail (year >= 1 && year <= KA_SOURCE_MAX_YEAR, TRUE);
  char *clean = ka_source_clean_note (note);
  g_return_val_if_fail (clean != NULL, TRUE);

  gboolean added = ka_source_list_add (lineup->sources, year, clean);
  g_free (clean);
  return added ? save (lineups, error) : TRUE;
}

gboolean
ka_lineups_remove_source (KaLineups *lineups, KaLineup *lineup, int year, const char *note,
                          GError **error)
{
  int index = note != NULL ? ka_source_list_find (lineup->sources, year, note) : -1;
  if (index < 0)
    return TRUE;
  g_ptr_array_remove_index (lineup->sources, (guint) index);
  return save (lineups, error);
}

gboolean
ka_lineups_discard (KaLineups *lineups, KaLineup *lineup, KaSources *keep, GError **error)
{
  KaPerson *chosen = ka_lineup_get_chosen (lineup);
  KaPerson *keeper = chosen != NULL ? chosen : lineup->place->person;
  GError *problem = NULL;

  /* The first failure is the one reported; the rest is still done. */
  for (guint i = 0; keep != NULL && keeper != NULL && i < lineup->sources->len; i++)
    {
      const KaSource *source = g_ptr_array_index (lineup->sources, i);
      ka_sources_attach (keep, keeper, source->year, source->note,
                         problem == NULL ? &problem : NULL);
    }

  g_ptr_array_remove (lineups->lineups, lineup);
  gboolean saved = changed (lineups, problem == NULL ? &problem : NULL);
  if (problem != NULL)
    {
      g_propagate_error (error, problem);
      return FALSE;
    }
  return saved;
}
