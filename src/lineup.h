#ifndef KA_LINEUP_H
#define KA_LINEUP_H

#include "model.h"
#include "source.h"

/* A person marked as uncertain, the records that might be that person, and
 * which of them was chosen. While nothing is chosen the person stays in the
 * tree as a placeholder; the chosen record then takes over the placeholder's
 * place, and the other candidates stay in the line-up as ruled out.
 *
 * A line-up can also hold sources: ones known to be about the uncertain
 * person, but not yet attached to any one record. Each can be checked
 * against every candidate (see ka_lineup_source_fits). They go with the
 * choice: once a record is chosen they are among that record's sources (see
 * ka_lineups_sources_of), they move to another record if the choice does,
 * and they are the line-up's alone again if the choice is undone.
 *
 * Line-ups are the user's own notes about a tree. They are never written into
 * the GEDCOM file: each tree has a small file of them in the user's data
 * directory, rewritten after every change. */

/* A record as it was when it was put in a line-up. The name and birth date
 * are kept to recognise the same record if the file is renumbered. */
typedef struct {
  char *id;
  char *name;        /* NULL when no name was recorded */
  char *birth;       /* birth date as written in the file, or NULL */
  KaPerson *person;  /* the record in the open tree, or NULL when it is gone */
} KaLineupRecord;

typedef struct {
  KaLineupRecord *place;   /* the person marked as uncertain */
  GPtrArray *candidates;   /* KaLineupRecord*, in the order they were lined up */
  int chosen;              /* index into candidates, or -1 while undecided */
  GPtrArray *sources;      /* KaSource*, earliest first: about the uncertain person,
                            * and with the record chosen once there is one */
} KaLineup;

typedef struct _KaLineups KaLineups;

/* Where the line-ups of the tree at `tree_path` are stored. Free with g_free. */
char *ka_lineups_file (const char *tree_path);

/* Reads the line-ups saved for `tree` and applies them to it: placeholders
 * are marked and chosen records take their places. A saved choice that has an
 * obstacle now is undecided again. The tree must outlive the result. */
KaLineups *ka_lineups_open (KaTree *tree, const char *tree_path);
void ka_lineups_free (KaLineups *lineups);

/* Saved line-ups about a person who can no longer be recognised in the tree.
 * They are left out of the tree but kept in the file. */
guint ka_lineups_get_unmatched (KaLineups *lineups);

/* The line-up about `person`'s own place in the tree, or NULL. */
KaLineup *ka_lineups_for_place (KaLineups *lineups, KaPerson *person);
/* Every line-up `person` appears in, their own first (KaLineup*). Free with
 * g_ptr_array_unref. */
GPtrArray *ka_lineups_involving (KaLineups *lineups, KaPerson *person);

gboolean ka_lineup_has_candidate (const KaLineup *lineup, const KaPerson *person);
/* Why the candidate at `index` cannot be the uncertain person: how the tree
 * already has it related to that person by descent ("Grandchild", "Mother").
 * NULL when nothing stands in the way. Free with g_free. */
char *ka_lineup_get_obstacle (const KaLineup *lineup, guint index);
/* The chosen record, or NULL while undecided or when it is no longer in the
 * tree. */
KaPerson *ka_lineup_get_chosen (const KaLineup *lineup);
/* Who stands in the uncertain place now: the chosen record, or else the
 * placeholder itself. */
KaPerson *ka_lineup_get_occupant (const KaLineup *lineup);

/* Whether a source from `year` fits the birth of the candidate at `index`: a
 * record that is no longer in the tree is judged by the birth date it had. */
KaFit ka_lineup_source_fits (const KaLineup *lineup, guint index, int year);
/* That candidate's birth as it is shown, "1850" or "before 1850", or NULL
 * when no birth year is recorded. Free with g_free. */
char *ka_lineup_get_birth (const KaLineup *lineup, guint index);

/* One of the sources a record has. */
typedef struct {
  int year;
  const char *note;   /* belongs to the source */
  KaLineup *lineup;   /* the line-up it was added to and came with when this
                       * record was chosen, or NULL when it is attached to the
                       * record itself */
} KaHeldSource;

/* The sources `person` has: those attached to the record in `sources`,
 * together with the sources of every line-up in which it is the record
 * chosen. Earliest first, and within a year the record's own first; a source
 * that is both is listed once, as the record's own. Either of `lineups` and
 * `sources` may be NULL. Free with g_ptr_array_unref (KaHeldSource*). */
GPtrArray *ka_lineups_sources_of (KaLineups *lineups, KaSources *sources,
                                  const KaPerson *person);

/* The relatives of the candidate at `index` in its own right, as
 * ka_relatives gives them: without the ones it gained by being chosen in this
 * line-up, and with the ones it lost by being ruled out of its own place.
 * Nothing is changed. NULL for a record that is no longer in the tree. Free
 * with g_ptr_array_unref. */
GPtrArray *ka_lineups_relatives (KaLineups *lineups, KaLineup *lineup, guint index);

/* Each of these changes the tree to match and saves. They return FALSE, with
 * `error` set, when the change was made but could not be saved. */

/* Marks `person` as uncertain and lines up the obvious candidates: the record
 * itself and the others with the same name. */
gboolean ka_lineups_mark (KaLineups *lineups, KaPerson *person, GError **error);
gboolean ka_lineups_add_candidate (KaLineups *lineups, KaLineup *lineup, KaPerson *person,
                                   GError **error);
gboolean ka_lineups_remove_candidate (KaLineups *lineups, KaLineup *lineup, guint index,
                                      GError **error);
/* `index` is the candidate to choose, or -1 to go back to undecided. A
 * candidate with an obstacle is not chosen: nothing changes. */
gboolean ka_lineups_choose (KaLineups *lineups, KaLineup *lineup, int index, GError **error);
/* Adds a source to the line-up itself. The note is cleaned first; a source
 * the line-up already has, with the same year and note, is not added twice. */
gboolean ka_lineups_add_source (KaLineups *lineups, KaLineup *lineup, int year, const char *note,
                                GError **error);
/* Removes the line-up's source with this year and note, if there is one. */
gboolean ka_lineups_remove_source (KaLineups *lineups, KaLineup *lineup, int year,
                                   const char *note, GError **error);
/* Removes the uncertain mark and the line-up: the tree is as the file has it.
 * The line-up's own sources are not lost with it. They are attached in `keep`
 * to the record they had gone with, the one chosen; or, while undecided, to
 * the uncertain person's own record, whom they are about. `keep` may be NULL
 * when the line-up has none. */
gboolean ka_lineups_discard (KaLineups *lineups, KaLineup *lineup, KaSources *keep,
                             GError **error);

#endif
