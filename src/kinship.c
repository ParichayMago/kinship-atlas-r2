#include "kinship.h"

#include <stdlib.h>
#include <string.h>

const char *
ka_group_title (KaGroup group)
{
  switch (group)
    {
    case KA_GROUP_PARENTS:       return "Parents";
    case KA_GROUP_SIBLINGS:      return "Siblings";
    case KA_GROUP_PARTNERS:      return "Partners";
    case KA_GROUP_CHILDREN:      return "Children";
    case KA_GROUP_GRANDPARENTS:  return "Grandparents";
    case KA_GROUP_GRANDCHILDREN: return "Grandchildren";
    case KA_GROUP_ANCESTORS:     return "Earlier ancestors";
    case KA_GROUP_DESCENDANTS:   return "Later descendants";
    case KA_GROUP_EXTENDED:      return "Extended family";
    case KA_GROUP_MARRIAGE:      return "Family by marriage";
    case KA_N_GROUPS:            break;
    }
  return "";
}

/* ---- relationship names ------------------------------------------------ */

static const char *
by_sex (KaSex sex, const char *male, const char *female, const char *neutral)
{
  if (sex == KA_SEX_MALE)
    return male;
  if (sex == KA_SEX_FEMALE)
    return female;
  return neutral;
}

static char *
greats (int count)
{
  if (count <= 0)
    return g_strdup ("");
  if (count == 1)
    return g_strdup ("great-");
  if (count == 2)
    return g_strdup ("great-great-");
  return g_strdup_printf ("%d\u00d7 great-", count);
}

static char *
ordinal (int n)
{
  static const char *words[] = { "first", "second", "third", "fourth", "fifth",
                                 "sixth", "seventh", "eighth", "ninth", "tenth" };
  if (n >= 1 && n <= (int) G_N_ELEMENTS (words))
    return g_strdup (words[n - 1]);

  const char *suffix = "th";
  if (n % 100 < 11 || n % 100 > 13)
    {
      if (n % 10 == 1)
        suffix = "st";
      else if (n % 10 == 2)
        suffix = "nd";
      else if (n % 10 == 3)
        suffix = "rd";
    }
  return g_strdup_printf ("%d%s", n, suffix);
}

/* Names the relative who is `down` generations below the ancestor that the
 * focus person reaches by going `up` generations. */
static char *
blood_label (int up, int down, KaSex sex, gboolean half)
{
  char *prefix = NULL;
  char *label;

  if (up == 0)
    {
      if (down == 1)
        label = g_strdup (by_sex (sex, "son", "daughter", "child"));
      else
        {
          prefix = greats (down - 2);
          label = g_strconcat (prefix, by_sex (sex, "grandson", "granddaughter",
                                               "grandchild"), NULL);
        }
    }
  else if (down == 0)
    {
      if (up == 1)
        label = g_strdup (by_sex (sex, "father", "mother", "parent"));
      else
        {
          prefix = greats (up - 2);
          label = g_strconcat (prefix, by_sex (sex, "grandfather", "grandmother",
                                               "grandparent"), NULL);
        }
    }
  else if (up == 1 && down == 1)
    {
      label = g_strconcat (half ? "half-" : "",
                           by_sex (sex, "brother", "sister", "sibling"), NULL);
    }
  else if (up == 1)
    {
      if (down == 2)
        prefix = g_strdup ("");
      else
        {
          char *g = greats (down - 3);
          prefix = g_strconcat (g, "grand", NULL);
          g_free (g);
        }
      if (sex == KA_SEX_MALE)
        label = g_strconcat (prefix, "nephew", NULL);
      else if (sex == KA_SEX_FEMALE)
        label = g_strconcat (prefix, "niece", NULL);
      else
        label = g_strconcat (prefix, "niece or ", prefix, "nephew", NULL);
    }
  else if (down == 1)
    {
      prefix = greats (up - 2);
      if (sex == KA_SEX_MALE)
        label = g_strconcat (prefix, "uncle", NULL);
      else if (sex == KA_SEX_FEMALE)
        label = g_strconcat (prefix, "aunt", NULL);
      else
        label = g_strconcat (prefix, "aunt or ", prefix, "uncle", NULL);
    }
  else
    {
      int degree = MIN (up, down) - 1;
      int removed = abs (up - down);
      prefix = ordinal (degree);
      if (removed == 0)
        label = g_strconcat (prefix, " cousin", NULL);
      else if (removed == 1)
        label = g_strconcat (prefix, " cousin once removed", NULL);
      else if (removed == 2)
        label = g_strconcat (prefix, " cousin twice removed", NULL);
      else
        label = g_strdup_printf ("%s cousin %d times removed", prefix, removed);
    }

  g_free (prefix);
  label[0] = g_ascii_toupper (label[0]);
  return label;
}

