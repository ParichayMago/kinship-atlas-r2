#include "compare.h"

#include <string.h>

#include "kinship.h"

const char *
ka_section_title (KaSection section)
{
  switch (section)
    {
    case KA_SECTION_PARENTS:  return "Parents";
    case KA_SECTION_SIBLINGS: return "Siblings";
    case KA_SECTION_EVENTS:   return "Life events";
    case KA_SECTION_SOURCES:  return "Sources";
    case KA_N_SECTIONS:       break;
    }
  return "";
}

gboolean
ka_match_is_difference (KaMatch match)
{
  return match == KA_MATCH_DIFFERENT || match == KA_MATCH_ONLY_FIRST ||
         match == KA_MATCH_ONLY_SECOND;
}

static void
row_free (gpointer data)
{
  KaCompareRow *row = data;
  g_free (row->sides[0].text);
  g_free (row->sides[1].text);
  g_free (row);
}

/* ---- parents and siblings ---------------------------------------------- */

static GPtrArray *
in_group (GPtrArray *relatives, KaGroup group)
{
  GPtrArray *found = g_ptr_array_new ();
  for (guint i = 0; i < relatives->len; i++)
    {
      KaRelative *relative = g_ptr_array_index (relatives, i);
      if (relative->group == group)
        g_ptr_array_add (found, relative);
    }
  return found;
}

static gboolean
are_namesakes (const KaPerson *a, const KaPerson *b)
{
  return a->name_key != NULL && b->name_key != NULL && strcmp (a->name_key, b->name_key) == 0;
}

/* The row's relative, or the first record's where each side has its own. */
static const KaPerson *
row_person (const KaCompareRow *row)
{
  return row->sides[0].person != NULL ? row->sides[0].person : row->sides[1].person;
}

/* Eldest first; people with no recorded birth year go last. */
static int
compare_rows (gconstpointer a, gconstpointer b)
{
  const KaPerson *pa = row_person (*(const KaCompareRow *const *) a);
  const KaPerson *pb = row_person (*(const KaCompareRow *const *) b);

  if (pa->birth_year != pb->birth_year)
    {
      if (pa->birth_year == 0)
        return 1;
      if (pb->birth_year == 0)
        return -1;
      return pa->birth_year < pb->birth_year ? -1 : 1;
    }
  if (pa->index != pb->index)
    return pa->index < pb->index ? -1 : 1;
  return 0;
}

static void
add_relative_row (GPtrArray *rows, KaSection section, KaRelative *first, KaRelative *second,
                  KaMatch match)
{
  KaRelative *relatives[2] = { first, second };
  KaCompareRow *row = g_new0 (KaCompareRow, 1);

  row->section = section;
  row->match = match;
  for (int side = 0; side < 2; side++)
    if (relatives[side] != NULL)
      {
        row->sides[side].person = relatives[side]->person;
        row->sides[side].text = g_strdup (relatives[side]->label);
      }
  g_ptr_array_add (rows, row);
}

typedef enum {
  PAIR_SAME_RECORD,
  PAIR_EACH_OTHER,
  PAIR_NAME_AND_YEAR,   /* one name, and one birth year recorded for both */
  PAIR_NAME_UNDATED,    /* one name, and no birth year for either */
  PAIR_NAME,            /* one name, and a birth year for one of them only */
  N_PAIRINGS
} Pairing;

static gboolean
pairs_as (Pairing pairing, const KaPerson *a, const KaPerson *b, const KaPerson *first,
          const KaPerson *second)
{
  /* The records compared are never taken for anyone's namesake: that they
   * share a name is why they are being compared. */
  gboolean compared = a == first || a == second || b == first || b == second;

  switch (pairing)
    {
    case PAIR_SAME_RECORD:
      return a == b;
    case PAIR_EACH_OTHER:
      return a == second && b == first;
    case PAIR_NAME_AND_YEAR:
      return !compared && are_namesakes (a, b) && a->birth_year != 0 &&
             a->birth_year == b->birth_year;
    case PAIR_NAME_UNDATED:
      return !compared && are_namesakes (a, b) && a->birth_year == 0 && b->birth_year == 0;
    case PAIR_NAME:
      return !compared && are_namesakes (a, b) && (a->birth_year == 0 || b->birth_year == 0);
    case N_PAIRINGS:
      break;
    }
  return FALSE;
}

