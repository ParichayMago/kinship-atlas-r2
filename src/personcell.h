#ifndef KA_PERSON_CELL_H
#define KA_PERSON_CELL_H

#include <gtk/gtk.h>

/* Draws one person as a list row: the name with the birth year right beside
 * it, the record ID at the far end, and optionally a line of detail below.
 * A name too long for the row is cut short; the year and the record ID stay
 * whole, so two records with the same name and year still look different.
 *
 * A row with no name is a group heading and shows its detail text instead. */
#define KA_TYPE_PERSON_CELL (ka_person_cell_get_type ())
G_DECLARE_FINAL_TYPE (KaPersonCell, ka_person_cell, KA, PERSON_CELL, GtkCellRendererText)

/* Properties: "name", "year", "detail" and "record-id", all strings. */
GtkCellRenderer *ka_person_cell_new (gboolean detail_line);

#endif
