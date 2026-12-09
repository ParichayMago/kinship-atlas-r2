#ifndef KA_MODEL_H
#define KA_MODEL_H

#include <glib.h>

typedef enum { KA_SEX_UNKNOWN, KA_SEX_MALE, KA_SEX_FEMALE } KaSex;

/* Whether a record's place in the tree is in doubt. */
typedef enum {
  KA_STANDING_SETTLED,
  KA_STANDING_UNCERTAIN,  /* marked uncertain and not yet decided: a placeholder */
  KA_STANDING_RULED_OUT   /* another record was chosen to stand in its place */
} KaStanding;

typedef struct _KaPerson KaPerson;
typedef struct _KaFamily KaFamily;

/* One INDI record. Records are identified by `id` alone: two people who share
 * a name are always two KaPerson values. */
struct _KaPerson {
  char *id;                    /* record ID without the surrounding @ */
  char *name;                  /* display name, never NULL */
  char *name_key;              /* case-folded name, NULL when no name is recorded */
  KaSex sex;                   /* from SEX, else from a HUSB/WIFE role, else unknown */
  KaStanding standing;
  char *birth_date;            /* as written in the file, or NULL */
  char *birth_place;
  char *death_date;
  char *death_place;
  int birth_year;              /* 0 when unknown */
  int death_year;
  GPtrArray *parent_families;  /* KaFamily*, families this person is a child of */
  GPtrArray *own_families;     /* KaFamily*, families this person is a partner in */
  guint index;                 /* position in the file */

  /* The links and sex exactly as the file has them. The fields above differ
   * from these once records stand in for one another: see
   * ka_tree_set_occupants. */
  GPtrArray *recorded_parent_families;
  GPtrArray *recorded_own_families;
  KaSex recorded_sex;

  /* Parser state, empty once the tree is linked. */
  GPtrArray *famc_ids;
  GPtrArray *fams_ids;
  char *given;
  char *surname;
  gboolean husband_role;
  gboolean wife_role;
};

struct _KaFamily {
  char *id;
  GPtrArray *partners;         /* KaPerson* */
  GPtrArray *children;         /* KaPerson* */
  GPtrArray *recorded_partners;  /* as the file has them */
  GPtrArray *recorded_children;

  GPtrArray *husband_ids;
  GPtrArray *wife_ids;
  GPtrArray *child_ids;
};

typedef struct {
  GPtrArray *people;           /* KaPerson*, in file order */
  GPtrArray *families;         /* KaFamily*, in file order */
  GHashTable *people_by_id;
  GHashTable *families_by_id;
  GPtrArray *warnings;         /* char*, the first few problems found */
  guint n_warnings;            /* total number of problems found */
} KaTree;

KaTree *ka_tree_load_file (const char *path, GError **error);
KaTree *ka_tree_parse (const char *data, gssize length, GError **error);
void ka_tree_free (KaTree *tree);

KaPerson *ka_tree_find (KaTree *tree, const char *id);

/* The record a remembered ID, name and birth date belong to, or NULL when
 * that cannot be said with confidence. The ID decides, unless the name and
 * birth date show that the ID now belongs to somebody else. `name` and
 * `birth_date` are NULL when none was recorded. */
KaPerson *ka_tree_recognise (KaTree *tree, const char *id, const char *name,
                             const char *birth_date);

/* Where the user's notes of one `kind` about the tree at `tree_path` are
 * kept: a small file for that tree, in a folder named after the kind, in the
 * user's data directory. Free with g_free. */
char *ka_tree_notes_file (const char *tree_path, const char *kind);

/* Lets records stand in other records' places. `occupants` maps a KaPerson*
 * to the KaPerson* that takes over its place: its parents, partners and
 * children. A record whose place is taken keeps none of those. Everyone not
 * in the table stays where the file puts them; NULL puts everyone back. */
void ka_tree_set_occupants (KaTree *tree, GHashTable *occupants);

/* The form of a name used to compare names: case-folded, with accents
 * written the same way however the file encoded them. */
char *ka_name_key (const char *name);

/* Other records with the same name as `person`. Free with g_ptr_array_unref. */
GPtrArray *ka_tree_namesakes (KaTree *tree, KaPerson *person);

/* "1850–1912", "b. 1850", "d. 1912", or NULL when no year is recorded. */
char *ka_person_lifespan (const KaPerson *person);
/* The lifespan, followed by "uncertain" or "ruled out" for a record whose
 * place is in doubt: "b. 1850 · uncertain". NULL when there is neither. */
char *ka_person_caption (const KaPerson *person);

int ka_date_year (const char *date);
/* "1850", "c. 1850", "before 1850"; NULL when the date has no year. */
char *ka_date_short (const char *date);
/* The years a date as written allows. "1850" and "ABT 1850" give 1850 and
 * 1850; "BEF 1850" gives no earliest year and 1850; "AFT 1850" gives 1850
 * and no latest; "BET 1850 AND 1855" gives 1850 and 1855. A year that is not
 * given is 0, as both are when the date has no year. */
void ka_date_year_bounds (const char *date, int *earliest, int *latest);
/* "ABT 12 JAN 1850" -> "about 12 Jan 1850". */
char *ka_date_long (const char *date);

#endif