static void
compare_group (GPtrArray *rows, KaSection section, KaGroup group, KaPerson *first,
               GPtrArray *first_relatives, KaPerson *second, GPtrArray *second_relatives)
{
  static const KaMatch matches[N_PAIRINGS] = {
    [PAIR_SAME_RECORD] = KA_MATCH_SAME,
    [PAIR_EACH_OTHER] = KA_MATCH_EACH_OTHER,
    [PAIR_NAME_AND_YEAR] = KA_MATCH_CLOSE,
    [PAIR_NAME_UNDATED] = KA_MATCH_CLOSE,
    [PAIR_NAME] = KA_MATCH_CLOSE,
  };
  GPtrArray *ours = in_group (first_relatives, group);
  GPtrArray *theirs = in_group (second_relatives, group);
  GPtrArray *found = g_ptr_array_new ();

  /* The surest pairings are made first, so that a looser one cannot take a
   * relative away from a better match. */
  for (int pairing = 0; pairing < N_PAIRINGS; pairing++)
    for (guint i = 0; i < ours->len; i++)
      {
        KaRelative *a = g_ptr_array_index (ours, i);
        if (a == NULL)
          continue;
        for (guint j = 0; j < theirs->len; j++)
          {
            KaRelative *b = g_ptr_array_index (theirs, j);
            if (b == NULL || !pairs_as (pairing, a->person, b->person, first, second))
              continue;
            add_relative_row (found, section, a, b, matches[pairing]);
            ours->pdata[i] = NULL;
            theirs->pdata[j] = NULL;
            break;
          }
      }

  for (guint i = 0; i < ours->len; i++)
    if (g_ptr_array_index (ours, i) != NULL)
      add_relative_row (found, section, g_ptr_array_index (ours, i), NULL, KA_MATCH_ONLY_FIRST);
  for (guint j = 0; j < theirs->len; j++)
    if (g_ptr_array_index (theirs, j) != NULL)
      add_relative_row (found, section, NULL, g_ptr_array_index (theirs, j),
                        KA_MATCH_ONLY_SECOND);

  g_ptr_array_sort (found, compare_rows);
  g_ptr_array_extend_and_steal (rows, found);
  g_ptr_array_unref (ours);
  g_ptr_array_unref (theirs);
}

/* ---- life events ------------------------------------------------------- */

#define BIRTH_DATE "Birth date"
#define BIRTHPLACE "Birthplace"
#define DEATH_DATE "Death date"
#define DEATH_PLACE "Place of death"

static KaMatch
compare_dates (const char *first, const char *second)
{
  char *a = ka_date_long (first);
  char *b = ka_date_long (second);
  KaMatch match = KA_MATCH_DIFFERENT;

  if (g_ascii_strcasecmp (a, b) == 0)
    match = KA_MATCH_SAME;
  else
    {
      int a_from, a_to, b_from, b_to;
      ka_date_year_bounds (first, &a_from, &a_to);
      ka_date_year_bounds (second, &b_from, &b_to);
      if ((a_from != 0 || a_to != 0) && a_from == b_from && a_to == b_to)
        match = KA_MATCH_CLOSE;
    }
  g_free (a);
  g_free (b);
  return match;
}

static KaMatch
compare_places (const char *first, const char *second)
{
  char *a = ka_name_key (first);
  char *b = ka_name_key (second);
  KaMatch match = strcmp (a, b) == 0 ? KA_MATCH_SAME : KA_MATCH_DIFFERENT;
  g_free (a);
  g_free (b);
  return match;
}

static void
compare_detail (GPtrArray *rows, const char *detail, const char *first, const char *second,
                gboolean is_date)
{
  char *texts[2] = { is_date ? ka_date_long (first) : g_strdup (first),
                     is_date ? ka_date_long (second) : g_strdup (second) };

  if (texts[0] == NULL && texts[1] == NULL)
    return;

  KaCompareRow *row = g_new0 (KaCompareRow, 1);
  row->section = KA_SECTION_EVENTS;
  row->detail = detail;
  row->sides[0].text = texts[0];
  row->sides[1].text = texts[1];
  if (texts[1] == NULL)
    row->match = KA_MATCH_ONLY_FIRST;
  else if (texts[0] == NULL)
    row->match = KA_MATCH_ONLY_SECOND;
  else
    row->match = is_date ? compare_dates (first, second) : compare_places (first, second);
  g_ptr_array_add (rows, row);
}

/* ---- sources ----------------------------------------------------------- */

