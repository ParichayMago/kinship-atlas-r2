#include "personcell.h"

#define PAD_X 12
#define PAD_Y 7
#define YEAR_GAP 8
#define ID_GAP 12
#define LINE_GAP 1
#define MIN_NAME_ROOM 64
#define MIN_ID_ROOM 48

struct _KaPersonCell {
  GtkCellRendererText parent;
  char *name;
  char *year;
  char *detail;
  char *record_id;
  gboolean detail_line;
};

G_DEFINE_TYPE (KaPersonCell, ka_person_cell, GTK_TYPE_CELL_RENDERER_TEXT)

enum {
  PROP_0,
  PROP_NAME,
  PROP_YEAR,
  PROP_DETAIL,
  PROP_RECORD_ID,
  PROP_DETAIL_LINE,
  N_PROPS
};

static GParamSpec *properties[N_PROPS];

/* The inherited "text" is not drawn; it is what screen readers are told. */
static void
update_spoken_text (KaPersonCell *self)
{
  GString *text = g_string_new (NULL);
  const char *parts[] = { self->name, self->year, self->detail, self->record_id };

  for (gsize i = 0; i < G_N_ELEMENTS (parts); i++)
    {
      if (parts[i] == NULL || *parts[i] == '\0')
        continue;
      if (text->len > 0)
        g_string_append (text, ", ");
      g_string_append (text, parts[i]);
    }
  g_object_set (self, "text", text->str, NULL);
  g_string_free (text, TRUE);
}

static void
ka_person_cell_set_property (GObject *object, guint id, const GValue *value, GParamSpec *pspec)
{
  KaPersonCell *self = KA_PERSON_CELL (object);
  char **field = NULL;

  switch (id)
    {
    case PROP_NAME:      field = &self->name; break;
    case PROP_YEAR:      field = &self->year; break;
    case PROP_DETAIL:    field = &self->detail; break;
    case PROP_RECORD_ID: field = &self->record_id; break;
    case PROP_DETAIL_LINE:
      self->detail_line = g_value_get_boolean (value);
      return;
    default:
      G_OBJECT_WARN_INVALID_PROPERTY_ID (object, id, pspec);
      return;
    }

  g_free (*field);
  *field = g_value_dup_string (value);
  update_spoken_text (self);
}

static void
ka_person_cell_get_property (GObject *object, guint id, GValue *value, GParamSpec *pspec)
{
  KaPersonCell *self = KA_PERSON_CELL (object);

  switch (id)
    {
    case PROP_NAME:        g_value_set_string (value, self->name); break;
    case PROP_YEAR:        g_value_set_string (value, self->year); break;
    case PROP_DETAIL:      g_value_set_string (value, self->detail); break;
    case PROP_RECORD_ID:   g_value_set_string (value, self->record_id); break;
    case PROP_DETAIL_LINE: g_value_set_boolean (value, self->detail_line); break;
    default:
      G_OBJECT_WARN_INVALID_PROPERTY_ID (object, id, pspec);
    }
}

static void
ka_person_cell_finalize (GObject *object)
{
  KaPersonCell *self = KA_PERSON_CELL (object);
  g_free (self->name);
  g_free (self->year);
  g_free (self->detail);
  g_free (self->record_id);
  G_OBJECT_CLASS (ka_person_cell_parent_class)->finalize (object);
}

/* A single-line layout of `text` wrapped in `format`, which must contain one
 * %s. When `width` is not negative the text is cut short to fit it. */
static PangoLayout *
line_layout (GtkWidget *widget, const char *format, const char *text, int width)
{
  PangoLayout *layout = gtk_widget_create_pango_layout (widget, NULL);
  char *markup = g_markup_printf_escaped (format, text != NULL ? text : "");

  pango_layout_set_markup (layout, markup, -1);
  if (width >= 0)
    {
      pango_layout_set_width (layout, width * PANGO_SCALE);
      pango_layout_set_ellipsize (layout, PANGO_ELLIPSIZE_END);
    }
  g_free (markup);
  return layout;
}

