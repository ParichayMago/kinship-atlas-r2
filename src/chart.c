#include "chart.h"

#include <math.h>

#define BOX_W 164.0
#define GAP 20.0
#define ROW_GAP 44.0
#define MARGIN 28.0
#define PAD_X 12.0
#define PAD_Y 9.0
#define LINE_GAP 2.0
#define RADIUS 8.0

typedef struct {
  KaPerson *person;
  double x, y;
  gboolean focus;
} Node;

typedef struct {
  double x1, y1, x2, y2;
} Line;

struct _KaChart {
  GtkWidget *area;
  KaPerson *focus;
  GArray *nodes;
  GArray *lines;
  double box_h;
  int hover;
  int pressed;
  KaChartActivate activate;
  gpointer user_data;
};

/* ---- layout ------------------------------------------------------------ */

static void
add_node (KaChart *chart, KaPerson *person, double x, double y, gboolean focus)
{
  Node node = { person, x, y, focus };
  g_array_append_val (chart->nodes, node);
}

static void
add_line (KaChart *chart, double x1, double y1, double x2, double y2)
{
  Line line = { x1, y1, x2, y2 };
  g_array_append_val (chart->lines, line);
}

/* The parents drawn above a person: the partners of the first family that
 * lists the person as a child and records at least one parent. */
static GPtrArray *
chart_parents (KaPerson *person)
{
  GPtrArray *parents = g_ptr_array_new ();
  for (guint i = 0; i < person->parent_families->len && parents->len == 0; i++)
    {
      KaFamily *family = g_ptr_array_index (person->parent_families, i);
      for (guint j = 0; j < family->partners->len; j++)
        g_ptr_array_add (parents, g_ptr_array_index (family->partners, j));
    }
  return parents;
}

static GPtrArray *
chart_children (KaPerson *person)
{
  GPtrArray *children = g_ptr_array_new ();
  for (guint i = 0; i < person->own_families->len; i++)
    {
      KaFamily *family = g_ptr_array_index (person->own_families, i);
      for (guint j = 0; j < family->children->len; j++)
        {
          KaPerson *child = g_ptr_array_index (family->children, j);
          if (!g_ptr_array_find (children, child, NULL))
            g_ptr_array_add (children, child);
        }
    }
  return children;
}

static double
row_width (guint count)
{
  return count == 0 ? 0.0 : count * BOX_W + (count - 1) * GAP;
}

static double
measure_box_height (KaChart *chart)
{
  PangoLayout *layout = gtk_widget_create_pango_layout (chart->area, NULL);
  int name_h, detail_h;

  pango_layout_set_markup (layout, "<b>Ag</b>", -1);
  pango_layout_get_pixel_size (layout, NULL, &name_h);
  pango_layout_set_markup (layout, "<small>Ag</small>", -1);
  pango_layout_get_pixel_size (layout, NULL, &detail_h);
  g_object_unref (layout);

  return name_h + LINE_GAP + detail_h + 2 * PAD_Y;
}

static void
layout_ancestors (KaChart *chart, double focus_cx, double y_focus, double row)
{
  const double h = chart->box_h;
  const double y_parents = y_focus - row;
  const double y_grandparents = y_parents - row;
  GPtrArray *parents = chart_parents (chart->focus);
  guint n = parents->len;

  if (n == 0)
    {
      g_ptr_array_unref (parents);
      return;
    }

  GPtrArray **grandparents = g_new (GPtrArray *, n);
  double *centre = g_new (double, n);
  double x = 0.0;
  for (guint i = 0; i < n; i++)
    {
      grandparents[i] = chart_parents (g_ptr_array_index (parents, i));
      double width = MAX (BOX_W, row_width (grandparents[i]->len));
      centre[i] = x + width / 2;
      x += width + GAP;
    }

  /* Put the middle of the parents directly above the selected person. */
  double shift = focus_cx - (centre[0] + centre[n - 1]) / 2;
  for (guint i = 0; i < n; i++)
    {
      double cx = centre[i] + shift;
      guint k = grandparents[i]->len;
      double left = cx - row_width (k) / 2;

      add_node (chart, g_ptr_array_index (parents, i), cx - BOX_W / 2, y_parents, FALSE);
      for (guint j = 0; j < k; j++)
        add_node (chart, g_ptr_array_index (grandparents[i], j),
                  left + j * (BOX_W + GAP), y_grandparents, FALSE);

      if (k >= 2)
        {
          add_line (chart, left + BOX_W, y_grandparents + h / 2,
                    left + row_width (k) - BOX_W, y_grandparents + h / 2);
          add_line (chart, cx, y_grandparents + h / 2, cx, y_parents);
        }
      else if (k == 1)
        add_line (chart, cx, y_grandparents + h, cx, y_parents);

      g_ptr_array_unref (grandparents[i]);
    }

  if (n >= 2)
    {
      add_line (chart, centre[0] + shift + BOX_W / 2, y_parents + h / 2,
                centre[n - 1] + shift - BOX_W / 2, y_parents + h / 2);
      add_line (chart, focus_cx, y_parents + h / 2, focus_cx, y_focus);
    }
  else
    add_line (chart, focus_cx, y_parents + h, focus_cx, y_focus);

  g_free (grandparents);
  g_free (centre);
  g_ptr_array_unref (parents);
}

