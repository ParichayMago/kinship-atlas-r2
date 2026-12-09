#include "source.h"

#include <errno.h>
#include <glib/gstdio.h>
#include <string.h>

#define TREE_GROUP "tree"
#define RECORD_PREFIX "sources-"

/* The sources of one record. The record's name and birth date are kept to
 * recognise it if the file is renumbered. */
typedef struct {
  char *id;
  char *name;          /* NULL when no name was recorded */
  char *birth;         /* birth date as written in the file, or NULL */
  KaPerson *person;    /* the record in the open tree, or NULL when it is gone */
  GPtrArray *sources;  /* KaSource*, earliest first */
} Record;

struct _KaSources {
  KaTree *tree;
  char *tree_uri;
  char *file;
  GPtrArray *records;   /* Record* */
  gboolean out_of_date; /* the file describes records as they used to be */
};

static void
source_free (gpointer data)
{
  KaSource *source = data;
  g_free (source->note);
  g_free (source);
}

GPtrArray *
ka_source_list_new (void)
{
  return g_ptr_array_new_with_free_func (source_free);
}

int
ka_source_list_find (const GPtrArray *list, int year, const char *note)
{
  for (guint i = 0; i < list->len; i++)
    {
      const KaSource *source = g_ptr_array_index (list, i);
      if (source->year == year && strcmp (source->note, note) == 0)
        return (int) i;
    }
  return -1;
}

gboolean
ka_source_list_add (GPtrArray *list, int year, const char *note)
{
  if (ka_source_list_find (list, year, note) >= 0)
    return FALSE;

  guint at = 0;
  while (at < list->len && ((const KaSource *) g_ptr_array_index (list, at))->year <= year)
    at++;

  KaSource *source = g_new0 (KaSource, 1);
  source->year = year;
  source->note = g_strdup (note);
  g_ptr_array_insert (list, (int) at, source);
  return TRUE;
}

KaFit
ka_source_fits_birth (int year, const char *birth_date)
{
  int earliest, latest;
  ka_date_year_bounds (birth_date, &earliest, &latest);

  if (earliest == 0 && latest == 0)
    return KA_FIT_UNKNOWN;
  if (latest != 0 && year >= latest)
    return KA_FIT_YES;
  if (earliest != 0 && year < earliest)
    return KA_FIT_NO;
  return KA_FIT_MAYBE;
}

static void
record_free (gpointer data)
{
  Record *record = data;
  g_free (record->id);
  g_free (record->name);
  g_free (record->birth);
  g_ptr_array_unref (record->sources);
  g_free (record);
}

static Record *
record_new (const char *id, const char *name, const char *birth, KaPerson *person)
{
  Record *record = g_new0 (Record, 1);
  record->id = g_strdup (id);
  record->name = g_strdup (name);
  record->birth = g_strdup (birth);
  record->person = person;
  record->sources = ka_source_list_new ();
  return record;
}

static Record *
record_for (KaPerson *person)
{
  return record_new (person->id, person->name_key != NULL ? person->name : NULL,
                     person->birth_date, person);
}

static Record *
find_record (KaSources *sources, const KaPerson *person)
{
  if (sources == NULL || person == NULL)
    return NULL;
  for (guint i = 0; i < sources->records->len; i++)
    {
      Record *record = g_ptr_array_index (sources->records, i);
      if (record->person == person)
        return record;
    }
  return NULL;
}

/* ---- what is typed ------------------------------------------------------ */

int
ka_source_parse_year (const char *text)
{
  if (text == NULL)
    return 0;
  while (g_ascii_isspace (*text))
    text++;

  int year = 0;
  guint digits = 0;
  for (; g_ascii_isdigit (*text); text++)
    {
      if (++digits > 4)
        return 0;
      year = year * 10 + (*text - '0');
    }
  while (g_ascii_isspace (*text))
    text++;
  return digits > 0 && *text == '\0' && year <= KA_SOURCE_MAX_YEAR ? year : 0;
}

