#include "model.h"

#include <gio/gio.h>
#include <string.h>

#define MAX_STORED_WARNINGS 20

/* ---- dates ------------------------------------------------------------- */

int
ka_date_year (const char *date)
{
  if (date == NULL)
    return 0;

  for (const char *p = date; *p != '\0';)
    {
      if (!g_ascii_isdigit (*p))
        {
          p++;
          continue;
        }
      const char *start = p;
      int value = 0;
      while (g_ascii_isdigit (*p))
        {
          if (value < 100000)
            value = value * 10 + (*p - '0');
          p++;
        }
      /* Day numbers have one or two digits; a year has three or four. */
      if (p - start == 3 || p - start == 4)
        return value;
    }
  return 0;
}

static gboolean
has_word_prefix (const char *text, const char *word)
{
  gsize n = strlen (word);
  return g_ascii_strncasecmp (text, word, n) == 0 &&
         (text[n] == '\0' || text[n] == '.' || g_ascii_isspace (text[n]));
}

/* "1850", "c. 1850", "before 1850"; NULL when the date has no year. */
static char *
date_short (const char *date)
{
  int year = ka_date_year (date);
  if (year == 0)
    return NULL;

  while (g_ascii_isspace (*date))
    date++;

  if (has_word_prefix (date, "BEF"))
    return g_strdup_printf ("before %d", year);
  if (has_word_prefix (date, "AFT"))
    return g_strdup_printf ("after %d", year);
  if (has_word_prefix (date, "ABT") || has_word_prefix (date, "EST") ||
      has_word_prefix (date, "CAL") || has_word_prefix (date, "BET") ||
      has_word_prefix (date, "FROM") || has_word_prefix (date, "TO"))
    return g_strdup_printf ("c. %d", year);
  return g_strdup_printf ("%d", year);
}

char *
ka_date_long (const char *date)
{
  static const struct { const char *from, *to; } words[] = {
    { "ABT", "about" }, { "EST", "estimated" }, { "CAL", "calculated" },
    { "BEF", "before" }, { "AFT", "after" }, { "BET", "between" },
    { "AND", "and" }, { "FROM", "from" }, { "TO", "to" },
    { "JAN", "Jan" }, { "FEB", "Feb" }, { "MAR", "Mar" }, { "APR", "Apr" },
    { "MAY", "May" }, { "JUN", "Jun" }, { "JUL", "Jul" }, { "AUG", "Aug" },
    { "SEP", "Sep" }, { "OCT", "Oct" }, { "NOV", "Nov" }, { "DEC", "Dec" },
  };

  if (date == NULL)
    return NULL;

  char **tokens = g_strsplit_set (date, " \t", -1);
  GString *out = g_string_new (NULL);
  for (char **t = tokens; *t != NULL; t++)
    {
      if (**t == '\0')
        continue;
      const char *word = *t;
      for (gsize i = 0; i < G_N_ELEMENTS (words); i++)
        if (g_ascii_strcasecmp (*t, words[i].from) == 0)
          {
            word = words[i].to;
            break;
          }
      if (out->len > 0)
        g_string_append_c (out, ' ');
      g_string_append (out, word);
    }
  g_strfreev (tokens);

  if (out->len == 0)
    {
      g_string_free (out, TRUE);
      return NULL;
    }
  return g_string_free (out, FALSE);
}

char *
ka_person_lifespan (const KaPerson *person)
{
  char *birth = date_short (person->birth_date);
  char *death = date_short (person->death_date);
  char *result = NULL;

  if (birth != NULL && death != NULL)
    result = g_strdup_printf ("%s\u2013%s", birth, death);
  else if (birth != NULL)
    result = g_strdup_printf ("b. %s", birth);
  else if (death != NULL)
    result = g_strdup_printf ("d. %s", death);

  g_free (birth);
  g_free (death);
  return result;
}

/* ---- records ----------------------------------------------------------- */

static void
person_free (gpointer data)
{
  KaPerson *p = data;
  g_free (p->id);
  g_free (p->name);
  g_free (p->name_key);
  g_free (p->birth_date);
  g_free (p->birth_place);
  g_free (p->death_date);
  g_free (p->death_place);
  g_free (p->given);
  g_free (p->surname);
  g_ptr_array_unref (p->parent_families);
  g_ptr_array_unref (p->own_families);
  g_ptr_array_unref (p->famc_ids);
  g_ptr_array_unref (p->fams_ids);
  g_free (p);
}

