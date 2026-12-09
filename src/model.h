#ifndef KA_MODEL_H
#define KA_MODEL_H

#include <glib.h>

typedef enum { KA_SEX_UNKNOWN, KA_SEX_MALE, KA_SEX_FEMALE } KaSex;

typedef struct _KaPerson KaPerson;
typedef struct _KaFamily KaFamily;

/* One INDI record. Records are identified by `id` alone: two people who share
 * a name are always two KaPerson values. */
struct _KaPerson {
  char *id;                    /* record ID without the surrounding @ */
  char *name;                  /* display name, never NULL */
  char *name_key;              /* case-folded name, NULL when no name is recorded */
  KaSex sex;                   /* from SEX, else from a HUSB/WIFE role, else unknown */
  char *birth_date;            /* as written in the file, or NULL */
  char *birth_place;
  char *death_date;
  char *death_place;
  int birth_year;              /* 0 when unknown */
  int death_year;
  GPtrArray *parent_families;  /* KaFamily*, families this person is a child of */
  GPtrArray *own_families;     /* KaFamily*, families this person is a partner in */
  guint index;                 /* position in the file */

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

/* The form of a name used to compare names: case-folded, with accents
 * written the same way however the file encoded them. */
char *ka_name_key (const char *name);

/* Other records with the same name as `person`. Free with g_ptr_array_unref. */
GPtrArray *ka_tree_namesakes (KaTree *tree, KaPerson *person);

/* "1850–1912", "b. 1850", "d. 1912", or NULL when no year is recorded. */
char *ka_person_lifespan (const KaPerson *person);

int ka_date_year (const char *date);
/* "ABT 12 JAN 1850" -> "about 12 Jan 1850". */
char *ka_date_long (const char *date);

#endif
