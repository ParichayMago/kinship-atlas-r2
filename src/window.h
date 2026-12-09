#ifndef KA_WINDOW_H
#define KA_WINDOW_H

#include <gtk/gtk.h>

#include "chart.h"
#include "model.h"

typedef struct _KaWindow KaWindow;

/* Columns of the people list model. */
enum {
  KA_PEOPLE_PERSON,   /* KaPerson* */
  KA_PEOPLE_NAME,
  KA_PEOPLE_YEAR,     /* shown beside the name: "b. 1850" */
  KA_PEOPLE_ID,
  KA_PEOPLE_SEARCH,
  KA_PEOPLE_N_COLUMNS
};

/* Columns of the relatives model. Group heading rows have no person. */
enum {
  KA_RELATIVES_PERSON,   /* KaPerson*, or NULL for a group heading */
  KA_RELATIVES_NAME,     /* NULL for a group heading */
  KA_RELATIVES_YEAR,     /* shown beside the name: "b. 1850" */
  KA_RELATIVES_ID,
  KA_RELATIVES_LABEL,    /* relationship, or the group title for headings */
  KA_RELATIVES_N_COLUMNS
};

KaWindow *ka_window_new (GtkApplication *application);
GtkWindow *ka_window_get_window (KaWindow *self);

/* Replaces the open tree. On failure the current tree stays open and the
 * problem is shown in the window. Opening the tree that was open last goes
 * back to the person who was selected in it. */
gboolean ka_window_open_path (KaWindow *self, const char *path);
/* Reopens the tree that was open when the viewer was last used, and the
 * person who was selected in it. Returns FALSE when nothing was remembered or
 * the tree can no longer be opened. */
gboolean ka_window_restore_session (KaWindow *self);
void ka_window_select_person (KaWindow *self, KaPerson *person);
void ka_window_set_search (KaWindow *self, const char *text);

KaTree *ka_window_get_tree (KaWindow *self);
KaPerson *ka_window_get_selected (KaWindow *self);
GtkTreeView *ka_window_get_people_view (KaWindow *self);
GtkTreeView *ka_window_get_relatives_view (KaWindow *self);
KaChart *ka_window_get_chart (KaWindow *self);
/* The heading above the chart: the selected person's name and facts, the
 * button that marks them as uncertain ("mark-uncertain"), and the line-ups
 * they appear in. Each line-up is a widget named "lineup-" and the uncertain
 * person's record ID; each record in it is a card named "candidate-" and its
 * record ID. Once a record is chosen the other cards are hidden, and named
 * on the "lineup-ruled-out" button that shows them again. A card's
 * "candidate-relatives" button has a popover holding a
 * "relatives-list" with the columns of the relatives model.
 *
 * The "person-sources" button counts the selected person's sources, and the
 * "candidate-sources" button on a card counts that record's. The popover of
 * either holds a "sources-list" with a row per source ("source-year",
 * "source-note", the "source-record" it is attached to and a "source-remove"
 * button), or else "sources-empty"; a
 * "source-year-entry", a "source-note-entry" and a "source-attach" button;
 * and a "sources-message" with, after a removal, a "sources-undo" button.
 *
 * A line-up's "lineup-sources" button has the same popover for the sources
 * of the line-up itself. Each card then has a "candidate-fits" box with a
 * "candidate-fit" label per source, saying whether its year fits the birth
 * of the card's record. Once a record is chosen, the line-up's sources are
 * counted and listed among that record's own. */
GtkWidget *ka_window_get_person_heading (KaWindow *self);
/* The notice currently shown above the tree, or NULL. */
const char *ka_window_get_notice (KaWindow *self);

#endif