static void
family_free (gpointer data)
{
  KaFamily *f = data;
  g_free (f->id);
  g_ptr_array_unref (f->partners);
  g_ptr_array_unref (f->children);
  g_ptr_array_unref (f->husband_ids);
  g_ptr_array_unref (f->wife_ids);
  g_ptr_array_unref (f->child_ids);
  g_free (f);
}

static KaTree *
tree_new (void)
{
  KaTree *tree = g_new0 (KaTree, 1);
  tree->people = g_ptr_array_new_with_free_func (person_free);
  tree->families = g_ptr_array_new_with_free_func (family_free);
  tree->people_by_id = g_hash_table_new (g_str_hash, g_str_equal);
  tree->families_by_id = g_hash_table_new (g_str_hash, g_str_equal);
  tree->warnings = g_ptr_array_new_with_free_func (g_free);
  return tree;
}

void
ka_tree_free (KaTree *tree)
{
  if (tree == NULL)
    return;
  g_hash_table_unref (tree->people_by_id);
  g_hash_table_unref (tree->families_by_id);
  g_ptr_array_unref (tree->people);
  g_ptr_array_unref (tree->families);
  g_ptr_array_unref (tree->warnings);
  g_free (tree);
}

KaPerson *
ka_tree_find (KaTree *tree, const char *id)
{
  return g_hash_table_lookup (tree->people_by_id, id);
}

char *
ka_name_key (const char *name)
{
  char *normal = g_utf8_normalize (name, -1, G_NORMALIZE_ALL);
  char *key = g_utf8_casefold (normal != NULL ? normal : name, -1);
  g_free (normal);
  return key;
}

GPtrArray *
ka_tree_namesakes (KaTree *tree, KaPerson *person)
{
  GPtrArray *result = g_ptr_array_new ();
  if (person->name_key == NULL)
    return result;
  for (guint i = 0; i < tree->people->len; i++)
    {
      KaPerson *other = g_ptr_array_index (tree->people, i);
      if (other != person && other->name_key != NULL &&
          strcmp (other->name_key, person->name_key) == 0)
        g_ptr_array_add (result, other);
    }
  return result;
}

static void G_GNUC_PRINTF (2, 3)
warn (KaTree *tree, const char *format, ...)
{
  tree->n_warnings++;
  if (tree->warnings->len >= MAX_STORED_WARNINGS)
    return;
  va_list args;
  va_start (args, format);
  g_ptr_array_add (tree->warnings, g_strdup_vprintf (format, args));
  va_end (args);
}

/* ---- parsing ----------------------------------------------------------- */

typedef enum { RECORD_OTHER, RECORD_PERSON, RECORD_FAMILY } RecordKind;
typedef enum { EVENT_NONE, EVENT_NAME, EVENT_BIRTH, EVENT_DEATH } EventKind;

typedef struct {
  KaTree *tree;
  RecordKind kind;
  KaPerson *person;
  KaFamily *family;
  EventKind event;
  gboolean name_seen;
  gboolean birth_seen;
  gboolean death_seen;
} Parser;

/* "Ada /Moss/" -> "Ada Moss". Returns NULL when nothing is left. */
static char *
clean_name (const char *value)
{
  GString *out = g_string_new (NULL);
  gboolean gap = FALSE;

  for (const char *p = value; *p != '\0'; p++)
    {
      if (*p == '/' || g_ascii_isspace (*p))
        {
          gap = out->len > 0;
          continue;
        }
      if (gap)
        g_string_append_c (out, ' ');
      gap = FALSE;
      g_string_append_c (out, *p);
    }

  if (out->len == 0)
    {
      g_string_free (out, TRUE);
      return NULL;
    }
  return g_string_free (out, FALSE);
}

/* "@I1@" -> "I1". Returns NULL when the value is not a pointer. */
static char *
pointer_id (const char *value)
{
  gsize n = strlen (value);
  if (n < 3 || value[0] != '@' || value[n - 1] != '@')
    return NULL;
  return g_strndup (value + 1, n - 2);
}

static void
set_once (char **field, const char *value)
{
  if (*field == NULL && *value != '\0')
    *field = g_strdup (value);
}

static void
add_pointer (Parser *parser, GPtrArray *ids, const char *tag, const char *value,
             guint line_no)
{
  char *id = pointer_id (value);
  if (id == NULL)
    {
      warn (parser->tree, "Line %u: %s has no record ID to point to.", line_no, tag);
      return;
    }
  g_ptr_array_add (ids, id);
}

