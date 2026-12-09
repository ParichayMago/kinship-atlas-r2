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

/* Columns of the comparison model: a row is one relative or one detail of a
 * life, as each of the two records has it, or one source, which is on the
 * side of its record with the other side blank. Section heading rows have no
 * names. */
enum {
  KA_COMPARISON_FIRST_NAME,     /* the relative's name, what is recorded of the
                                 * event, or the year of the source; a dash
                                 * where the record has nothing to compare */
  KA_COMPARISON_FIRST_YEAR,
  KA_COMPARISON_FIRST_ID,
  KA_COMPARISON_FIRST_DETAIL,   /* the relationship, which detail of a life
                                 * this is, or the note of the source; the
                                 * section title for a heading */
  KA_COMPARISON_SECOND_NAME,
  KA_COMPARISON_SECOND_YEAR,
  KA_COMPARISON_SECOND_ID,
  KA_COMPARISON_SECOND_DETAIL,
  KA_COMPARISON_RESULT,         /* what the two sides make together: "= Same
                                 * record", "\u2260 Only I5"; for a source, the
                                 * record it sits with: "Attached to I1" */
  KA_COMPARISON_DIFFERENT,      /* gboolean: the row is a difference */
  KA_COMPARISON_TOOLTIP,        /* markup: a source in full, or NULL */
  KA_COMPARISON_N_COLUMNS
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
/* The window that a line-up's "lineup-compare" button opens, or NULL when
 * none is open: two records of the line-up side by side. It holds a
 * "comparison-list" with the columns of the comparison model, whose first
 * two columns are headed by labels naming the records compared; at the
 * top a "comparison-apart", one line on what tells the two apart, with the
 * same in its tooltip; a "comparison-summary" counting the differences; a
 * "comparison-note"; and, shown when the line-up has more than two records
 * to pick from,
 * "comparison-pick-first" and "comparison-pick-second", whose IDs are record
 * IDs. A click on a parent or sibling in the list, or activating the row in
 * that record's column, selects that person and closes the window. */
GtkWidget *ka_window_get_comparison (KaWindow *self);
/* The notice currently shown above the tree, or NULL. */
const char *ka_window_get_notice (KaWindow *self);

#endif
