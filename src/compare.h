#ifndef KA_COMPARE_H
#define KA_COMPARE_H

#include "lineup.h"

/* Two records set side by side, to judge whether they could be one person:
 * the household each grew up in, which is its parents and its siblings, and
 * the events of each life. What the two have in common shares a row. What
 * only one of them has is a row with nothing on the other side, and that is
 * a difference between them.
 *
 * The sources each record has come last. A source is attached to one record
 * and says nothing about the other, so sources are listed, not compared:
 * each is a row of its own on its record's side. */

typedef enum {
  KA_SECTION_PARENTS,
  KA_SECTION_SIBLINGS,
  KA_SECTION_EVENTS,
  KA_SECTION_SOURCES,
  KA_N_SECTIONS
} KaSection;

typedef enum {
  KA_MATCH_SAME,         /* one record on both sides, or one date or place */
  KA_MATCH_EACH_OTHER,   /* the two records compared, each in the other's household */
  KA_MATCH_CLOSE,        /* two records with one name, whose birth years do not
                          * disagree; or two dates that allow the same years */
  KA_MATCH_DIFFERENT,    /* both sides say something, and not the same thing */
  KA_MATCH_ONLY_FIRST,   /* the second record has nothing to set beside it */
  KA_MATCH_ONLY_SECOND,
  KA_MATCH_APART         /* a source: it belongs to the side it is on, and is
                          * never set beside a source of the other record */
} KaMatch;

typedef struct {
  KaPerson *person;  /* the relative; NULL in a life event, and where this
                      * side has nothing */
  char *text;        /* the relationship, "Mother"; what is recorded of the
                      * event, "12 Jan 1850"; or the note of the source. NULL
                      * where this side has nothing */
} KaCompareSide;

typedef struct {
  KaSection section;
  const char *detail;      /* what of a life this is, "Birth date"; NULL for a
                            * relative */
  KaCompareSide sides[2];  /* the first record's, then the second's */
  KaMatch match;
  int year;                /* for a source: the year it dates from */
  gboolean from_lineup;    /* for a source: it came to the record with a
                            * line-up in which the record was chosen */
} KaCompareRow;

const char *ka_section_title (KaSection section);

/* Whether a row is a difference between the two records: one side has
 * something the other lacks, or they say different things. A source is
 * not: each record has its own. */
gboolean ka_match_is_difference (KaMatch match);

/* Compares `first` and `second`, whose relatives are given as ka_relatives
 * lists them. The rows come a section at a time: parents and siblings
 * eldest first, then the life events. Relatives are paired when they are one
 * record, or failing that when they share a name and their birth years do
 * not disagree; a namesake born in another year is someone else. A section
 * in which neither record has anything has no rows. Free with
 * g_ptr_array_unref (KaCompareRow*). */
GPtrArray *ka_compare_households (KaPerson *first, GPtrArray *first_relatives,
                                  KaPerson *second, GPtrArray *second_relatives);

/* One line on what tells `first` and `second` apart, from the rows of their
 * comparison: "What tells them apart: born 54 years apart (1850 and 1904);
 * only I5 has parents on record". What settles it comes first: that one is
 * the other's relative, then that their births disagree; then where the two
 * households and the other life events disagree; and last what only one of
 * them has anything of. Sources are not in it: a source is not compared, so
 * it tells nothing apart. "Nothing on record here tells them apart" when no
 * row is a difference and the two are not each other's sibling. Free with
 * g_free. */
char *ka_compare_tells_apart (const KaPerson *first, const KaPerson *second, GPtrArray *rows);

/* Compares two candidates of a line-up, each with the household it has in
 * its own right whatever has been chosen (see ka_lineups_relatives). After
 * those rows come the sources each record has (see ka_lineups_sources_of),
 * earliest first and within a year the first record's first. Every source is
 * a row to itself, on the side of the record it is attached to: two sources
 * are never paired, not even two with the same year and note. `sources` may
 * be NULL. Nothing is changed. NULL when they are one candidate, or when
 * either is no longer in the tree. */
GPtrArray *ka_lineups_compare (KaLineups *lineups, KaSources *sources, KaLineup *lineup,
                               guint first, guint second);

#endif