typedef struct {
  KaPerson *child;
  KaFamily *family;
  GPtrArray *children;
  double width;
  double cx;
} Branch;

static void
layout_descendants (KaChart *chart, double y_focus, double row)
{
  const double h = chart->box_h;
  const double y_children = y_focus + row;
  const double y_grandchildren = y_children + row;
  KaPerson *focus = chart->focus;

  /* Partners sit to the right of the selected person, joined by a line. */
  GPtrArray *partners = g_ptr_array_new ();
  for (guint i = 0; i < focus->own_families->len; i++)
    {
      KaFamily *family = g_ptr_array_index (focus->own_families, i);
      for (guint j = 0; j < family->partners->len; j++)
        {
          KaPerson *partner = g_ptr_array_index (family->partners, j);
          if (partner != focus && !g_ptr_array_find (partners, partner, NULL))
            g_ptr_array_add (partners, partner);
        }
    }
  for (guint i = 0; i < partners->len; i++)
    add_node (chart, g_ptr_array_index (partners, i), (i + 1) * (BOX_W + GAP), y_focus, FALSE);
  if (partners->len > 0)
    add_line (chart, BOX_W, y_focus + h / 2,
              partners->len * (BOX_W + GAP), y_focus + h / 2);

  /* One branch per child, wide enough for that child's own children. */
  GArray *branches = g_array_new (FALSE, FALSE, sizeof (Branch));
  GPtrArray *placed = g_ptr_array_new ();
  double total = 0.0;
  guint n_families = 0;
  for (guint i = 0; i < focus->own_families->len; i++)
    {
      KaFamily *family = g_ptr_array_index (focus->own_families, i);
      gboolean any = FALSE;
      for (guint j = 0; j < family->children->len; j++)
        {
          KaPerson *child = g_ptr_array_index (family->children, j);
          if (g_ptr_array_find (placed, child, NULL))
            continue;
          g_ptr_array_add (placed, child);

          Branch branch = { child, family, chart_children (child), 0.0, 0.0 };
          branch.width = MAX (BOX_W, row_width (branch.children->len));
          total += branch.width + (branches->len > 0 ? GAP : 0.0);
          g_array_append_val (branches, branch);
          any = TRUE;
        }
      if (any)
        n_families++;
    }

  double unit_width = row_width (1 + partners->len);
  double x = unit_width / 2 - total / 2;
  for (guint i = 0; i < branches->len; i++)
    {
      Branch *branch = &g_array_index (branches, Branch, i);
      guint k = branch->children->len;
      branch->cx = x + branch->width / 2;
      add_node (chart, branch->child, branch->cx - BOX_W / 2, y_children, FALSE);

      if (k > 0)
        {
          double left = branch->cx - row_width (k) / 2;
          double bus = y_children + h + ROW_GAP / 2;
          add_line (chart, branch->cx, y_children + h, branch->cx, bus);
          add_line (chart, left + BOX_W / 2, bus, left + row_width (k) - BOX_W / 2, bus);
          for (guint j = 0; j < k; j++)
            {
              double gx = left + j * (BOX_W + GAP);
              add_node (chart, g_ptr_array_index (branch->children, j), gx,
                        y_grandchildren, FALSE);
              add_line (chart, gx + BOX_W / 2, bus, gx + BOX_W / 2, y_grandchildren);
            }
        }
      x += branch->width + GAP;
    }

  /* Children hang from the line between their two parents, or from the
   * selected person when the other parent is not recorded. The gap before a
   * second partner sits between two partners, so that partner's children hang
   * from the partner instead. Each family gets its own height for the
   * connecting line so that families stay apart. */
  double step = n_families > 1 ? MIN (7.0, (ROW_GAP - 20.0) / (n_families - 1)) : 0.0;
  guint family_no = 0;
  for (guint i = 0; i < branches->len;)
    {
      KaFamily *family = g_array_index (branches, Branch, i).family;
      guint end = i;
      while (end < branches->len && g_array_index (branches, Branch, end).family == family)
        end++;

      double anchor_x = BOX_W / 2;
      double anchor_y = y_focus + h;
      for (guint j = 0; j < family->partners->len; j++)
        {
          guint slot;
          if (g_ptr_array_find (partners, g_ptr_array_index (family->partners, j), &slot))
            {
              if (slot == 0)
                {
                  anchor_x = BOX_W + GAP / 2;
                  anchor_y = y_focus + h / 2;
                }
              else
                anchor_x = (slot + 1) * (BOX_W + GAP) + BOX_W / 2;
              break;
            }
        }

      double bus = y_focus + h + ROW_GAP / 2 + (family_no - (n_families - 1) / 2.0) * step;
      double first = g_array_index (branches, Branch, i).cx;
      double last = g_array_index (branches, Branch, end - 1).cx;
      add_line (chart, anchor_x, anchor_y, anchor_x, bus);
      add_line (chart, MIN (anchor_x, first), bus, MAX (anchor_x, last), bus);
      for (guint j = i; j < end; j++)
        {
          double cx = g_array_index (branches, Branch, j).cx;
          add_line (chart, cx, bus, cx, y_children);
        }

      family_no++;
      i = end;
    }

  for (guint i = 0; i < branches->len; i++)
    g_ptr_array_unref (g_array_index (branches, Branch, i).children);
  g_array_unref (branches);
  g_ptr_array_unref (placed);
  g_ptr_array_unref (partners);
}

