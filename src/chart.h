#ifndef KA_CHART_H
#define KA_CHART_H

#include <gtk/gtk.h>

#include "model.h"

/* A drawing of the selected person with two generations above and below:
 * grandparents, parents, the person and their partners, children and
 * grandchildren. Clicking a box asks to show that person. */
typedef struct _KaChart KaChart;

typedef void (*KaChartActivate) (KaPerson *person, gpointer user_data);

KaChart *ka_chart_new (KaChartActivate activate, gpointer user_data);
GtkWidget *ka_chart_get_widget (KaChart *chart);
void ka_chart_set_person (KaChart *chart, KaPerson *person);

/* Centre of the selected person's box, in widget coordinates. */
gboolean ka_chart_get_focus_point (KaChart *chart, double *x, double *y);

/* The people drawn, in drawing order (KaPerson*). Free with g_ptr_array_unref. */
GPtrArray *ka_chart_get_people (KaChart *chart);

#endif
