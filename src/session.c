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

KaPerson *
ka_session_find_person (const KaSession *session, KaTree *tree)
{
  if (session == NULL)
    return NULL;
  return ka_tree_recognise (tree, session->person_id, session->person_name,
                            session->person_birth);
}