static void
layout (KaChart *chart)
{
  g_array_set_size (chart->nodes, 0);
  g_array_set_size (chart->lines, 0);
  chart->hover = -1;
  chart->pressed = -1;

  if (chart->focus == NULL)
    {
      gtk_widget_set_size_request (chart->area, -1, -1);
      gtk_widget_queue_draw (chart->area);
      return;
    }

  chart->box_h = measure_box_height (chart);
  const double row = chart->box_h + ROW_GAP;

  add_node (chart, chart->focus, 0.0, 0.0, TRUE);
  layout_ancestors (chart, BOX_W / 2, 0.0, row);
  layout_descendants (chart, 0.0, row);

  double min_x = 0.0, max_x = 0.0, min_y = 0.0, max_y = 0.0;
  for (guint i = 0; i < chart->nodes->len; i++)
    {
      Node *node = &g_array_index (chart->nodes, Node, i);
      min_x = MIN (min_x, node->x);
      max_x = MAX (max_x, node->x);
      min_y = MIN (min_y, node->y);
      max_y = MAX (max_y, node->y);
    }

  double dx = MARGIN - min_x;
  double dy = MARGIN - min_y;
  for (guint i = 0; i < chart->nodes->len; i++)
    {
      Node *node = &g_array_index (chart->nodes, Node, i);
      node->x = round (node->x + dx);
      node->y = round (node->y + dy);
    }
  for (guint i = 0; i < chart->lines->len; i++)
    {
      Line *line = &g_array_index (chart->lines, Line, i);
      line->x1 = round (line->x1 + dx);
      line->x2 = round (line->x2 + dx);
      line->y1 = round (line->y1 + dy);
      line->y2 = round (line->y2 + dy);
    }

  gtk_widget_set_size_request (chart->area,
                               (int) ceil (max_x - min_x + BOX_W + 2 * MARGIN),
                               (int) ceil (max_y - min_y + chart->box_h + 2 * MARGIN));
  gtk_widget_queue_draw (chart->area);
}

/* ---- drawing ----------------------------------------------------------- */