static void
begin_record (Parser *parser, const char *xref, const char *tag, guint line_no)
{
  KaTree *tree = parser->tree;

  parser->kind = RECORD_OTHER;
  parser->person = NULL;
  parser->family = NULL;
  parser->event = EVENT_NONE;
  parser->name_seen = FALSE;
  parser->birth_seen = FALSE;
  parser->death_seen = FALSE;

  gboolean is_person = strcmp (tag, "INDI") == 0;
  gboolean is_family = strcmp (tag, "FAM") == 0;
  if (!is_person && !is_family)
    return;

  if (xref == NULL || *xref == '\0')
    {
      warn (tree, "Line %u: %s record has no ID and was skipped.", line_no, tag);
      return;
    }

  if (is_person)
    {
      if (g_hash_table_contains (tree->people_by_id, xref))
        {
          warn (tree, "Line %u: a second person record uses the ID %s and was skipped.",
                line_no, xref);
          return;
        }
      KaPerson *p = g_new0 (KaPerson, 1);
      p->id = g_strdup (xref);
      p->parent_families = g_ptr_array_new ();
      p->own_families = g_ptr_array_new ();
      p->famc_ids = g_ptr_array_new_with_free_func (g_free);
      p->fams_ids = g_ptr_array_new_with_free_func (g_free);
      p->index = tree->people->len;
      g_ptr_array_add (tree->people, p);
      g_hash_table_insert (tree->people_by_id, p->id, p);
      parser->kind = RECORD_PERSON;
      parser->person = p;
    }
  else
    {
      if (g_hash_table_contains (tree->families_by_id, xref))
        {
          warn (tree, "Line %u: a second family record uses the ID %s and was skipped.",
                line_no, xref);
          return;
        }
      KaFamily *f = g_new0 (KaFamily, 1);
      f->id = g_strdup (xref);
      f->partners = g_ptr_array_new ();
      f->children = g_ptr_array_new ();
      f->husband_ids = g_ptr_array_new_with_free_func (g_free);
      f->wife_ids = g_ptr_array_new_with_free_func (g_free);
      f->child_ids = g_ptr_array_new_with_free_func (g_free);
      g_ptr_array_add (tree->families, f);
      g_hash_table_insert (tree->families_by_id, f->id, f);
      parser->kind = RECORD_FAMILY;
      parser->family = f;
    }
}

static void
person_line (Parser *parser, int level, const char *tag, const char *value,
             guint line_no)
{
  KaPerson *p = parser->person;

  if (level == 1)
    {
      parser->event = EVENT_NONE;
      if (strcmp (tag, "NAME") == 0)
        {
          /* Later NAME structures are alternative names; the first is primary. */
          if (!parser->name_seen)
            {
              parser->event = EVENT_NAME;
              p->name = clean_name (value);
            }
          parser->name_seen = TRUE;
        }
      else if (strcmp (tag, "SEX") == 0)
        {
          if (g_ascii_toupper (value[0]) == 'M')
            p->sex = KA_SEX_MALE;
          else if (g_ascii_toupper (value[0]) == 'F')
            p->sex = KA_SEX_FEMALE;
        }
      else if (strcmp (tag, "BIRT") == 0)
        {
          if (!parser->birth_seen)
            parser->event = EVENT_BIRTH;
          parser->birth_seen = TRUE;
        }
      else if (strcmp (tag, "DEAT") == 0)
        {
          if (!parser->death_seen)
            parser->event = EVENT_DEATH;
          parser->death_seen = TRUE;
        }
      else if (strcmp (tag, "FAMC") == 0)
        add_pointer (parser, p->famc_ids, tag, value, line_no);
      else if (strcmp (tag, "FAMS") == 0)
        add_pointer (parser, p->fams_ids, tag, value, line_no);
    }
  else if (level == 2)
    {
      gboolean is_date = strcmp (tag, "DATE") == 0;
      gboolean is_place = strcmp (tag, "PLAC") == 0;
      switch (parser->event)
        {
        case EVENT_BIRTH:
          if (is_date)
            set_once (&p->birth_date, value);
          else if (is_place)
            set_once (&p->birth_place, value);
          break;
        case EVENT_DEATH:
          if (is_date)
            set_once (&p->death_date, value);
          else if (is_place)
            set_once (&p->death_place, value);
          break;
        case EVENT_NAME:
          if (strcmp (tag, "GIVN") == 0)
            set_once (&p->given, value);
          else if (strcmp (tag, "SURN") == 0)
            set_once (&p->surname, value);
          break;
        case EVENT_NONE:
          break;
        }
    }
}

static void
family_line (Parser *parser, int level, const char *tag, const char *value,
             guint line_no)
{
  KaFamily *f = parser->family;

  if (level != 1)
    return;
  if (strcmp (tag, "HUSB") == 0)
    add_pointer (parser, f->husband_ids, tag, value, line_no);
  else if (strcmp (tag, "WIFE") == 0)
    add_pointer (parser, f->wife_ids, tag, value, line_no);
  else if (strcmp (tag, "CHIL") == 0)
    add_pointer (parser, f->child_ids, tag, value, line_no);
}