/* ---- walking the tree -------------------------------------------------- */

typedef struct {
  int up;
  int down;
} Distance;

typedef struct {
  KaPerson *focus;
  GPtrArray *relatives;   /* KaRelative* */
  GHashTable *listed;     /* KaPerson* -> KaRelative* */
} Builder;

static void
relative_free (gpointer data)
{
  KaRelative *relative = data;
  g_free (relative->label);
  g_free (relative);
}

static void
add_relative (Builder *builder, KaPerson *person, KaGroup group, int rank,
              char *label)
{
  KaRelative *relative = g_hash_table_lookup (builder->listed, person);
  if (relative == NULL)
    {
      relative = g_new0 (KaRelative, 1);
      relative->person = person;
      g_ptr_array_add (builder->relatives, relative);
      g_hash_table_insert (builder->listed, person, relative);
    }
  else
    g_free (relative->label);

  relative->group = group;
  relative->rank = rank;
  relative->label = label;
}

static gboolean
is_listed (Builder *builder, KaPerson *person)
{
  return person == builder->focus || g_hash_table_contains (builder->listed, person);
}

static GPtrArray *
parents_of (KaPerson *person)
{
  GPtrArray *parents = g_ptr_array_new ();
  for (guint i = 0; i < person->parent_families->len; i++)
    {
      KaFamily *family = g_ptr_array_index (person->parent_families, i);
      for (guint j = 0; j < family->partners->len; j++)
        {
          KaPerson *parent = g_ptr_array_index (family->partners, j);
          if (!g_ptr_array_find (parents, parent, NULL))
            g_ptr_array_add (parents, parent);
        }
    }
  return parents;
}

static gboolean
improve (GHashTable *best, KaPerson *person, int up, int down)
{
  Distance *known = g_hash_table_lookup (best, person);
  if (known != NULL)
    {
      if (up + down >= known->up + known->down)
        return FALSE;
      known->up = up;
      known->down = down;
      return TRUE;
    }
  known = g_new (Distance, 1);
  known->up = up;
  known->down = down;
  g_hash_table_insert (best, person, known);
  return TRUE;
}

/* Records everyone below the people in `queue`, who were just reached by
 * going `up` generations from the focus person. */
static void
descend (GHashTable *best, GPtrArray *queue, int up)
{
  for (guint head = 0; head < queue->len; head++)
    {
      KaPerson *person = g_ptr_array_index (queue, head);
      int down = ((Distance *) g_hash_table_lookup (best, person))->down;
      for (guint f = 0; f < person->own_families->len; f++)
        {
          KaFamily *family = g_ptr_array_index (person->own_families, f);
          for (guint c = 0; c < family->children->len; c++)
            {
              KaPerson *child = g_ptr_array_index (family->children, c);
              if (improve (best, child, up, down + 1))
                g_ptr_array_add (queue, child);
            }
        }
    }
}

/* Finds, for every blood relative, the shortest path up to a shared ancestor
 * and back down. A person who is already reached by a path at least as short
 * is not expanded again, which also keeps damaged files with ancestry loops
 * from recursing forever. */