static void
add_source_row (GPtrArray *rows, int side, const KaHeldSource *source)
{
  KaCompareRow *row = g_new0 (KaCompareRow, 1);

  row->section = KA_SECTION_SOURCES;
  row->match = KA_MATCH_APART;
  row->year = source->year;
  row->from_lineup = source->lineup != NULL;
  row->sides[side].text = g_strdup (source->note);
  g_ptr_array_add (rows, row);
}

/* Both lists (KaHeldSource*) are earliest first, and so is the result. */
static void
list_sources (GPtrArray *rows, GPtrArray *first, GPtrArray *second)
{
  guint i = 0, j = 0;

  while (i < first->len || j < second->len)
    {
      const KaHeldSource *a = i < first->len ? g_ptr_array_index (first, i) : NULL;
      const KaHeldSource *b = j < second->len ? g_ptr_array_index (second, j) : NULL;

      if (b == NULL || (a != NULL && a->year <= b->year))
        {
          add_source_row (rows, 0, a);
          i++;
        }
      else
        {
          add_source_row (rows, 1, b);
          j++;
        }
    }
}

/* ---- the comparison ---------------------------------------------------- */

GPtrArray *
ka_compare_households (KaPerson *first, GPtrArray *first_relatives, KaPerson *second,
                       GPtrArray *second_relatives)
{
  GPtrArray *rows = g_ptr_array_new_with_free_func (row_free);

  compare_group (rows, KA_SECTION_PARENTS, KA_GROUP_PARENTS, first, first_relatives, second,
                 second_relatives);
  compare_group (rows, KA_SECTION_SIBLINGS, KA_GROUP_SIBLINGS, first, first_relatives, second,
                 second_relatives);

  compare_detail (rows, BIRTH_DATE, first->birth_date, second->birth_date, TRUE);
  compare_detail (rows, BIRTHPLACE, first->birth_place, second->birth_place, FALSE);
  compare_detail (rows, DEATH_DATE, first->death_date, second->death_date, TRUE);
  compare_detail (rows, DEATH_PLACE, first->death_place, second->death_place, FALSE);
  return rows;
}

/* ---- what tells them apart --------------------------------------------- */

/* "a", "a and b", "a, b and c". */
static char *
in_words (GPtrArray *items)
{
  GString *text = g_string_new (NULL);

  for (guint i = 0; i < items->len; i++)
    {
      if (i > 0)
        g_string_append (text, i + 1 < items->len ? ", " : " and ");
      g_string_append (text, g_ptr_array_index (items, i));
    }
  return g_string_free (text, FALSE);
}

/* How far apart two dates are, when each names one year: "born 54 years
 * apart (1850 and c. 1904)". A date that allows a span of years, or none,
 * is only said to differ. */
static char *
years_apart (const char *verb, const char *otherwise, const char *first, const char *second)
{
  int from[2], to[2];

  ka_date_year_bounds (first, &from[0], &to[0]);
  ka_date_year_bounds (second, &from[1], &to[1]);
  if (from[0] == 0 || from[1] == 0 || from[0] != to[0] || from[1] != to[1] || from[0] == from[1])
    return g_strdup (otherwise);

  int apart = ABS (from[0] - from[1]);
  char *a = ka_date_short (first);
  char *b = ka_date_short (second);
  char *text = g_strdup_printf ("%s %d year%s apart (%s and %s)", verb, apart,
                                apart == 1 ? "" : "s", a, b);
  g_free (a);
  g_free (b);
  return text;
}

/* What two relatives are to each other, from what each is to the other:
 * "sister" when both are, or else no more than both say. */
static char *
mutual_relation (const KaCompareRow *row)
{
  const char *ours = row->sides[0].text != NULL ? row->sides[0].text : "";
  const char *theirs = row->sides[1].text != NULL ? row->sides[1].text : "";

  if (g_ascii_strcasecmp (ours, theirs) == 0 && *ours != '\0')
    return g_utf8_strdown (ours, -1);
  if (row->section == KA_SECTION_PARENTS)
    return g_strdup ("parent");
  return g_strdup (g_str_has_prefix (ours, "Half-") && g_str_has_prefix (theirs, "Half-")
                   ? "half-sibling" : "sibling");
}

/* The parents, or the siblings, of the two records. */
typedef struct {
  guint only[2];          /* the ones not paired across the two */
  const char *labels[2];  /* the relationship of the last of those */
  guint paired;           /* the ones both have, bar each other */
  guint others[2];        /* everyone each has beside its unpaired ones */
} Unpaired;