#define NAME_FORMAT "<b>%s</b>"
#define YEAR_FORMAT "<span fgalpha=\"72%%\">%s</span>"
#define DETAIL_FORMAT "<span size=\"small\" fgalpha=\"72%%\">%s</span>"
#define ID_FORMAT "<span size=\"small\" fgalpha=\"72%%\">%s</span>"
#define HEADING_FORMAT "<span size=\"small\" weight=\"bold\" fgalpha=\"72%%\">%s</span>"

static int
layout_width (PangoLayout *layout)
{
  int width;
  pango_layout_get_pixel_size (layout, &width, NULL);
  return width;
}

static int
layout_height (PangoLayout *layout)
{
  int height;
  pango_layout_get_pixel_size (layout, NULL, &height);
  return height;
}

static void
ka_person_cell_get_preferred_height (GtkCellRenderer *cell, GtkWidget *widget,
                                     int *minimum, int *natural)
{
  KaPersonCell *self = KA_PERSON_CELL (cell);
  PangoLayout *name = line_layout (widget, NAME_FORMAT, "Ag", -1);
  int height = layout_height (name) + 2 * PAD_Y;

  if (self->detail_line)
    {
      PangoLayout *detail = line_layout (widget, DETAIL_FORMAT, "Ag", -1);
      height += LINE_GAP + layout_height (detail);
      g_object_unref (detail);
    }
  g_object_unref (name);

  if (minimum != NULL)
    *minimum = height;
  if (natural != NULL)
    *natural = height;
}

static void
ka_person_cell_get_preferred_height_for_width (GtkCellRenderer *cell, GtkWidget *widget,
                                               int width, int *minimum, int *natural)
{
  (void) width;
  ka_person_cell_get_preferred_height (cell, widget, minimum, natural);
}

static void
ka_person_cell_get_preferred_width (GtkCellRenderer *cell, GtkWidget *widget,
                                    int *minimum, int *natural)
{
  (void) cell;
  (void) widget;
  if (minimum != NULL)
    *minimum = 160;
  if (natural != NULL)
    *natural = 280;
}

/* The row is drawn across the whole cell, the record ID at its far end, so
 * the whole cell is what has the keyboard when the cell does. */
static void
ka_person_cell_get_aligned_area (GtkCellRenderer *cell, GtkWidget *widget,
                                 GtkCellRendererState flags, const GdkRectangle *cell_area,
                                 GdkRectangle *aligned_area)
{
  (void) cell;
  (void) widget;
  (void) flags;
  *aligned_area = *cell_area;
}