static GHashTable *
blood_distances (KaPerson *focus)
{
  GHashTable *best = g_hash_table_new_full (NULL, NULL, NULL, g_free);
  GHashTable *depth = g_hash_table_new (NULL, NULL);
  GPtrArray *ancestors = g_ptr_array_new ();

  g_ptr_array_add (ancestors, focus);
  g_hash_table_insert (depth, focus, GINT_TO_POINTER (0));
  for (guint i = 0; i < ancestors->len; i++)
    {
      KaPerson *person = g_ptr_array_index (ancestors, i);
      int up = GPOINTER_TO_INT (g_hash_table_lookup (depth, person));
      GPtrArray *parents = parents_of (person);
      for (guint j = 0; j < parents->len; j++)
        {
          KaPerson *parent = g_ptr_array_index (parents, j);
          if (!g_hash_table_contains (depth, parent))
            {
              g_hash_table_insert (depth, parent, GINT_TO_POINTER (up + 1));
              g_ptr_array_add (ancestors, parent);
            }
        }
      g_ptr_array_unref (parents);
    }

  GPtrArray *queue = g_ptr_array_new ();
  for (guint i = 0; i < ancestors->len; i++)
    {
      KaPerson *ancestor = g_ptr_array_index (ancestors, i);
      int up = GPOINTER_TO_INT (g_hash_table_lookup (depth, ancestor));

      g_ptr_array_set_size (queue, 0);
      if (improve (best, ancestor, up, 0))
        g_ptr_array_add (queue, ancestor);
      descend (best, queue, up);

      /* A family that records children but no parents still makes those
       * children siblings: treat the unrecorded parents as the shared
       * ancestor one generation further up. */
      for (guint f = 0; f < ancestor->parent_families->len; f++)
        {
          KaFamily *family = g_ptr_array_index (ancestor->parent_families, f);
          if (family->partners->len > 0)
            continue;
          g_ptr_array_set_size (queue, 0);
          for (guint c = 0; c < family->children->len; c++)
            {
              KaPerson *child = g_ptr_array_index (family->children, c);
              if (improve (best, child, up + 1, 1))
                g_ptr_array_add (queue, child);
            }
          descend (best, queue, up + 1);
        }
    }

  g_ptr_array_unref (queue);
  g_ptr_array_unref (ancestors);
  g_hash_table_unref (depth);
  return best;
}

static gboolean
are_full_siblings (KaPerson *a, KaPerson *b)
{
  for (guint i = 0; i < a->parent_families->len; i++)
    if (g_ptr_array_find (b->parent_families, g_ptr_array_index (a->parent_families, i), NULL))
      return TRUE;

  GPtrArray *pa = parents_of (a);
  GPtrArray *pb = parents_of (b);
  guint shared = 0;
  for (guint i = 0; i < pa->len; i++)
    if (g_ptr_array_find (pb, g_ptr_array_index (pa, i), NULL))
      shared++;
  g_ptr_array_unref (pa);
  g_ptr_array_unref (pb);
  return shared >= 2;
}

static void
add_blood_relatives (Builder *builder)
{
  KaPerson *focus = builder->focus;
  GHashTable *best = blood_distances (focus);
  GHashTableIter iter;
  gpointer key, value;

  g_hash_table_iter_init (&iter, best);
  while (g_hash_table_iter_next (&iter, &key, &value))
    {
      KaPerson *person = key;
      Distance *d = value;
      KaGroup group;
      int rank = 0;
      gboolean half = FALSE;

      if (person == focus)
        continue;

      if (d->down == 0)
        {
          group = d->up == 1 ? KA_GROUP_PARENTS
                : d->up == 2 ? KA_GROUP_GRANDPARENTS : KA_GROUP_ANCESTORS;
          rank = d->up;
        }
      else if (d->up == 0)
        {
          group = d->down == 1 ? KA_GROUP_CHILDREN
                : d->down == 2 ? KA_GROUP_GRANDCHILDREN : KA_GROUP_DESCENDANTS;
          rank = d->down;
        }
      else if (d->up == 1 && d->down == 1)
        {
          group = KA_GROUP_SIBLINGS;
          half = !are_full_siblings (focus, person);
          rank = half ? 1 : 0;
        }
      else
        {
          group = KA_GROUP_EXTENDED;
          rank = (d->up + d->down) * 1000 + d->up;
        }

      add_relative (builder, person, group, rank,
                    blood_label (d->up, d->down, person->sex, half));
    }
  g_hash_table_unref (best);
}

enum {
  RANK_STEP_PARENT,
  RANK_PARENT_IN_LAW,
  RANK_SIBLING_IN_LAW,
  RANK_CHILD_IN_LAW,
  RANK_STEP_CHILD
};