/* Parses one "level [@id@] TAG [value]" line in place. Returns FALSE for
 * lines that do not have that shape. */
static gboolean
split_line (char *line, int *level, char **xref, char **tag, char **value)
{
  char *p = line;

  if (!g_ascii_isdigit (*p))
    return FALSE;
  int n = 0;
  while (g_ascii_isdigit (*p))
    {
      if (n < 1000)
        n = n * 10 + (*p - '0');
      p++;
    }
  if (*p != ' ' && *p != '\t')
    return FALSE;
  while (*p == ' ' || *p == '\t')
    p++;

  *xref = NULL;
  if (*p == '@')
    {
      char *end = strchr (p + 1, '@');
      if (end == NULL)
        return FALSE;
      *end = '\0';
      *xref = p + 1;
      p = end + 1;
      while (*p == ' ' || *p == '\t')
        p++;
    }

  if (*p == '\0')
    return FALSE;
  *tag = p;
  while (*p != '\0' && *p != ' ' && *p != '\t')
    {
      *p = g_ascii_toupper (*p);
      p++;
    }
  if (*p != '\0')
    *p++ = '\0';
  *value = g_strstrip (p);
  *level = n;
  return TRUE;
}

static gboolean
array_contains (GPtrArray *array, gconstpointer item)
{
  return g_ptr_array_find (array, item, NULL);
}

static void
link_partner (KaTree *tree, KaFamily *family, KaPerson *person)
{
  if (array_contains (family->children, person))
    {
      warn (tree, "%s (%s) is listed as both a partner and a child in family %s; "
            "the partner link was ignored.", person->name, person->id, family->id);
      return;
    }
  if (!array_contains (family->partners, person))
    g_ptr_array_add (family->partners, person);
  if (!array_contains (person->own_families, family))
    g_ptr_array_add (person->own_families, family);
}

static void
link_child (KaTree *tree, KaFamily *family, KaPerson *person)
{
  if (array_contains (family->partners, person))
    {
      warn (tree, "%s (%s) is listed as both a partner and a child in family %s; "
            "the child link was ignored.", person->name, person->id, family->id);
      return;
    }
  if (!array_contains (family->children, person))
    g_ptr_array_add (family->children, person);
  if (!array_contains (person->parent_families, family))
    g_ptr_array_add (person->parent_families, family);
}

static void
link_family_ids (KaTree *tree, KaFamily *family, GPtrArray *ids, gboolean as_child,
                 gboolean husband, gboolean wife)
{
  for (guint i = 0; i < ids->len; i++)
    {
      const char *id = g_ptr_array_index (ids, i);
      KaPerson *person = ka_tree_find (tree, id);
      if (person == NULL)
        {
          warn (tree, "Family %s points to a person %s who is not in the file.",
                family->id, id);
          continue;
        }
      if (as_child)
        link_child (tree, family, person);
      else
        link_partner (tree, family, person);
      person->husband_role |= husband;
      person->wife_role |= wife;
    }
  g_ptr_array_set_size (ids, 0);
}

static void
link_person_ids (KaTree *tree, KaPerson *person, GPtrArray *ids, gboolean as_child)
{
  for (guint i = 0; i < ids->len; i++)
    {
      const char *id = g_ptr_array_index (ids, i);
      KaFamily *family = g_hash_table_lookup (tree->families_by_id, id);
      if (family == NULL)
        {
          warn (tree, "%s (%s) points to a family %s that is not in the file.",
                person->name, person->id, id);
          continue;
        }
      if (as_child)
        link_child (tree, family, person);
      else
        link_partner (tree, family, person);
    }
  g_ptr_array_set_size (ids, 0);
}