static void
ka_person_cell_render (GtkCellRenderer *cell, cairo_t *cr, GtkWidget *widget,
                       const GdkRectangle *background_area, const GdkRectangle *cell_area,
                       GtkCellRendererState flags)
{
  (void) background_area;
  (void) flags;
  KaPersonCell *self = KA_PERSON_CELL (cell);
  GtkStyleContext *context = gtk_widget_get_style_context (widget);
  int left = cell_area->x + PAD_X;
  int right = cell_area->x + cell_area->width - PAD_X;

  if (right <= left)
    return;

  if (self->name == NULL)
    {
      char *upper = g_utf8_strup (self->detail != NULL ? self->detail : "", -1);
      PangoLayout *heading = line_layout (widget, HEADING_FORMAT, upper, right - left);
      gtk_render_layout (context, cr, left,
                         cell_area->y + cell_area->height - layout_height (heading) - PAD_Y,
                         heading);
      g_object_unref (heading);
      g_free (upper);
      return;
    }

  PangoLayout *year = line_layout (widget, YEAR_FORMAT, self->year, -1);
  int year_width = self->year != NULL && *self->year != '\0' ? layout_width (year) : 0;
  int year_room = year_width > 0 ? year_width + YEAR_GAP : 0;

  /* The record ID sits at the far end. It is the one thing that always tells
   * two records apart, so it is shown whole and the name gives way to it. An
   * ID too long to leave the name any room is shortened in the middle, which
   * keeps both of its ends: generated IDs differ at one end or the other. */
  if (self->record_id != NULL && *self->record_id != '\0')
    {
      PangoLayout *id = line_layout (widget, ID_FORMAT, self->record_id, -1);
      int room = MAX (right - left - year_room - ID_GAP - MIN_NAME_ROOM, MIN_ID_ROOM);
      if (layout_width (id) > room)
        {
          pango_layout_set_width (id, room * PANGO_SCALE);
          pango_layout_set_ellipsize (id, PANGO_ELLIPSIZE_MIDDLE);
        }
      int width = layout_width (id);
      gtk_render_layout (context, cr, right - width,
                         cell_area->y + (cell_area->height - layout_height (id)) / 2, id);
      right -= width + ID_GAP;
      g_object_unref (id);
    }

  int name_room = right - left - year_room;

  /* In a pane too narrow for both, the year is what tells namesakes apart. */
  PangoLayout *name = line_layout (widget, NAME_FORMAT, self->name, MAX (name_room, 0));
  PangoLayout *detail = NULL;
  int content_height = layout_height (name);
  if (self->detail_line)
    {
      detail = line_layout (widget, DETAIL_FORMAT, self->detail, right - left);
      content_height += LINE_GAP + layout_height (detail);
    }

  int top = cell_area->y + (cell_area->height - content_height) / 2;
  int name_width = name_room > 0 ? layout_width (name) : 0;
  if (name_room > 0)
    gtk_render_layout (context, cr, left, top, name);
  if (year_width > 0)
    {
      /* Both lines of text share a font size, so they share a baseline. */
      int drop = (pango_layout_get_baseline (name) - pango_layout_get_baseline (year)) / PANGO_SCALE;
      gtk_render_layout (context, cr, left + name_width + (name_width > 0 ? YEAR_GAP : 0),
                         top + drop, year);
    }
  if (detail != NULL)
    gtk_render_layout (context, cr, left, top + layout_height (name) + LINE_GAP, detail);

  g_clear_object (&detail);
  g_object_unref (name);
  g_object_unref (year);
}

static void
ka_person_cell_class_init (KaPersonCellClass *klass)
{
  GObjectClass *object_class = G_OBJECT_CLASS (klass);
  GtkCellRendererClass *cell_class = GTK_CELL_RENDERER_CLASS (klass);

  object_class->set_property = ka_person_cell_set_property;
  object_class->get_property = ka_person_cell_get_property;
  object_class->finalize = ka_person_cell_finalize;
  cell_class->render = ka_person_cell_render;
  cell_class->get_aligned_area = ka_person_cell_get_aligned_area;
  cell_class->get_preferred_width = ka_person_cell_get_preferred_width;
  cell_class->get_preferred_height = ka_person_cell_get_preferred_height;
  cell_class->get_preferred_height_for_width = ka_person_cell_get_preferred_height_for_width;

  properties[PROP_NAME] = g_param_spec_string ("name", NULL, NULL, NULL, G_PARAM_READWRITE);
  properties[PROP_YEAR] = g_param_spec_string ("year", NULL, NULL, NULL, G_PARAM_READWRITE);
  properties[PROP_DETAIL] = g_param_spec_string ("detail", NULL, NULL, NULL, G_PARAM_READWRITE);
  properties[PROP_RECORD_ID] =
    g_param_spec_string ("record-id", NULL, NULL, NULL, G_PARAM_READWRITE);
  properties[PROP_DETAIL_LINE] =
    g_param_spec_boolean ("detail-line", NULL, NULL, FALSE,
                          G_PARAM_READWRITE | G_PARAM_CONSTRUCT_ONLY);
  g_object_class_install_properties (object_class, N_PROPS, properties);
}

static void
ka_person_cell_init (KaPersonCell *self)
{
  (void) self;
}

GtkCellRenderer *
ka_person_cell_new (gboolean detail_line)
{
  return g_object_new (KA_TYPE_PERSON_CELL, "detail-line", detail_line, NULL);
}