static void
theme_colour (GtkStyleContext *context, const char *name, const char *fallback,
              GdkRGBA *colour)
{
  if (!gtk_style_context_lookup_color (context, name, colour))
    gdk_rgba_parse (colour, fallback);
}

static GdkRGBA
blend (const GdkRGBA *a, const GdkRGBA *b, double amount)
{
  GdkRGBA out = {
    a->red + (b->red - a->red) * amount,
    a->green + (b->green - a->green) * amount,
    a->blue + (b->blue - a->blue) * amount,
    1.0,
  };
  return out;
}

static void
rounded_rectangle (cairo_t *cr, double x, double y, double w, double h, double r)
{
  cairo_new_sub_path (cr);
  cairo_arc (cr, x + w - r, y + r, r, -G_PI / 2, 0);
  cairo_arc (cr, x + w - r, y + h - r, r, 0, G_PI / 2);
  cairo_arc (cr, x + r, y + h - r, r, G_PI / 2, G_PI);
  cairo_arc (cr, x + r, y + r, r, G_PI, 3 * G_PI / 2);
  cairo_close_path (cr);
}

static gboolean
on_draw (GtkWidget *widget, cairo_t *cr, gpointer user_data)
{
  KaChart *chart = user_data;
  GtkStyleContext *context = gtk_widget_get_style_context (widget);
  GdkRGBA text, base, accent, accent_text;

  theme_colour (context, "theme_text_color", "#2e3436", &text);
  theme_colour (context, "theme_base_color", "#ffffff", &base);
  theme_colour (context, "theme_selected_bg_color", "#3584e4", &accent);
  theme_colour (context, "theme_selected_fg_color", "#ffffff", &accent_text);

  GdkRGBA line_colour = blend (&base, &text, 0.45);
  GdkRGBA border = blend (&base, &text, 0.30);
  GdkRGBA fill = blend (&base, &text, 0.04);
  GdkRGBA hover_fill = blend (&base, &accent, 0.16);
  GdkRGBA detail = blend (&base, &text, 0.68);
  GdkRGBA accent_detail = blend (&accent, &accent_text, 0.82);

  gdk_cairo_set_source_rgba (cr, &line_colour);
  cairo_set_line_width (cr, 2.0);
  cairo_set_line_cap (cr, CAIRO_LINE_CAP_SQUARE);
  for (guint i = 0; i < chart->lines->len; i++)
    {
      Line *line = &g_array_index (chart->lines, Line, i);
      cairo_move_to (cr, line->x1, line->y1);
      cairo_line_to (cr, line->x2, line->y2);
    }
  cairo_stroke (cr);

  PangoLayout *layout = gtk_widget_create_pango_layout (widget, NULL);
  pango_layout_set_width (layout, (int) ((BOX_W - 2 * PAD_X) * PANGO_SCALE));
  pango_layout_set_ellipsize (layout, PANGO_ELLIPSIZE_END);

  for (guint i = 0; i < chart->nodes->len; i++)
    {
      Node *node = &g_array_index (chart->nodes, Node, i);
      gboolean hover = (int) i == chart->hover && !node->focus;

      /* A placeholder for an uncertain person, and a record that was ruled
       * out, are outlined with dashes: neither is a settled part of the tree. */
      gboolean unsettled = node->person->standing != KA_STANDING_SETTLED;

      rounded_rectangle (cr, node->x + 0.5, node->y + 0.5, BOX_W - 1, chart->box_h - 1, RADIUS);
      gdk_cairo_set_source_rgba (cr, node->focus ? &accent : hover ? &hover_fill : &fill);
      cairo_fill_preserve (cr);
      if (unsettled)
        {
          const double dashes[] = { 5.0, 4.0 };
          cairo_new_path (cr);
          rounded_rectangle (cr, node->x + 2.5, node->y + 2.5, BOX_W - 5, chart->box_h - 5,
                             RADIUS - 2);
          gdk_cairo_set_source_rgba (cr, node->focus ? &accent_text : hover ? &accent : &detail);
          cairo_set_dash (cr, dashes, G_N_ELEMENTS (dashes), 0.0);
          cairo_set_line_width (cr, 1.5);
          cairo_stroke (cr);
          cairo_set_dash (cr, NULL, 0, 0.0);
        }
      else
        {
          gdk_cairo_set_source_rgba (cr, node->focus || hover ? &accent : &border);
          cairo_set_line_width (cr, 1.0);
          cairo_stroke (cr);
        }

      char *name = g_markup_printf_escaped ("<b>%s</b>", node->person->name);
      char *lifespan = ka_person_caption (node->person);
      int name_h, detail_h = 0;

      pango_layout_set_markup (layout, name, -1);
      pango_layout_get_pixel_size (layout, NULL, &name_h);
      double content_h = name_h;
      if (lifespan != NULL)
        {
          PangoLayout *probe = pango_layout_copy (layout);
          char *markup = g_markup_printf_escaped ("<small>%s</small>", lifespan);
          pango_layout_set_markup (probe, markup, -1);
          pango_layout_get_pixel_size (probe, NULL, &detail_h);
          content_h += LINE_GAP + detail_h;

          gdk_cairo_set_source_rgba (cr, node->focus ? &accent_detail : &detail);
          cairo_move_to (cr, node->x + PAD_X,
                         node->y + (chart->box_h - content_h) / 2 + name_h + LINE_GAP);
          pango_cairo_show_layout (cr, probe);
          g_free (markup);
          g_object_unref (probe);
        }

      gdk_cairo_set_source_rgba (cr, node->focus ? &accent_text : &text);
      cairo_move_to (cr, node->x + PAD_X, node->y + (chart->box_h - content_h) / 2);
      pango_cairo_show_layout (cr, layout);

      g_free (name);
      g_free (lifespan);
    }

  g_object_unref (layout);
  return FALSE;
}

