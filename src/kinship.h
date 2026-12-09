#ifndef KA_KINSHIP_H
#define KA_KINSHIP_H

#include "model.h"

typedef enum {
  KA_GROUP_PARENTS,
  KA_GROUP_SIBLINGS,
  KA_GROUP_PARTNERS,
  KA_GROUP_CHILDREN,
  KA_GROUP_GRANDPARENTS,
  KA_GROUP_GRANDCHILDREN,
  KA_GROUP_ANCESTORS,
  KA_GROUP_DESCENDANTS,
  KA_GROUP_EXTENDED,
  KA_GROUP_MARRIAGE,
  KA_N_GROUPS
} KaGroup;

typedef struct {
  KaPerson *person;
  KaGroup group;
  char *label;   /* "Mother", "First cousin once removed", ... */
  int rank;      /* order within the group, closest first */
} KaRelative;

const char *ka_group_title (KaGroup group);

/* Everyone related to `focus` by blood, plus partners and the closest
 * relatives by marriage. Each person appears once, under their closest
 * relationship, sorted by group. Free with g_ptr_array_unref. */
GPtrArray *ka_relatives (KaPerson *focus);

#endif
