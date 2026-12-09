#ifndef KA_SESSION_H
#define KA_SESSION_H

#include "model.h"

/* What was open when the viewer was last used: the tree, and the person
 * being looked at. Kept in a small file in the user's state directory so the
 * next launch can pick up where the last one stopped. */
typedef struct {
  char *path;          /* absolute path of the tree */
  char *person_id;     /* record ID, or NULL when nobody was selected */
  char *person_name;   /* that record's name and birth date at the time, kept */
  char *person_birth;  /* to recognise the same person if the file changes */
} KaSession;

/* Where the session is stored. Free with g_free. */
char *ka_session_file (void);

/* NULL when nothing has been remembered yet. */
KaSession *ka_session_load (void);
void ka_session_save (const char *path, const KaPerson *person);
void ka_session_free (KaSession *session);

/* TRUE when `path` names the tree the session remembers. */
gboolean ka_session_is_for (const KaSession *session, const char *path);

/* The remembered person in a freshly loaded tree, or NULL when they cannot
 * be identified with confidence. The record ID decides, unless the name and
 * birth date show that the ID now belongs to somebody else. */
KaPerson *ka_session_find_person (const KaSession *session, KaTree *tree);

#endif
