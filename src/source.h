#ifndef KA_SOURCE_H
#define KA_SOURCE_H

#include "model.h"

/* Sources are what the user has found about a record: a census return, a
 * parish register, a letter. Each has the year it dates from and a note
 * saying what it is, and is attached to one record. It stays with that
 * record whatever the record's place in the tree becomes.
 *
 * Like line-ups, sources are the user's own notes about a tree. They are
 * never written into the GEDCOM file: each tree has a small file of them in
 * the user's data directory, rewritten after every change. */

#define KA_SOURCE_MAX_YEAR 9999

typedef struct {
  int year;    /* 1 to KA_SOURCE_MAX_YEAR */
  char *note;  /* never empty */
} KaSource;

/* A list of sources (KaSource*) kept earliest first, and within a year in
 * the order they were added. Free with g_ptr_array_unref. */
GPtrArray *ka_source_list_new (void);
/* The position of the source with this year and note, or -1. */
int ka_source_list_find (const GPtrArray *list, int year, const char *note);
/* Adds a source in its place. FALSE when the list already has it. */
gboolean ka_source_list_add (GPtrArray *list, int year, const char *note);

/* Whether a source can be about someone, going by their birth alone. */
typedef enum {
  KA_FIT_UNKNOWN,  /* no birth year is recorded */
  KA_FIT_YES,      /* the person was born by then */
  KA_FIT_NO,       /* the person was not born yet */
  KA_FIT_MAYBE     /* the birth date is too loose to say: "before 1850" */
} KaFit;

/* Whether a source from `year` fits a birth date as written in the file.
 * Only a source from before the birth does not fit: one from long after it,
 * or after the death, may still be about the person. */
KaFit ka_source_fits_birth (int year, const char *birth_date);

typedef struct _KaSources KaSources;

/* Where the sources of the tree at `tree_path` are stored. Free with g_free. */
char *ka_sources_file (const char *tree_path);

/* Reads the sources saved for `tree`. Each is attached to the record it was
 * saved with, recognised by record ID together with name and birth date, as
 * ka_tree_recognise does. The tree must outlive the result. */
KaSources *ka_sources_open (KaTree *tree, const char *tree_path);
void ka_sources_free (KaSources *sources);

/* How many saved sources belong to records that can no longer be recognised
 * in the tree. They are not shown, but are kept in the file. */
guint ka_sources_get_unmatched (KaSources *sources);

/* The sources attached to `person`, earliest first, and within a year in the
 * order they were attached. */
guint ka_sources_count (KaSources *sources, const KaPerson *person);
const KaSource *ka_sources_get (KaSources *sources, const KaPerson *person, guint index);

/* A year as typed, "1851", with or without spaces around it. 0 when the text
 * is not a whole number from 1 to KA_SOURCE_MAX_YEAR. */
int ka_source_parse_year (const char *text);
/* A note as typed, on one line with single spaces. NULL when nothing is
 * left. Free with g_free. */
char *ka_source_clean_note (const char *text);

/* Both of these save. They return FALSE, with `error` set, when the change
 * was made but could not be saved. */

/* Attaches a source to `person`. The note is cleaned first; a source the
 * record already has, with the same year and note, is not attached twice. */
gboolean ka_sources_attach (KaSources *sources, KaPerson *person, int year, const char *note,
                            GError **error);
/* Removes the source of `person` with this year and note, if there is one. */
gboolean ka_sources_remove (KaSources *sources, KaPerson *person, int year, const char *note,
                            GError **error);

#endif