/* Whether both records have a parent or sibling in common who is this to
 * one of them. */
static gboolean
share_a (GPtrArray *rows, KaSection section, const char *label)
{
  for (guint i = 0; i < rows->len; i++)
    {
      const KaCompareRow *row = g_ptr_array_index (rows, i);
      if (row->section == section && row->sides[0].text != NULL && row->sides[1].text != NULL &&
          (strcmp (row->sides[0].text, label) == 0 || strcmp (row->sides[1].text, label) == 0))
        return TRUE;
    }
  return FALSE;
}

char *
ka_compare_tells_apart (const KaPerson *first, const KaPerson *second, GPtrArray *rows)
{
  static const char *const kinds[][2] = {
    [KA_SECTION_PARENTS] = { "parent", "parents" },
    [KA_SECTION_SIBLINGS] = { "sibling", "siblings" },
  };
  const KaPerson *people[2] = { first, second };
  /* A date and a place go together as "a birth" when both are one-sided. */
  static const char *const details[] = { BIRTH_DATE, BIRTHPLACE, DEATH_DATE, DEATH_PLACE };
  static const char *const events[2] = { "a birth", "a death" };
  Unpaired unpaired[G_N_ELEMENTS (kinds)] = { 0 };
  gboolean recorded[2][G_N_ELEMENTS (details)] = { 0 };
  GPtrArray *clauses = g_ptr_array_new_with_free_func (g_free);
  GPtrArray *disagree = g_ptr_array_new ();
  GPtrArray *more = g_ptr_array_new ();
  GPtrArray *has[2] = { g_ptr_array_new_with_free_func (g_free),
                        g_ptr_array_new_with_free_func (g_free) };

  for (guint i = 0; i < rows->len; i++)
    {
      const KaCompareRow *row = g_ptr_array_index (rows, i);
      int side = row->match == KA_MATCH_ONLY_FIRST ? 0 : 1;
      gboolean one_sided = row->match == KA_MATCH_ONLY_FIRST ||
                           row->match == KA_MATCH_ONLY_SECOND;

      if (row->section == KA_SECTION_PARENTS || row->section == KA_SECTION_SIBLINGS)
        {
          Unpaired *group = &unpaired[row->section];
          const char *label = row->sides[one_sided ? side : 0].text;
          char *relation = row->match == KA_MATCH_EACH_OTHER
            ? mutual_relation (row) : g_utf8_strdown (label != NULL ? label : "relative", -1);

          if (row->match == KA_MATCH_EACH_OTHER)
            {
              g_ptr_array_add (clauses,
                               g_strdup_printf ("each is the other\u2019s %s", relation));
              group->others[0]++;
              group->others[1]++;
            }
          else if (one_sided && row->sides[side].person == people[1 - side])
            {
              g_ptr_array_add (clauses,
                               g_strdup_printf ("%s is %s\u2019s %s", people[1 - side]->id,
                                                people[side]->id, relation));
              group->others[side]++;
            }
          else if (one_sided)
            {
              group->only[side]++;
              group->labels[side] = label;
            }
          else
            {
              group->paired++;
              group->others[0]++;
              group->others[1]++;
            }
          g_free (relation);
        }
      else if (row->section == KA_SECTION_EVENTS && one_sided)
        {
          for (guint detail = 0; detail < G_N_ELEMENTS (details); detail++)
            if (strcmp (row->detail, details[detail]) == 0)
              recorded[side][detail] = TRUE;
        }
      else if (row->section == KA_SECTION_EVENTS && row->match == KA_MATCH_DIFFERENT)
        {
          if (strcmp (row->detail, BIRTH_DATE) == 0)
            g_ptr_array_add (clauses, years_apart ("born", "different birth dates",
                                                   first->birth_date, second->birth_date));
          else if (strcmp (row->detail, DEATH_DATE) == 0)
            g_ptr_array_add (disagree, years_apart ("died", "different death dates",
                                                    first->death_date, second->death_date));
          else if (strcmp (row->detail, BIRTHPLACE) == 0)
            g_ptr_array_add (disagree, g_strdup ("born in different places"));
          else
            g_ptr_array_add (disagree, g_strdup ("died in different places"));
        }
    }

  for (guint kind = 0; kind < G_N_ELEMENTS (kinds); kind++)
    {
      const Unpaired *group = &unpaired[kind];

      if (group->only[0] > 0 && group->only[1] > 0)
        {
          /* One parent apiece, of one relationship, is "different mothers",
           * unless they have a mother in common besides. A sister apiece is
           * not "different sisters": there may be more sisters than these. */
          char *relation = g_utf8_strdown (group->labels[0] != NULL ? group->labels[0] : "", -1);
          char *theirs = g_strdup_printf ("%ss", relation);
          const char *whose = kinds[kind][1];

          if (kind == KA_SECTION_PARENTS && group->only[0] == 1 && group->only[1] == 1 &&
              *relation != '\0' && g_strcmp0 (group->labels[0], group->labels[1]) == 0 &&
              strcmp (theirs, whose) != 0 && !share_a (rows, (KaSection) kind, group->labels[0]))
            whose = theirs;
          g_ptr_array_add (clauses,
                           g_strdup_printf ("%s %s",
                                            group->paired > 0 && whose != theirs
                                              ? "some different" : "different",
                                            whose));
          g_free (theirs);
          g_free (relation);
          continue;
        }
      for (int side = 0; side < 2; side++)
        {
          guint count = group->only[side];
          if (count == 0)
            continue;
          /* "Only I5 has parents" where the other has none at all. */
          if (group->others[1 - side] == 0)
            g_ptr_array_add (has[side], count + group->others[side] == 1
                                          ? g_strdup_printf ("a %s", kinds[kind][0])
                                          : g_strdup (kinds[kind][1]));
          else if (count == 1)
            g_ptr_array_add (more, g_strdup_printf ("%s has another %s", people[side]->id,
                                                    kinds[kind][0]));
          else
            g_ptr_array_add (more, g_strdup_printf ("%s has %u more %s", people[side]->id, count,
                                                    kinds[kind][1]));
        }
    }

  g_ptr_array_extend_and_steal (clauses, disagree);
  g_ptr_array_extend_and_steal (clauses, more);
  for (int side = 0; side < 2; side++)
    {
      for (guint detail = 0; detail < G_N_ELEMENTS (details); detail++)
        {
          if (!recorded[side][detail])
            continue;
          if (detail % 2 == 0 && recorded[side][detail + 1])
            g_ptr_array_add (has[side], g_strdup (events[detail++ / 2]));
          else
            {
              char *what = g_utf8_strdown (details[detail], -1);
              g_ptr_array_add (has[side], g_strdup_printf ("a %s", what));
              g_free (what);
            }
        }
      if (has[side]->len > 0)
        {
          char *what = in_words (has[side]);
          g_ptr_array_add (clauses,
                           g_strdup_printf ("only %s has %s on record", people[side]->id, what));
          g_free (what);
        }
      g_ptr_array_unref (has[side]);
    }

  GString *line = g_string_new (clauses->len > 0 ? "What tells them apart: "
                                                 : "Nothing on record here tells them apart");
  for (guint i = 0; i < clauses->len; i++)
    g_string_append_printf (line, "%s%s", i > 0 ? "; " : "",
                            (const char *) g_ptr_array_index (clauses, i));
  g_ptr_array_unref (clauses);
  return g_string_free (line, FALSE);
}

GPtrArray *
ka_lineups_compare (KaLineups *lineups, KaSources *sources, KaLineup *lineup, guint first,
                    guint second)
{
  g_return_val_if_fail (first < lineup->candidates->len, NULL);
  g_return_val_if_fail (second < lineup->candidates->len, NULL);

  KaPerson *a = ((KaLineupRecord *) g_ptr_array_index (lineup->candidates, first))->person;
  KaPerson *b = ((KaLineupRecord *) g_ptr_array_index (lineup->candidates, second))->person;
  if (first == second || a == NULL || b == NULL)
    return NULL;

  GPtrArray *ours = ka_lineups_relatives (lineups, lineup, first);
  GPtrArray *theirs = ka_lineups_relatives (lineups, lineup, second);
  GPtrArray *rows = ka_compare_households (a, ours, b, theirs);
  g_ptr_array_unref (ours);
  g_ptr_array_unref (theirs);

  ours = ka_lineups_sources_of (lineups, sources, a);
  theirs = ka_lineups_sources_of (lineups, sources, b);
  list_sources (rows, ours, theirs);
  g_ptr_array_unref (ours);
  g_ptr_array_unref (theirs);
  return rows;
}