/* ---- interaction ------------------------------------------------------- */

static int
node_at (KaChart *chart, double x, double y)
{
  for (guint i = 0; i < chart->nodes->len; i++)
    {
      Node *node = &g_array_index (chart->nodes, Node, i);
      if (x >= node->x && x < node->x + BOX_W && y >= node->y && y < node->y + chart->box_h)
        return (int) i;
    }
  return -1;
}

static gboolean
is_link (KaChart *chart, int index)
{
  return index >= 0 && !g_array_index (chart->nodes, Node, index).focus;
}

static void
set_hover (KaChart *chart, int index)
{
  if (index == chart->hover)
    return;
  chart->hover = index;

  GdkWindow *window = gtk_widget_get_window (chart->area);
  if (window != NULL)
    {
      GdkCursor *cursor = NULL;
      if (is_link (chart, index))
        cursor = gdk_cursor_new_from_name (gdk_window_get_display (window), "pointer");
      gdk_window_set_cursor (window, cursor);
      g_clear_object (&cursor);
    }
  gtk_widget_queue_draw (chart->area);
}

static gboolean
on_motion (GtkWidget *widget, GdkEventMotion *event, gpointer user_data)
{
  (void) widget;
  KaChart *chart = user_data;
  set_hover (chart, node_at (chart, event->x, event->y));
  return FALSE;
}

static gboolean
on_leave (GtkWidget *widget, GdkEventCrossing *event, gpointer user_data)
{
  (void) widget;
  (void) event;
  set_hover (user_data, -1);
  return FALSE;
}

static gboolean
on_button_press (GtkWidget *widget, GdkEventButton *event, gpointer user_data)
{
  (void) widget;
  KaChart *chart = user_data;
  if (event->button == GDK_BUTTON_PRIMARY && event->type == GDK_BUTTON_PRESS)
    chart->pressed = node_at (chart, event->x, event->y);
  return FALSE;
}

static gboolean
on_button_release (GtkWidget *widget, GdkEventButton *event, gpointer user_data)
{
  (void) widget;
  KaChart *chart = user_data;
  if (event->button != GDK_BUTTON_PRIMARY)
    return FALSE;

  int index = node_at (chart, event->x, event->y);
  gboolean clicked = index == chart->pressed && is_link (chart, index);
  chart->pressed = -1;
  if (clicked && chart->activate != NULL)
    {
      /* The callback normally redraws the chart around the clicked person,
       * so nothing may touch the nodes after it. */
      KaPerson *person = g_array_index (chart->nodes, Node, index).person;
      chart->activate (person, chart->user_data);
    }
  return FALSE;
}