char *
ka_source_clean_note (const char *text)
{
  if (text == NULL)
    return NULL;

  char *valid = g_utf8_make_valid (text, -1);
  GString *note = g_string_new (NULL);
  gboolean gap = FALSE;

  /* Pasted text may run over several lines; a note is one. */
  for (const char *p = valid; *p != '\0'; p = g_utf8_next_char (p))
    {
      gunichar c = g_utf8_get_char (p);
      if (g_unichar_isspace (c) || g_unichar_iscntrl (c))
        {
          gap = TRUE;
          continue;
        }
      if (gap && note->len > 0)
        g_string_append_c (note, ' ');
      gap = FALSE;
      g_string_append_unichar (note, c);
    }

  g_free (valid);
  if (note->len == 0)
    {
      g_string_free (note, TRUE);
      return NULL;
    }
  return g_string_free (note, FALSE);
}

/* ---- the file ---------------------------------------------------------- */

char *
ka_sources_file (const char *tree_path)
{
  return ka_tree_notes_file (tree_path, "sources");
}

static gboolean
save (KaSources *sources, GError **error)
{
  GKeyFile *keys = g_key_file_new ();
  guint n = 0;

  g_key_file_set_string (keys, TREE_GROUP, "file", sources->tree_uri);
  for (guint i = 0; i < sources->records->len; i++)
    {
      Record *record = g_ptr_array_index (sources->records, i);
      if (record->sources->len == 0)
        continue;

      char *group = g_strdup_printf (RECORD_PREFIX "%u", ++n);
      GPtrArray *years = g_ptr_array_new_with_free_func (g_free);
      GPtrArray *notes = g_ptr_array_new ();

      g_key_file_set_string (keys, group, "person-id", record->id);
      if (record->name != NULL)
        g_key_file_set_string (keys, group, "person-name", record->name);
      if (record->birth != NULL)
        g_key_file_set_string (keys, group, "person-born", record->birth);

      for (guint j = 0; j < record->sources->len; j++)
        {
          const KaSource *source = g_ptr_array_index (record->sources, j);
          g_ptr_array_add (years, g_strdup_printf ("%d", source->year));
          g_ptr_array_add (notes, source->note);
        }
      g_key_file_set_string_list (keys, group, "years", (const char *const *) years->pdata,
                                  years->len);
      g_key_file_set_string_list (keys, group, "notes", (const char *const *) notes->pdata,
                                  notes->len);

      g_ptr_array_unref (years);
      g_ptr_array_unref (notes);
      g_free (group);
    }

  gboolean saved = FALSE;
  if (n == 0)
    {
      saved = g_remove (sources->file) == 0 || !g_file_test (sources->file, G_FILE_TEST_EXISTS);
      if (!saved)
        g_set_error (error, G_FILE_ERROR, G_FILE_ERROR_FAILED,
                     "The saved sources for this tree could not be removed.");
    }
  else
    {
      char *folder = g_path_get_dirname (sources->file);
      if (g_mkdir_with_parents (folder, 0700) != 0)
        {
          int problem = errno;
          g_set_error (error, G_FILE_ERROR, g_file_error_from_errno (problem),
                       "The folder %s could not be created: %s", folder, g_strerror (problem));
        }
      else
        saved = g_key_file_save_to_file (keys, sources->file, error);
      g_free (folder);
    }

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

static void
record_read (KaSources *sources, GKeyFile *keys, const char *group)
{
  char *id = non_empty (g_key_file_get_string (keys, group, "person-id", NULL));
  if (id == NULL)
    return;

  char *name = non_empty (g_key_file_get_string (keys, group, "person-name", NULL));
  char *birth = non_empty (g_key_file_get_string (keys, group, "person-born", NULL));
  KaPerson *person = ka_tree_recognise (sources->tree, id, name, birth);
  Record *record = find_record (sources, person);

  if (record != NULL)
    /* Two saved records that turn out to be one: their sources go together. */
    sources->out_of_date = TRUE;
  else if (person != NULL)
    {
      /* A record recognised under another ID, or with its name or birth date
       * corrected, is remembered as it is now: the next change to the file
       * is then measured from here. */
      record = record_for (person);
      if (strcmp (record->id, id) != 0 || g_strcmp0 (record->name, name) != 0 ||
          g_strcmp0 (record->birth, birth) != 0)
        sources->out_of_date = TRUE;
      g_ptr_array_add (sources->records, record);
    }
  else
    {
      record = record_new (id, name, birth, NULL);
      g_ptr_array_add (sources->records, record);
    }

  gsize n_years = 0, n_notes = 0;
  char **years = g_key_file_get_string_list (keys, group, "years", &n_years, NULL);
  char **notes = g_key_file_get_string_list (keys, group, "notes", &n_notes, NULL);
  for (gsize i = 0; i < n_years && i < n_notes; i++)
    {
      int year = ka_source_parse_year (years[i]);
      char *note = ka_source_clean_note (notes[i]);
      if (year != 0 && note != NULL)
        ka_source_list_add (record->sources, year, note);
      g_free (note);
    }

  g_strfreev (years);
  g_strfreev (notes);
  g_free (id);
  g_free (name);
  g_free (birth);
}

KaSources *
ka_sources_open (KaTree *tree, const char *tree_path)
{
  KaSources *sources = g_new0 (KaSources, 1);
  char *absolute = g_canonicalize_filename (tree_path, NULL);

  sources->tree = tree;
  sources->tree_uri = g_filename_to_uri (absolute, NULL, NULL);
  if (sources->tree_uri == NULL)
    sources->tree_uri = g_strdup (absolute);
  sources->file = ka_sources_file (absolute);
  sources->records = g_ptr_array_new_with_free_func (record_free);
  g_free (absolute);

  GKeyFile *keys = g_key_file_new ();
  if (g_key_file_load_from_file (keys, sources->file, G_KEY_FILE_NONE, NULL))
    {
      char **groups = g_key_file_get_groups (keys, NULL);
      for (guint i = 0; groups[i] != NULL; i++)
        if (g_str_has_prefix (groups[i], RECORD_PREFIX))
          record_read (sources, keys, groups[i]);
      g_strfreev (groups);
    }
  g_key_file_unref (keys);

  /* Not being able to bring the file up to date loses nothing: it is read
   * the same way next time. */
  if (sources->out_of_date)
    save (sources, NULL);
  return sources;
}

void
ka_sources_free (KaSources *sources)
{
  if (sources == NULL)
    return;
  g_ptr_array_unref (sources->records);
  g_free (sources->tree_uri);
  g_free (sources->file);
  g_free (sources);
}

/* ---- looking things up ------------------------------------------------- */

guint
ka_sources_get_unmatched (KaSources *sources)
{
  guint unmatched = 0;
  for (guint i = 0; i < sources->records->len; i++)
    {
      Record *record = g_ptr_array_index (sources->records, i);
      if (record->person == NULL)
        unmatched += record->sources->len;
    }
  return unmatched;
}

guint
ka_sources_count (KaSources *sources, const KaPerson *person)
{
  Record *record = find_record (sources, person);
  return record != NULL ? record->sources->len : 0;
}

const KaSource *
ka_sources_get (KaSources *sources, const KaPerson *person, guint index)
{
  Record *record = find_record (sources, person);
  g_return_val_if_fail (record != NULL && index < record->sources->len, NULL);
  return g_ptr_array_index (record->sources, index);
}

/* ---- changes ----------------------------------------------------------- */

gboolean
ka_sources_attach (KaSources *sources, KaPerson *person, int year, const char *note,
                   GError **error)
{
  g_return_val_if_fail (person != NULL && year >= 1 && year <= KA_SOURCE_MAX_YEAR, TRUE);
  char *clean = ka_source_clean_note (note);
  g_return_val_if_fail (clean != NULL, TRUE);

  Record *record = find_record (sources, person);
  if (record == NULL)
    {
      record = record_for (person);
      g_ptr_array_add (sources->records, record);
    }
  gboolean added = ka_source_list_add (record->sources, year, clean);
  g_free (clean);
  return added ? save (sources, error) : TRUE;
}

gboolean
ka_sources_remove (KaSources *sources, KaPerson *person, int year, const char *note,
                   GError **error)
{
  Record *record = find_record (sources, person);
  int index = record != NULL && note != NULL
    ? ka_source_list_find (record->sources, year, note) : -1;

  if (index < 0)
    return TRUE;
  g_ptr_array_remove_index (record->sources, (guint) index);
  if (record->sources->len == 0)
    g_ptr_array_remove (sources->records, record);
  return save (sources, error);
}