static void
add_by_marriage (Builder *builder, KaPerson *person, int rank)
{
  const char *label = NULL;

  if (is_listed (builder, person))
    return;

  switch (rank)
    {
    case RANK_STEP_PARENT:
      label = by_sex (person->sex, "Stepfather", "Stepmother", "Step-parent");
      break;
    case RANK_PARENT_IN_LAW:
      label = by_sex (person->sex, "Father-in-law", "Mother-in-law", "Parent-in-law");
      break;
    case RANK_SIBLING_IN_LAW:
      label = by_sex (person->sex, "Brother-in-law", "Sister-in-law", "Sibling-in-law");
      break;
    case RANK_CHILD_IN_LAW:
      label = by_sex (person->sex, "Son-in-law", "Daughter-in-law", "Child-in-law");
      break;
    case RANK_STEP_CHILD:
      label = by_sex (person->sex, "Stepson", "Stepdaughter", "Stepchild");
      break;
    }
  add_relative (builder, person, KA_GROUP_MARRIAGE, rank, g_strdup (label));
}

static GPtrArray *
partners_of (KaPerson *person)
{
  GPtrArray *partners = g_ptr_array_new ();
  for (guint i = 0; i < person->own_families->len; i++)
    {
      KaFamily *family = g_ptr_array_index (person->own_families, i);
      for (guint j = 0; j < family->partners->len; j++)
        {
          KaPerson *partner = g_ptr_array_index (family->partners, j);
          if (partner != person && !g_ptr_array_find (partners, partner, NULL))
            g_ptr_array_add (partners, partner);
        }
    }
  return partners;
}

static GPtrArray *
children_of (KaPerson *person)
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

static GPtrArray *
siblings_of (KaPerson *person)
{
  GPtrArray *siblings = g_ptr_array_new ();
  GPtrArray *parents = parents_of (person);
  for (guint i = 0; i < parents->len; i++)
    {
      GPtrArray *children = children_of (g_ptr_array_index (parents, i));
      for (guint j = 0; j < children->len; j++)
        {
          KaPerson *child = g_ptr_array_index (children, j);
          if (child != person && !g_ptr_array_find (siblings, child, NULL))
            g_ptr_array_add (siblings, child);
        }
      g_ptr_array_unref (children);
    }
  /* Children of a family with no recorded parents are still siblings. */
  for (guint i = 0; i < person->parent_families->len; i++)
    {
      KaFamily *family = g_ptr_array_index (person->parent_families, i);
      for (guint j = 0; j < family->children->len; j++)
        {
          KaPerson *child = g_ptr_array_index (family->children, j);
          if (child != person && !g_ptr_array_find (siblings, child, NULL))
            g_ptr_array_add (siblings, child);
        }
    }
  g_ptr_array_unref (parents);
  return siblings;
}

static void
add_each_by_marriage (Builder *builder, GPtrArray *people, int rank)
{
  for (guint i = 0; i < people->len; i++)
    add_by_marriage (builder, g_ptr_array_index (people, i), rank);
  g_ptr_array_unref (people);
}

static void
add_relatives_by_marriage (Builder *builder)
{
  KaPerson *focus = builder->focus;
  GPtrArray *partners = partners_of (focus);
  GPtrArray *parents = parents_of (focus);
  GPtrArray *siblings = siblings_of (focus);
  GPtrArray *children = children_of (focus);

  /* A partner who is also a blood relative is listed as a partner. */
  for (guint i = 0; i < partners->len; i++)
    {
      KaPerson *partner = g_ptr_array_index (partners, i);
      add_relative (builder, partner, KA_GROUP_PARTNERS, 0,
                    g_strdup (by_sex (partner->sex, "Husband", "Wife", "Partner")));
    }

  for (guint i = 0; i < parents->len; i++)
    add_each_by_marriage (builder, partners_of (g_ptr_array_index (parents, i)),
                          RANK_STEP_PARENT);
  for (guint i = 0; i < partners->len; i++)
    add_each_by_marriage (builder, parents_of (g_ptr_array_index (partners, i)),
                          RANK_PARENT_IN_LAW);
  for (guint i = 0; i < siblings->len; i++)
    add_each_by_marriage (builder, partners_of (g_ptr_array_index (siblings, i)),
                          RANK_SIBLING_IN_LAW);
  for (guint i = 0; i < partners->len; i++)
    add_each_by_marriage (builder, siblings_of (g_ptr_array_index (partners, i)),
                          RANK_SIBLING_IN_LAW);
  for (guint i = 0; i < children->len; i++)
    add_each_by_marriage (builder, partners_of (g_ptr_array_index (children, i)),
                          RANK_CHILD_IN_LAW);
  for (guint i = 0; i < partners->len; i++)
    add_each_by_marriage (builder, children_of (g_ptr_array_index (partners, i)),
                          RANK_STEP_CHILD);

  g_ptr_array_unref (partners);
  g_ptr_array_unref (parents);
  g_ptr_array_unref (siblings);
  g_ptr_array_unref (children);
}

