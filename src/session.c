#include "session.h"

#include <glib/gstdio.h>
#include <string.h>

#define GROUP "session"

char *
ka_session_file (void)
{
  return g_build_filename (g_get_user_state_dir (), "kinship-atlas", "session.ini", NULL);
}

void
ka_session_free (KaSession *session)
{
  if (session == NULL)
    return;
  g_free (session->path);
  g_free (session->person_id);
  g_free (session->person_name);
  g_free (session->person_birth);
  g_free (session);
}

KaSession *
ka_session_load (void)
{
  char *file = ka_session_file ();
  GKeyFile *keys = g_key_file_new ();
  KaSession *session = NULL;

  if (g_key_file_load_from_file (keys, file, G_KEY_FILE_NONE, NULL))
    {
      /* The tree is stored as a URI: file names need not be valid UTF-8. */
      char *uri = g_key_file_get_string (keys, GROUP, "tree", NULL);
      char *path = uri != NULL ? g_filename_from_uri (uri, NULL, NULL) : NULL;
      if (path != NULL)
        {
          session = g_new0 (KaSession, 1);
          session->path = path;
          session->person_id = g_key_file_get_string (keys, GROUP, "person-id", NULL);
          session->person_name = g_key_file_get_string (keys, GROUP, "person-name", NULL);
          session->person_birth = g_key_file_get_string (keys, GROUP, "person-born", NULL);
        }
      g_free (uri);
    }

  g_key_file_unref (keys);
  g_free (file);
  return session;
}

void
ka_session_save (const char *path, const KaPerson *person)
{
  g_return_if_fail (path != NULL);

  char *file = ka_session_file ();
  char *folder = g_path_get_dirname (file);
  char *absolute = g_canonicalize_filename (path, NULL);
  char *uri = g_filename_to_uri (absolute, NULL, NULL);
  GKeyFile *keys = g_key_file_new ();

  if (uri != NULL)
    {
      g_key_file_set_string (keys, GROUP, "tree", uri);
      if (person != NULL)
        {
          g_key_file_set_string (keys, GROUP, "person-id", person->id);
          if (person->name_key != NULL)
            g_key_file_set_string (keys, GROUP, "person-name", person->name);
          if (person->birth_date != NULL)
            g_key_file_set_string (keys, GROUP, "person-born", person->birth_date);
        }

      /* Losing the session only costs the user a click or two, so a failure
       * to write it is not worth interrupting them for. */
      g_mkdir_with_parents (folder, 0700);
      g_key_file_save_to_file (keys, file, NULL);
    }

  g_key_file_unref (keys);
  g_free (uri);
  g_free (absolute);
  g_free (folder);
  g_free (file);
}

gboolean
ka_session_is_for (const KaSession *session, const char *path)
{
  if (session == NULL || path == NULL)
    return FALSE;
  char *absolute = g_canonicalize_filename (path, NULL);
  gboolean same = strcmp (absolute, session->path) == 0;
  g_free (absolute);
  return same;
}

static gboolean
same_name (const KaSession *session, const KaPerson *person)
{
  if (session->person_name == NULL || person->name_key == NULL)
    return session->person_name == NULL && person->name_key == NULL;
  char *key = ka_name_key (session->person_name);
  gboolean same = strcmp (key, person->name_key) == 0;
  g_free (key);
  return same;
}

static gboolean
same_birth (const KaSession *session, const KaPerson *person)
{
  return g_strcmp0 (session->person_birth, person->birth_date) == 0;
}

KaPerson *
ka_session_find_person (const KaSession *session, KaTree *tree)
{
  if (session == NULL || session->person_id == NULL)
    return NULL;

  /* The usual case: the same ID still carries the same name and birth date. */
  KaPerson *by_id = ka_tree_find (tree, session->person_id);
  if (by_id != NULL && same_name (session, by_id) && same_birth (session, by_id))
    return by_id;

  /* Something changed. A program that rewrites a file may renumber it, so
   * that the ID now belongs to someone else: possibly the other of two
   * namesakes. If exactly one record has the remembered name and birth date,
   * that record is the person. */
  KaPerson *match = NULL;
  guint matches = 0;
  for (guint i = 0; i < tree->people->len; i++)
    {
      KaPerson *person = g_ptr_array_index (tree->people, i);
      if (same_name (session, person) && same_birth (session, person))
        {
          match = person;
          matches++;
        }
    }
  if (matches == 1)
    return match;

  /* Otherwise the record itself may have been edited. Trust the ID while it
   * still agrees on a recorded birth date, or on the name without the birth
   * years disagreeing: a namesake born in another year is someone else. */
  if (by_id != NULL && matches == 0)
    {
      int then = ka_date_year (session->person_birth);
      int now = by_id->birth_year;
      if (session->person_birth != NULL && same_birth (session, by_id))
        return by_id;
      if (same_name (session, by_id) && (then == 0 || now == 0 || then == now))
        return by_id;
    }

  return NULL;
}