static gboolean
on_query_tooltip (GtkWidget *widget, int x, int y, gboolean keyboard,
                  GtkTooltip *tooltip, gpointer user_data)
{
  (void) widget;
  KaChart *chart = user_data;
  if (keyboard)
    return FALSE;

  int index = node_at (chart, x, y);
  if (index < 0)
    return FALSE;

  Node *node = &g_array_index (chart->nodes, Node, index);
  char *lifespan = ka_person_caption (node->person);
  char *text = lifespan != NULL
    ? g_strdup_printf ("%s\n%s \u00b7 record %s", node->person->name, lifespan, node->person->id)
    : g_strdup_printf ("%s\nRecord %s", node->person->name, node->person->id);
  GdkRectangle box = { (int) node->x, (int) node->y, (int) BOX_W, (int) chart->box_h };

  gtk_tooltip_set_text (tooltip, text);
  gtk_tooltip_set_tip_area (tooltip, &box);
  g_free (text);
  g_free (lifespan);
  return TRUE;
}

static void
on_style_updated (GtkWidget *widget, gpointer user_data)
{
  (void) widget;
  KaChart *chart = user_data;

  /* Only a change of font moves the boxes. Laying out again for any other
   * style change would forget a click that is in progress. */
  if (chart->focus != NULL && measure_box_height (chart) != chart->box_h)
    layout (chart);
}

static void
on_destroy (GtkWidget *widget, gpointer user_data)
{
  (void) widget;
  KaChart *chart = user_data;
  g_array_unref (chart->nodes);
  g_array_unref (chart->lines);
  g_free (chart);
}

/* ---- public ------------------------------------------------------------ */

KaChart *
ka_chart_new (KaChartActivate activate, gpointer user_data)
{
  KaChart *chart = g_new0 (KaChart, 1);
  chart->nodes = g_array_new (FALSE, FALSE, sizeof (Node));
  chart->lines = g_array_new (FALSE, FALSE, sizeof (Line));
  chart->hover = -1;
  chart->pressed = -1;
  chart->activate = activate;
  chart->user_data = user_data;

  chart->area = gtk_drawing_area_new ();
  gtk_widget_set_halign (chart->area, GTK_ALIGN_CENTER);
  gtk_widget_set_valign (chart->area, GTK_ALIGN_CENTER);
  gtk_widget_set_has_tooltip (chart->area, TRUE);
  gtk_widget_add_events (chart->area,
                         GDK_POINTER_MOTION_MASK | GDK_LEAVE_NOTIFY_MASK |
                         GDK_BUTTON_PRESS_MASK | GDK_BUTTON_RELEASE_MASK);

  g_signal_connect (chart->area, "draw", G_CALLBACK (on_draw), chart);
  g_signal_connect (chart->area, "motion-notify-event", G_CALLBACK (on_motion), chart);
  g_signal_connect (chart->area, "leave-notify-event", G_CALLBACK (on_leave), chart);
  g_signal_connect (chart->area, "button-press-event", G_CALLBACK (on_button_press), chart);
  g_signal_connect (chart->area, "button-release-event", G_CALLBACK (on_button_release), chart);
  g_signal_connect (chart->area, "query-tooltip", G_CALLBACK (on_query_tooltip), chart);
  g_signal_connect (chart->area, "style-updated", G_CALLBACK (on_style_updated), chart);
  g_signal_connect (chart->area, "destroy", G_CALLBACK (on_destroy), chart);
  return chart;
}

GtkWidget *
ka_chart_get_widget (KaChart *chart)
{
  return chart->area;
}

void
ka_chart_set_person (KaChart *chart, KaPerson *person)
{
  chart->focus = person;
  set_hover (chart, -1);
  layout (chart);
}

gboolean
ka_chart_get_focus_point (KaChart *chart, double *x, double *y)
{
  for (guint i = 0; i < chart->nodes->len; i++)
    {
      Node *node = &g_array_index (chart->nodes, Node, i);
      if (node->focus)
        {
          *x = node->x + BOX_W / 2;
          *y = node->y + chart->box_h / 2;
          return TRUE;
        }
    }
  return FALSE;
}

GPtrArray *
ka_chart_get_people (KaChart *chart)
{
  GPtrArray *people = g_ptr_array_new ();
  for (guint i = 0; i < chart->nodes->len; i++)
    g_ptr_array_add (people, g_array_index (chart->nodes, Node, i).person);
  return people;
}