static int
compare_relatives (gconstpointer a, gconstpointer b)
{
  const KaRelative *ra = *(const KaRelative *const *) a;
  const KaRelative *rb = *(const KaRelative *const *) b;

  if (ra->group != rb->group)
    return ra->group < rb->group ? -1 : 1;
  if (ra->rank != rb->rank)
    return ra->rank < rb->rank ? -1 : 1;

  /* Oldest first; people with no recorded birth year go last. */
  int ya = ra->person->birth_year, yb = rb->person->birth_year;
  if (ya != yb)
    {
      if (ya == 0)
        return 1;
      if (yb == 0)
        return -1;
      return ya < yb ? -1 : 1;
    }
  if (ra->person->index != rb->person->index)
    return ra->person->index < rb->person->index ? -1 : 1;
  return 0;
}

GPtrArray *
ka_relatives (KaPerson *focus)
{
  Builder builder = {
    .focus = focus,
    .relatives = g_ptr_array_new_with_free_func (relative_free),
    .listed = g_hash_table_new (NULL, NULL),
  };

  add_blood_relatives (&builder);
  add_relatives_by_marriage (&builder);

  g_hash_table_unref (builder.listed);
  g_ptr_array_sort (builder.relatives, compare_relatives);
  return builder.relatives;
}

/* How many generations above (`up`) or below the people in `start` `person`
 * is, or 0 when not at all. `start` is used up. */
static int
generations_to (GPtrArray *start, KaPerson *person, gboolean up)
{
  GHashTable *seen = g_hash_table_new (NULL, NULL);
  GPtrArray *level = start;
  int found = 0;

  for (int depth = 1; level->len > 0 && found == 0; depth++)
    {
      GPtrArray *next = g_ptr_array_new ();
      for (guint i = 0; i < level->len && found == 0; i++)
        {
          KaPerson *relative = g_ptr_array_index (level, i);
          if (relative == person)
            found = depth;
          else if (g_hash_table_add (seen, relative))
            {
              GPtrArray *beyond = up ? parents_of (relative) : children_of (relative);
              g_ptr_array_extend_and_steal (next, beyond);
            }
        }
      g_ptr_array_unref (level);
      level = next;
    }

  g_ptr_array_unref (level);
  g_hash_table_unref (seen);
  return found;
}

char *
ka_place_lineage (KaPerson *place, KaPerson *person)
{
  /* The place is the families the file puts `place` in. Their other members
   * are as they stand now, which may be records chosen for other places. */
  GPtrArray *parents = g_ptr_array_new ();
  GPtrArray *children = g_ptr_array_new ();

  for (guint i = 0; i < place->recorded_parent_families->len; i++)
    {
      KaFamily *family = g_ptr_array_index (place->recorded_parent_families, i);
      for (guint j = 0; j < family->partners->len; j++)
        g_ptr_array_add (parents, g_ptr_array_index (family->partners, j));
    }
  for (guint i = 0; i < place->recorded_own_families->len; i++)
    {
      KaFamily *family = g_ptr_array_index (place->recorded_own_families, i);
      for (guint j = 0; j < family->children->len; j++)
        g_ptr_array_add (children, g_ptr_array_index (family->children, j));
    }

  int up = generations_to (parents, person, TRUE);
  int down = generations_to (children, person, FALSE);

  if (up == 0 && down == 0)
    return NULL;
  if (up != 0 && (down == 0 || up <= down))
    return blood_label (up, 0, person->sex, FALSE);
  return blood_label (0, down, person->sex, FALSE);
}