static void
finish_tree (KaTree *tree)
{
  for (guint i = 0; i < tree->people->len; i++)
    {
      KaPerson *p = g_ptr_array_index (tree->people, i);

      if (p->name == NULL && (p->given != NULL || p->surname != NULL))
        {
          char *joined = g_strconcat (p->given ? p->given : "", " ",
                                      p->surname ? p->surname : "", NULL);
          p->name = clean_name (joined);
          g_free (joined);
        }
      if (p->name != NULL)
        p->name_key = ka_name_key (p->name);
      else
        p->name = g_strdup ("Unnamed person");

      p->birth_year = ka_date_year (p->birth_date);
      p->death_year = ka_date_year (p->death_date);
    }

  /* A link counts when either side records it: some files list a child only
   * in the family record, others only in the person record. */
  for (guint i = 0; i < tree->families->len; i++)
    {
      KaFamily *f = g_ptr_array_index (tree->families, i);
      link_family_ids (tree, f, f->husband_ids, FALSE, TRUE, FALSE);
      link_family_ids (tree, f, f->wife_ids, FALSE, FALSE, TRUE);
      link_family_ids (tree, f, f->child_ids, TRUE, FALSE, FALSE);
    }
  for (guint i = 0; i < tree->people->len; i++)
    {
      KaPerson *p = g_ptr_array_index (tree->people, i);
      link_person_ids (tree, p, p->famc_ids, TRUE);
      link_person_ids (tree, p, p->fams_ids, FALSE);

      if (p->sex == KA_SEX_UNKNOWN && p->husband_role != p->wife_role)
        p->sex = p->husband_role ? KA_SEX_MALE : KA_SEX_FEMALE;
    }
}

/* GEDCOM files are usually UTF-8, but older exports use UTF-16 or a
 * single-byte encoding. */
static char *
text_to_utf8 (const char *data, gsize length, GError **error)
{
  const guchar *bytes = (const guchar *) data;

  if (length >= 2 && ((bytes[0] == 0xFF && bytes[1] == 0xFE) ||
                      (bytes[0] == 0xFE && bytes[1] == 0xFF)))
    return g_convert (data, length, "UTF-8", "UTF-16", NULL, NULL, error);

  if (length >= 3 && bytes[0] == 0xEF && bytes[1] == 0xBB && bytes[2] == 0xBF)
    {
      data += 3;
      length -= 3;
    }

  if (memchr (data, '\0', length) != NULL)
    {
      g_set_error_literal (error, G_IO_ERROR, G_IO_ERROR_INVALID_DATA,
                           "This is not a text file, so it cannot be a GEDCOM family tree.");
      return NULL;
    }

  if (g_utf8_validate (data, length, NULL))
    return g_strndup (data, length);

  char *converted = g_convert (data, length, "UTF-8", "WINDOWS-1252", NULL, NULL, NULL);
  if (converted == NULL)
    converted = g_convert (data, length, "UTF-8", "ISO-8859-1", NULL, NULL, error);
  return converted;
}

KaTree *
ka_tree_parse (const char *data, gssize length, GError **error)
{
  g_return_val_if_fail (data != NULL, NULL);

  if (length < 0)
    length = strlen (data);

  char *text = text_to_utf8 (data, length, error);
  if (text == NULL)
    return NULL;

  KaTree *tree = tree_new ();
  Parser parser = { .tree = tree };
  guint line_no = 0;
  guint bad_lines = 0;
  guint good_lines = 0;

  for (char *cursor = text; *cursor != '\0';)
    {
      char *line = cursor;
      gsize n = strcspn (cursor, "\r\n");
      cursor += n;
      if (cursor[0] == '\r' && cursor[1] == '\n')
        cursor++;
      if (*cursor != '\0')
        cursor++;
      line[n] = '\0';
      line_no++;

      line = g_strstrip (line);
      if (*line == '\0')
        continue;

      int level;
      char *xref, *tag, *value;
      if (!split_line (line, &level, &xref, &tag, &value))
        {
          bad_lines++;
          warn (tree, "Line %u is not a GEDCOM line and was skipped.", line_no);
          continue;
        }
      good_lines++;

      if (level == 0)
        begin_record (&parser, xref, tag, line_no);
      else if (parser.kind == RECORD_PERSON)
        person_line (&parser, level, tag, value, line_no);
      else if (parser.kind == RECORD_FAMILY)
        family_line (&parser, level, tag, value, line_no);
    }
  g_free (text);

  if (tree->people->len == 0)
    {
      if (good_lines == 0 || bad_lines > good_lines)
        g_set_error_literal (error, G_IO_ERROR, G_IO_ERROR_INVALID_DATA,
                             "This does not look like a GEDCOM family tree.");
      else
        g_set_error_literal (error, G_IO_ERROR, G_IO_ERROR_INVALID_DATA,
                             "This GEDCOM file does not contain any people.");
      ka_tree_free (tree);
      return NULL;
    }

  finish_tree (tree);
  return tree;
}

KaTree *
ka_tree_load_file (const char *path, GError **error)
{
  char *data = NULL;
  gsize length = 0;

  if (!g_file_get_contents (path, &data, &length, error))
    return NULL;

  KaTree *tree = ka_tree_parse (data, length, error);
  g_free (data);
  return tree;
}
