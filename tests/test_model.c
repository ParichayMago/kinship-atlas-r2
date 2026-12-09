#include <glib.h>
#include <gio/gio.h>
#include <glib/gstdio.h>
#include <string.h>

#include "kinship.h"
#include "lineup.h"
#include "model.h"
#include "session.h"

#define FIXTURE FIXTURE_DIR "/family.ged"

static KaTree *
parse_ok (const char *text)
{
  GError *error = NULL;
  KaTree *tree = ka_tree_parse (text, -1, &error);
  g_assert_no_error (error);
  g_assert_nonnull (tree);
  return tree;
}

static KaPerson *
person (KaTree *tree, const char *id)
{
  KaPerson *found = ka_tree_find (tree, id);
  if (found == NULL)
    g_error ("no person %s", id);
  return found;
}

/* "I2=Husband I3=Son ..." in list order, so that a test states the whole
 * result and an unexpected extra relative fails it. */
static char *
relatives_text (KaTree *tree, const char *id)
{
  GPtrArray *relatives = ka_relatives (person (tree, id));
  GString *text = g_string_new (NULL);
  for (guint i = 0; i < relatives->len; i++)
    {
      KaRelative *relative = g_ptr_array_index (relatives, i);
      g_string_append_printf (text, "%s%s=%s", i > 0 ? " " : "", relative->person->id,
                              relative->label);
    }
  g_ptr_array_unref (relatives);
  return g_string_free (text, FALSE);
}

static void
assert_relatives (KaTree *tree, const char *id, const char *expected)
{
  char *actual = relatives_text (tree, id);
  g_assert_cmpstr (actual, ==, expected);
  g_free (actual);
}

static const char *
label_of (GPtrArray *relatives, const char *id)
{
  for (guint i = 0; i < relatives->len; i++)
    {
      KaRelative *relative = g_ptr_array_index (relatives, i);
      if (strcmp (relative->person->id, id) == 0)
        return relative->label;
    }
  return NULL;
}

/* ---- the example tree -------------------------------------------------- */

static void
test_fixture_loads (void)
{
  GError *error = NULL;
  KaTree *tree = ka_tree_load_file (FIXTURE, &error);
  g_assert_no_error (error);
  g_assert_cmpuint (tree->people->len, ==, 5);
  g_assert_cmpuint (tree->families->len, ==, 2);
  g_assert_cmpuint (tree->n_warnings, ==, 0);

  KaPerson *robin = person (tree, "I3");
  g_assert_cmpstr (robin->name, ==, "Robin Moss");
  g_assert_cmpint (robin->birth_year, ==, 1876);
  g_assert_cmpint (robin->sex, ==, KA_SEX_MALE);
  g_assert_cmpuint (robin->parent_families->len, ==, 1);
  g_assert_cmpuint (robin->own_families->len, ==, 1);
  ka_tree_free (tree);
}

static void
test_two_adas_are_separate_records (void)
{
  KaTree *tree = ka_tree_load_file (FIXTURE, NULL);
  KaPerson *elder = person (tree, "I1");
  KaPerson *younger = person (tree, "I5");

  g_assert_true (elder != younger);
  g_assert_cmpstr (elder->name, ==, "Ada Moss");
  g_assert_cmpstr (younger->name, ==, "Ada Moss");
  g_assert_cmpint (elder->birth_year, ==, 1850);
  g_assert_cmpint (younger->birth_year, ==, 1904);

  /* Each keeps her own links: the elder has a family, the younger parents. */
  g_assert_cmpuint (elder->own_families->len, ==, 1);
  g_assert_cmpuint (elder->parent_families->len, ==, 0);
  g_assert_cmpuint (younger->own_families->len, ==, 0);
  g_assert_cmpuint (younger->parent_families->len, ==, 1);

  GPtrArray *namesakes = ka_tree_namesakes (tree, elder);
  g_assert_cmpuint (namesakes->len, ==, 1);
  g_assert_true (g_ptr_array_index (namesakes, 0) == younger);
  g_ptr_array_unref (namesakes);

  namesakes = ka_tree_namesakes (tree, person (tree, "I3"));
  g_assert_cmpuint (namesakes->len, ==, 0);
  g_ptr_array_unref (namesakes);
  ka_tree_free (tree);
}

static void
test_fixture_relatives (void)
{
  KaTree *tree = ka_tree_load_file (FIXTURE, NULL);

  assert_relatives (tree, "I1", "I2=Husband I3=Son I5=Grandchild I4=Daughter-in-law");
  assert_relatives (tree, "I2", "I1=Wife I3=Son I5=Grandchild I4=Daughter-in-law");
  /* Both Adas are relatives of Robin and of Clara, as different people. */
  assert_relatives (tree, "I3", "I2=Father I1=Mother I4=Wife I5=Child");
  assert_relatives (tree, "I4", "I3=Husband I5=Child I2=Father-in-law I1=Mother-in-law");
  assert_relatives (tree, "I5", "I3=Father I4=Mother I2=Grandfather I1=Grandmother");
  ka_tree_free (tree);
}

/* ---- relationship names ------------------------------------------------ */

static const char EXTENDED[] =
  "0 HEAD\n"
  "0 @GG1@ INDI\n1 NAME Gabe /Hale/\n1 SEX M\n1 FAMS @F0@\n"
  "0 @GG2@ INDI\n1 NAME Gail /Hale/\n1 SEX F\n1 FAMS @F0@\n"
  "0 @G1@ INDI\n1 NAME Gus /Hale/\n1 SEX M\n1 BIRT\n2 DATE 1900\n"
  "0 @GU@ INDI\n1 NAME Greta /Hale/\n1 SEX F\n1 BIRT\n2 DATE 1902\n"
  "0 @G2@ INDI\n1 NAME Gwen /Hale/\n1 SEX F\n"
  "0 @P1@ INDI\n1 NAME Paul /Hale/\n1 SEX M\n"
  "0 @U1@ INDI\n1 NAME Una /Hale/\n1 SEX F\n"
  "0 @P2@ INDI\n1 NAME Pia /Hale/\n1 SEX F\n"
  "0 @X@ INDI\n1 NAME Xena /Roe/\n1 SEX F\n"
  "0 @SP@ INDI\n1 NAME Sam /Poe/\n1 SEX M\n"
  "0 @ME@ INDI\n1 NAME Max /Hale/\n1 SEX M\n1 BIRT\n2 DATE 1950\n"
  "0 @SIS@ INDI\n1 NAME Sue /Hale/\n1 SEX F\n1 BIRT\n2 DATE 1952\n"
  "0 @HALF@ INDI\n1 NAME Hal /Hale/\n1 SEX M\n1 BIRT\n2 DATE 1960\n"
  "0 @V@ INDI\n1 NAME Vic /Lee/\n1 SEX M\n"
  "0 @C1@ INDI\n1 NAME Cora /Lee/\n1 SEX F\n"
  "0 @C2@ INDI\n1 NAME Cody /Lee/\n1 SEX M\n"
  "0 @BIL@ INDI\n1 NAME Bob /Day/\n1 SEX M\n"
  "0 @N1@ INDI\n1 NAME Nia /Day/\n1 SEX F\n"
  "0 @GN@ INDI\n1 NAME Gil /Day/\n1 SEX M\n"
  "0 @W@ INDI\n1 NAME Wen /Kay/\n1 SEX F\n"
  "0 @WF@ INDI\n1 NAME Walt /Kay/\n1 SEX M\n"
  "0 @WM@ INDI\n1 NAME Wilma /Kay/\n1 SEX F\n"
  "0 @WS@ INDI\n1 NAME Wes /Kay/\n1 SEX M\n"
  "0 @EX@ INDI\n1 NAME Ed /Fox/\n1 SEX M\n"
  "0 @STEP@ INDI\n1 NAME Stu /Fox/\n1 SEX M\n"
  "0 @K1@ INDI\n1 NAME Kim /Hale/\n1 SEX F\n"
  "0 @KS@ INDI\n1 NAME Ken /Orr/\n1 SEX M\n"
  "0 @GK@ INDI\n1 NAME Gray /Orr/\n"
  "0 @GC@ INDI\n1 NAME Gina /Ash/\n1 SEX F\n"
  "0 @SC@ INDI\n1 NAME Seth /Ash/\n1 SEX M\n"
  "0 @F0@ FAM\n1 HUSB @GG1@\n1 WIFE @GG2@\n1 CHIL @G1@\n1 CHIL @GU@\n"
  "0 @F1@ FAM\n1 HUSB @G1@\n1 WIFE @G2@\n1 CHIL @P1@\n1 CHIL @U1@\n"
  "0 @F2@ FAM\n1 HUSB @P1@\n1 WIFE @P2@\n1 CHIL @ME@\n1 CHIL @SIS@\n"
  "0 @F3@ FAM\n1 HUSB @P1@\n1 WIFE @X@\n1 CHIL @HALF@\n"
  "0 @F4@ FAM\n1 HUSB @SP@\n1 WIFE @P2@\n"
  "0 @F5@ FAM\n1 HUSB @V@\n1 WIFE @U1@\n1 CHIL @C1@\n"
  "0 @F6@ FAM\n1 WIFE @C1@\n1 CHIL @C2@\n"
  "0 @F7@ FAM\n1 HUSB @BIL@\n1 WIFE @SIS@\n1 CHIL @N1@\n"
  "0 @F8@ FAM\n1 WIFE @N1@\n1 CHIL @GN@\n"
  "0 @F9@ FAM\n1 HUSB @ME@\n1 WIFE @W@\n1 CHIL @K1@\n"
  "0 @F10@ FAM\n1 HUSB @WF@\n1 WIFE @WM@\n1 CHIL @W@\n1 CHIL @WS@\n"
  "0 @F11@ FAM\n1 HUSB @EX@\n1 WIFE @W@\n1 CHIL @STEP@\n"
  "0 @F12@ FAM\n1 HUSB @KS@\n1 WIFE @K1@\n1 CHIL @GK@\n"
  "0 @F13@ FAM\n1 WIFE @GU@\n1 CHIL @GC@\n"
  "0 @F14@ FAM\n1 WIFE @GC@\n1 CHIL @SC@\n"
  "0 TRLR\n";

static void
test_relationship_names (void)
{
  static const struct { const char *id, *label; } expected[] = {
    { "P1", "Father" }, { "P2", "Mother" },
    { "SIS", "Sister" }, { "HALF", "Half-brother" },
    { "W", "Wife" }, { "K1", "Daughter" },
    { "G1", "Grandfather" }, { "G2", "Grandmother" }, { "GK", "Grandchild" },
    { "GG1", "Great-grandfather" }, { "GG2", "Great-grandmother" },
    { "U1", "Aunt" }, { "GU", "Great-aunt" },
    { "N1", "Niece" }, { "GN", "Grandnephew" },
    { "C1", "First cousin" }, { "C2", "First cousin once removed" },
    { "GC", "First cousin once removed" }, { "SC", "Second cousin" },
    { "SP", "Stepfather" }, { "X", "Stepmother" }, { "STEP", "Stepson" },
    { "WF", "Father-in-law" }, { "WM", "Mother-in-law" },
    { "WS", "Brother-in-law" }, { "BIL", "Brother-in-law" }, { "KS", "Son-in-law" },
  };
  KaTree *tree = parse_ok (EXTENDED);
  GPtrArray *relatives = ka_relatives (person (tree, "ME"));

  for (gsize i = 0; i < G_N_ELEMENTS (expected); i++)
    g_assert_cmpstr (label_of (relatives, expected[i].id), ==, expected[i].label);

  /* An aunt's husband and a wife's former husband are not counted. */
  g_assert_null (label_of (relatives, "V"));
  g_assert_null (label_of (relatives, "EX"));
  g_assert_null (label_of (relatives, "ME"));
  g_assert_cmpuint (relatives->len, ==, G_N_ELEMENTS (expected));

  /* Groups come in a fixed order, closest first. */
  int previous = -1;
  for (guint i = 0; i < relatives->len; i++)
    {
      KaRelative *relative = g_ptr_array_index (relatives, i);
      g_assert_cmpint (relative->group, >=, previous);
      previous = relative->group;
    }
  g_assert_cmpint (((KaRelative *) g_ptr_array_index (relatives, 0))->group, ==, KA_GROUP_PARENTS);
  g_ptr_array_unref (relatives);

  /* The same links read from the other end. */
  relatives = ka_relatives (person (tree, "GG2"));
  g_assert_cmpstr (label_of (relatives, "ME"), ==, "Great-grandson");
  g_assert_cmpstr (label_of (relatives, "K1"), ==, "Great-great-granddaughter");
  g_assert_cmpstr (label_of (relatives, "GK"), ==, "3\u00d7 great-grandchild");
  g_ptr_array_unref (relatives);

  relatives = ka_relatives (person (tree, "GK"));
  g_assert_cmpstr (label_of (relatives, "GG1"), ==, "3\u00d7 great-grandfather");
  g_assert_cmpstr (label_of (relatives, "U1"), ==, "Great-great-aunt");
  g_assert_cmpstr (label_of (relatives, "SIS"), ==, "Great-aunt");
  g_assert_cmpstr (label_of (relatives, "SC"), ==, "Second cousin twice removed");
  g_ptr_array_unref (relatives);
  ka_tree_free (tree);
}

static void
test_unrecorded_sex_gets_neutral_names (void)
{
  /* No SEX, HUSB or WIFE anywhere: parents point at their families with
   * FAMS, so nothing says whether they are mothers or fathers. */
  KaTree *tree = parse_ok (
    "0 HEAD\n"
    "0 @P@ INDI\n1 NAME P\n1 FAMS @F1@\n"
    "0 @A@ INDI\n1 NAME A\n"
    "0 @B@ INDI\n1 NAME B\n1 FAMS @F2@\n"
    "0 @C@ INDI\n1 NAME C\n1 FAMS @F3@\n"
    "0 @D@ INDI\n1 NAME D\n"
    "0 @E@ INDI\n1 NAME E\n"
    "0 @F1@ FAM\n1 CHIL @A@\n1 CHIL @B@\n"
    "0 @F2@ FAM\n1 CHIL @C@\n"
    "0 @F3@ FAM\n1 CHIL @D@\n1 CHIL @E@\n"
    "0 TRLR\n");

  assert_relatives (tree, "A", "P=Parent B=Sibling C=Niece or nephew "
                               "D=Grandniece or grandnephew E=Grandniece or grandnephew");
  assert_relatives (tree, "D", "C=Parent E=Sibling B=Grandparent P=Great-grandparent "
                               "A=Great-aunt or great-uncle");
  assert_relatives (tree, "C", "B=Parent D=Child E=Child P=Grandparent A=Aunt or uncle");
  assert_relatives (tree, "P", "A=Child B=Child C=Grandchild D=Great-grandchild "
                               "E=Great-grandchild");
  ka_tree_free (tree);
}

static void
test_siblings_without_recorded_parents (void)
{
  KaTree *tree = parse_ok (
    "0 HEAD\n"
    "0 @A@ INDI\n1 NAME Ann /Orphan/\n1 SEX F\n"
    "0 @B@ INDI\n1 NAME Ben /Orphan/\n1 SEX M\n"
    "0 @N@ INDI\n1 NAME Ned /Orphan/\n1 SEX M\n"
    "0 @F1@ FAM\n1 CHIL @A@\n1 CHIL @B@\n"
    "0 @F2@ FAM\n1 HUSB @B@\n1 CHIL @N@\n"
    "0 TRLR\n");
  assert_relatives (tree, "A", "B=Brother N=Nephew");
  assert_relatives (tree, "N", "B=Father A=Aunt");
  ka_tree_free (tree);
}

static void
test_partner_who_is_also_a_cousin (void)
{
  KaTree *tree = parse_ok (
    "0 HEAD\n"
    "0 @G@ INDI\n1 NAME Gran\n1 SEX F\n"
    "0 @P@ INDI\n1 NAME Pat\n1 SEX F\n"
    "0 @Q@ INDI\n1 NAME Quin\n1 SEX M\n"
    "0 @A@ INDI\n1 NAME Al\n1 SEX M\n"
    "0 @B@ INDI\n1 NAME Bea\n1 SEX F\n"
    "0 @F1@ FAM\n1 WIFE @G@\n1 CHIL @P@\n1 CHIL @Q@\n"
    "0 @F2@ FAM\n1 WIFE @P@\n1 CHIL @A@\n"
    "0 @F3@ FAM\n1 HUSB @Q@\n1 CHIL @B@\n"
    "0 @F4@ FAM\n1 HUSB @A@\n1 WIFE @B@\n"
    "0 TRLR\n");
  /* Bea appears once, as Al's wife; her father is both uncle and in-law and
   * is listed under the blood relationship. */
  assert_relatives (tree, "A", "P=Mother B=Wife G=Grandmother Q=Uncle");
  ka_tree_free (tree);
}

static void
test_ancestry_loop_terminates (void)
{
  /* A is recorded as B's parent and B as A's parent. */
  KaTree *tree = parse_ok (
    "0 HEAD\n"
    "0 @A@ INDI\n1 NAME A\n0 @B@ INDI\n1 NAME B\n0 @C@ INDI\n1 NAME C\n"
    "0 @F1@ FAM\n1 HUSB @A@\n1 CHIL @B@\n1 CHIL @C@\n"
    "0 @F2@ FAM\n1 HUSB @B@\n1 CHIL @A@\n"
    "0 TRLR\n");
  GPtrArray *relatives = ka_relatives (person (tree, "A"));
  g_assert_cmpuint (relatives->len, ==, 2);
  g_assert_nonnull (label_of (relatives, "B"));
  g_assert_nonnull (label_of (relatives, "C"));
  g_ptr_array_unref (relatives);
  ka_tree_free (tree);
}

/* ---- reading files ----------------------------------------------------- */

static void
test_tolerant_line_reading (void)
{
  /* A byte-order mark, Windows line endings, indentation, blank lines and
   * lower-case tags all appear in real exports. */
  KaTree *tree = parse_ok (
    "\xEF\xBB\xBF" "0 HEAD\r\n"
    "0 @I1@ INDI\r\n"
    "  1 NAME  Jos\xC3\xA9  /Garc\xC3\xAD" "a/ \r\n"
    "\r\n"
    "1 sex m\r\n"
    "1 BIRT\r\n"
    "2 DATE ABT 12 JAN 1850\r\n"
    "2 PLAC Sevilla\r\n"
    "1 DEAT\r\n"
    "2 DATE BEF 1912\r\n"
    "1 NAME Pepe /Garc\xC3\xAD" "a/\r\n"
    "0 TRLR\r\n");
  KaPerson *p = person (tree, "I1");

  g_assert_cmpuint (tree->n_warnings, ==, 0);
  g_assert_cmpstr (p->name, ==, "Jos\xC3\xA9 Garc\xC3\xAD" "a");
  g_assert_cmpint (p->sex, ==, KA_SEX_MALE);
  g_assert_cmpstr (p->birth_date, ==, "ABT 12 JAN 1850");
  g_assert_cmpstr (p->birth_place, ==, "Sevilla");
  g_assert_cmpint (p->birth_year, ==, 1850);
  g_assert_cmpint (p->death_year, ==, 1912);

  char *lifespan = ka_person_lifespan (p);
  char *born = ka_date_long (p->birth_date);
  g_assert_cmpstr (lifespan, ==, "c. 1850\u2013before 1912");
  g_assert_cmpstr (born, ==, "about 12 Jan 1850");
  g_free (lifespan);
  g_free (born);
  ka_tree_free (tree);
}

static void
test_old_mac_line_endings_and_latin1 (void)
{
  KaTree *tree = parse_ok ("0 HEAD\r0 @I1@ INDI\r1 NAME Ren\xE9" "e /Dub\xE9/\r0 TRLR\r");
  g_assert_cmpstr (person (tree, "I1")->name, ==, "Ren\xC3\xA9" "e Dub\xC3\xA9");
  ka_tree_free (tree);
}

static void
test_utf16_file (void)
{
  const char *text = "0 HEAD\n0 @I1@ INDI\n1 NAME Zo\xC3\xAB /Moss/\n0 TRLR\n";
  gsize length = 0;
  char *utf16 = g_convert (text, -1, "UTF-16", "UTF-8", NULL, &length, NULL);
  g_assert_nonnull (utf16);

  GError *error = NULL;
  KaTree *tree = ka_tree_parse (utf16, length, &error);
  g_assert_no_error (error);
  g_assert_cmpstr (person (tree, "I1")->name, ==, "Zo\xC3\xAB Moss");
  ka_tree_free (tree);
  g_free (utf16);
}

static void
test_dates (void)
{
  g_assert_cmpint (ka_date_year ("1850"), ==, 1850);
  g_assert_cmpint (ka_date_year ("12 JAN 1850"), ==, 1850);
  g_assert_cmpint (ka_date_year ("BET 1850 AND 1855"), ==, 1850);
  g_assert_cmpint (ka_date_year ("3 MAR 987"), ==, 987);
  g_assert_cmpint (ka_date_year ("12 JAN"), ==, 0);
  g_assert_cmpint (ka_date_year ("(unknown)"), ==, 0);
  g_assert_cmpint (ka_date_year (NULL), ==, 0);

  KaPerson p = { 0 };
  char *text = ka_person_lifespan (&p);
  g_assert_null (text);

  p.birth_date = "1850";
  text = ka_person_lifespan (&p);
  g_assert_cmpstr (text, ==, "b. 1850");
  g_free (text);

  p.death_date = "AFT 3 MAY 1912";
  text = ka_person_lifespan (&p);
  g_assert_cmpstr (text, ==, "1850\u2013after 1912");
  g_free (text);

  p.birth_date = NULL;
  text = ka_person_lifespan (&p);
  g_assert_cmpstr (text, ==, "d. after 1912");
  g_free (text);

  text = ka_date_long ("BET 1850 AND 1855");
  g_assert_cmpstr (text, ==, "between 1850 and 1855");
  g_free (text);
  g_assert_null (ka_date_long (NULL));
  g_assert_null (ka_date_long ("  "));
}

static void
test_links_recorded_on_one_side_only (void)
{
  /* The family lists no members; each person points at it instead. */
  KaTree *tree = parse_ok (
    "0 HEAD\n"
    "0 @I1@ INDI\n1 NAME Ma\n1 SEX F\n1 FAMS @F1@\n"
    "0 @I2@ INDI\n1 NAME Kid\n1 FAMC @F1@\n"
    "0 @F1@ FAM\n"
    "0 @I3@ INDI\n1 NAME Pa\n1 SEX M\n"
    "0 @I4@ INDI\n1 NAME Tot\n"
    /* And the other way round: only the family records the links. */
    "0 @F2@ FAM\n1 HUSB @I3@\n1 CHIL @I4@\n"
    "0 TRLR\n");
  g_assert_cmpuint (tree->n_warnings, ==, 0);
  assert_relatives (tree, "I2", "I1=Mother");
  assert_relatives (tree, "I1", "I2=Child");
  assert_relatives (tree, "I4", "I3=Father");
  ka_tree_free (tree);
}

static void
test_names (void)
{
  KaTree *tree = parse_ok (
    "0 HEAD\n"
    "0 @I1@ INDI\n1 NAME Mary Ann/Smith/Jr.\n"
    "0 @I2@ INDI\n1 NAME //\n"
    "0 @I3@ INDI\n1 SEX F\n"
    "0 @I4@ INDI\n1 NAME\n2 GIVN Lena\n2 SURN Ortiz\n"
    "0 @I5@ INDI\n1 NAME mary ann /SMITH/ jr.\n"
    "0 TRLR\n");
  g_assert_cmpstr (person (tree, "I1")->name, ==, "Mary Ann Smith Jr.");
  g_assert_cmpstr (person (tree, "I2")->name, ==, "Unnamed person");
  g_assert_cmpstr (person (tree, "I3")->name, ==, "Unnamed person");
  g_assert_cmpstr (person (tree, "I4")->name, ==, "Lena Ortiz");

  /* Names match whatever their capitals; unnamed records never match. */
  GPtrArray *namesakes = ka_tree_namesakes (tree, person (tree, "I1"));
  g_assert_cmpuint (namesakes->len, ==, 1);
  g_assert_true (g_ptr_array_index (namesakes, 0) == person (tree, "I5"));
  g_ptr_array_unref (namesakes);
  namesakes = ka_tree_namesakes (tree, person (tree, "I2"));
  g_assert_cmpuint (namesakes->len, ==, 0);
  g_ptr_array_unref (namesakes);
  ka_tree_free (tree);
}

static void
test_damaged_file_is_opened_with_warnings (void)
{
  KaTree *tree = parse_ok (
    "0 HEAD\n"
    "0 @I1@ INDI\n1 NAME Ada /Moss/\n1 FAMS @F9@\n"
    "this line is not GEDCOM\n"
    "0 @I1@ INDI\n1 NAME Impostor /Moss/\n"
    "0 @I2@ INDI\n1 NAME Kit /Moss/\n"
    "0 INDI\n1 NAME Nobody\n"
    "0 @F1@ FAM\n1 WIFE @I1@\n1 CHIL @I2@\n1 CHIL @I7@\n1 CHIL @I1@\n1 HUSB I2\n"
    "0 TRLR\n");

  /* Missing family, stray line, reused ID, record without ID, missing
   * child, partner listed as her own child, pointer without @s. */
  g_assert_cmpuint (tree->n_warnings, ==, 7);
  g_assert_cmpuint (tree->warnings->len, ==, 7);
  g_assert_cmpuint (tree->people->len, ==, 2);
  g_assert_cmpstr (person (tree, "I1")->name, ==, "Ada Moss");
  assert_relatives (tree, "I1", "I2=Child");
  ka_tree_free (tree);
}

static void
test_many_warnings_are_counted_not_stored (void)
{
  GString *text = g_string_new ("0 HEAD\n0 @I1@ INDI\n1 NAME Ada /Moss/\n");
  for (int i = 0; i < 500; i++)
    g_string_append_printf (text, "1 FAMS @MISSING%d@\n", i);
  KaTree *tree = parse_ok (text->str);
  g_assert_cmpuint (tree->n_warnings, ==, 500);
  g_assert_cmpuint (tree->warnings->len, <, 50);
  ka_tree_free (tree);
  g_string_free (text, TRUE);
}

static void
assert_rejected (const char *data, gssize length, const char *message_part)
{
  GError *error = NULL;
  KaTree *tree = ka_tree_parse (data, length, &error);
  g_assert_null (tree);
  g_assert_error (error, G_IO_ERROR, G_IO_ERROR_INVALID_DATA);
  g_assert_nonnull (strstr (error->message, message_part));
  g_error_free (error);
}

static void
test_files_that_are_not_trees (void)
{
  assert_rejected ("", -1, "does not look like");
  assert_rejected ("Dear Ada,\nthank you for the letter.\n", -1, "does not look like");
  assert_rejected ("0 HEAD\n1 SOUR Test\n0 TRLR\n", -1, "does not contain any people");
  assert_rejected ("\x89PNG\r\n\x1a\n\0\0\0\rIHDR", 16, "not a text file");

  GError *error = NULL;
  g_assert_null (ka_tree_load_file (FIXTURE_DIR "/no-such-file.ged", &error));
  g_assert_error (error, G_FILE_ERROR, G_FILE_ERROR_NOENT);
  g_error_free (error);
}

/* ---- the remembered session -------------------------------------------- */

static const char *
remembered_in (const char *id, const char *name, const char *birth, const char *gedcom)
{
  static char found[32];
  KaSession session = { "/tmp/tree.ged", (char *) id, (char *) name, (char *) birth };
  KaTree *tree = parse_ok (gedcom);
  KaPerson *match = ka_session_find_person (&session, tree);

  g_strlcpy (found, match != NULL ? match->id : "nobody", sizeof found);
  ka_tree_free (tree);
  return found;
}

#define PERSON(id, name, birth) "0 @" id "@ INDI\n1 NAME " name "\n1 BIRT\n2 DATE " birth "\n"
#define UNDATED(id, name) "0 @" id "@ INDI\n1 NAME " name "\n"

static void
test_session_finds_the_same_person (void)
{
  const char *adas = "0 HEAD\n" PERSON ("I1", "Ada /Moss/", "1850") PERSON ("I5", "Ada /Moss/", "1904");

  /* Unchanged file: each Ada is found by her own record. */
  g_assert_cmpstr (remembered_in ("I1", "Ada Moss", "1850", adas), ==, "I1");
  g_assert_cmpstr (remembered_in ("I5", "Ada Moss", "1904", adas), ==, "I5");
  g_assert_cmpstr (remembered_in (NULL, NULL, NULL, adas), ==, "nobody");

  /* IDs swapped or renumbered: the name and birth date find her. */
  g_assert_cmpstr (remembered_in ("I5", "Ada Moss", "1850", adas), ==, "I1");
  g_assert_cmpstr (remembered_in ("I1", "Ada Moss", "1904", adas), ==, "I5");
  g_assert_cmpstr (remembered_in ("@P77@", "ADA MOSS", "1904", adas), ==, "I5");

  /* The record was edited but is still hers. */
  g_assert_cmpstr (remembered_in ("I5", "Ada Moss", "ABT 1904", adas), ==, "I5");
  g_assert_cmpstr (remembered_in ("I5", "Ada Mosse", "1904", adas), ==, "I5");
  g_assert_cmpstr (remembered_in ("I5", "Ada Moss", NULL, adas), ==, "I5");

  /* Her ID now belongs to a namesake born in another year, or to someone
   * unrelated, and she is nowhere else: better nobody than the wrong Ada. */
  g_assert_cmpstr (remembered_in ("I5", "Ada Moss", "1931", adas), ==, "nobody");
  g_assert_cmpstr (remembered_in ("I5", "Kit Moss", "1931", adas), ==, "nobody");
  g_assert_cmpstr (remembered_in ("I9", "Ada Moss", "1931", adas), ==, "nobody");

  /* Two records that cannot be told apart, and an ID that matches neither. */
  const char *twins = "0 HEAD\n" UNDATED ("I1", "Ada /Moss/") UNDATED ("I5", "Ada /Moss/")
                      PERSON ("I7", "Kit /Moss/", "1900");
  g_assert_cmpstr (remembered_in ("I5", "Ada Moss", NULL, twins), ==, "I5");
  g_assert_cmpstr (remembered_in ("I1", "Ada Moss", NULL, twins), ==, "I1");
  g_assert_cmpstr (remembered_in ("I7", "Ada Moss", NULL, twins), ==, "nobody");
  g_assert_cmpstr (remembered_in ("I9", "Ada Moss", NULL, twins), ==, "nobody");

  /* People with no recorded name are told apart the same way. */
  const char *unnamed = "0 HEAD\n0 @I1@ INDI\n1 SEX F\n0 @I2@ INDI\n1 BIRT\n2 DATE 1904\n";
  g_assert_cmpstr (remembered_in ("I2", NULL, "1904", unnamed), ==, "I2");
  g_assert_cmpstr (remembered_in ("I1", NULL, "1904", unnamed), ==, "I2");
}

static void
test_session_is_saved_and_loaded (void)
{
  char *file = ka_session_file ();
  g_assert_true (g_str_has_prefix (file, g_get_tmp_dir ()));
  g_remove (file);
  g_assert_null (ka_session_load ());

  KaTree *tree = ka_tree_load_file (FIXTURE, NULL);
  ka_session_save (FIXTURE, person (tree, "I5"));
  KaSession *session = ka_session_load ();
  g_assert_cmpstr (session->path, ==, FIXTURE);
  g_assert_cmpstr (session->person_id, ==, "I5");
  g_assert_cmpstr (session->person_name, ==, "Ada Moss");
  g_assert_cmpstr (session->person_birth, ==, "1904");
  g_assert_true (ka_session_is_for (session, FIXTURE));
  g_assert_true (ka_session_is_for (session, FIXTURE_DIR "/../fixtures/./family.ged"));
  g_assert_false (ka_session_is_for (session, FIXTURE_DIR "/other.ged"));
  g_assert_false (ka_session_is_for (NULL, FIXTURE));
  g_assert_true (ka_session_find_person (session, tree) == person (tree, "I5"));
  ka_session_free (session);

  /* A tree with nobody selected, in a folder whose name is not plain ASCII. */
  ka_session_save ("/tmp/arbre g\xC3\xA9n\xC3\xA9" "alogique/famille.ged", NULL);
  session = ka_session_load ();
  g_assert_cmpstr (session->path, ==, "/tmp/arbre g\xC3\xA9n\xC3\xA9" "alogique/famille.ged");
  g_assert_null (session->person_id);
  g_assert_null (ka_session_find_person (session, tree));
  ka_session_free (session);

  /* A damaged session file is the same as none. */
  g_file_set_contents (file, "not a key file\n\xff\xfe", -1, NULL);
  g_assert_null (ka_session_load ());

  g_remove (file);
  ka_tree_free (tree);
  g_free (file);
}

/* ---- line-ups ---------------------------------------------------------- */

/* Tom and an uncertain Mary have a child, Jo. Another Mary, with a father of
 * her own, is in the file but not in that family. */
#define MARYS \
  "0 HEAD\n" \
  PERSON ("I1", "Tom /Hale/", "1900") \
  PERSON ("I2", "Mary /Pike/", "1902") \
  PERSON ("I3", "Jo /Hale/", "1925") \
  "0 @I4@ INDI\n1 NAME Mary /Pike/\n1 BIRT\n2 DATE 1899\n1 FAMC @F2@\n" \
  "0 @I5@ INDI\n1 NAME Abel /Pike/\n1 SEX M\n" \
  "0 @F1@ FAM\n1 HUSB @I1@\n1 WIFE @I2@\n1 CHIL @I3@\n" \
  "0 @F2@ FAM\n1 HUSB @I5@\n1 CHIL @I4@\n" \
  "0 TRLR\n"

/* A tree in a file of its own, so that it has line-ups of its own. */
static char *
write_tree (const char *text)
{
  char *path = NULL;
  int fd = g_file_open_tmp ("kinship-atlas-XXXXXX.ged", &path, NULL);
  g_assert_cmpint (fd, >=, 0);
  g_close (fd, NULL);
  g_assert_true (g_file_set_contents (path, text, -1, NULL));
  return path;
}

static void
forget_lineups (const char *path)
{
  char *file = ka_lineups_file (path);
  g_remove (file);
  g_free (file);
}

/* "I2?" while undecided, "I2=I4" once I4 was chosen for I2's place; then the
 * candidates, with "-" for one that is no longer in the tree. */
static char *
lineups_text (KaLineups *lineups, KaTree *tree)
{
  GString *text = g_string_new (NULL);
  for (guint i = 0; i < tree->people->len; i++)
    {
      KaLineup *lineup = ka_lineups_for_place (lineups, g_ptr_array_index (tree->people, i));
      if (lineup == NULL)
        continue;
      KaPerson *chosen = ka_lineup_get_chosen (lineup);
      g_string_append_printf (text, "%s%s%s%s [", text->len > 0 ? "; " : "",
                              lineup->place->person->id, chosen != NULL ? "=" : "?",
                              chosen != NULL ? chosen->id : "");
      for (guint j = 0; j < lineup->candidates->len; j++)
        {
          KaLineupRecord *record = g_ptr_array_index (lineup->candidates, j);
          g_string_append_printf (text, "%s%s", j > 0 ? " " : "",
                                  record->person != NULL ? record->person->id : "-");
        }
      g_string_append_c (text, ']');
    }
  return g_string_free (text, FALSE);
}

static void
assert_lineups (KaLineups *lineups, KaTree *tree, const char *expected)
{
  char *actual = lineups_text (lineups, tree);
  g_assert_cmpstr (actual, ==, expected);
  g_free (actual);
}

static void
ok (gboolean saved, GError *error)
{
  g_assert_no_error (error);
  g_assert_true (saved);
}

static void
test_chosen_record_takes_the_place (void)
{
  char *path = write_tree (MARYS);
  KaTree *tree = ka_tree_load_file (path, NULL);
  KaLineups *lineups = ka_lineups_open (tree, path);
  GError *error = NULL;

  assert_lineups (lineups, tree, "");
  assert_relatives (tree, "I3", "I1=Father I2=Mother");

  /* Marking Mary lines her up with her namesake and makes her a placeholder,
   * still in her place. */
  ok (ka_lineups_mark (lineups, person (tree, "I2"), &error), error);
  assert_lineups (lineups, tree, "I2? [I2 I4]");
  g_assert_cmpint (person (tree, "I2")->standing, ==, KA_STANDING_UNCERTAIN);
  g_assert_cmpint (person (tree, "I4")->standing, ==, KA_STANDING_SETTLED);
  assert_relatives (tree, "I3", "I1=Father I2=Mother");
  char *caption = ka_person_caption (person (tree, "I2"));
  g_assert_cmpstr (caption, ==, "b. 1902 \u00b7 uncertain");
  g_free (caption);

  /* The other Mary is chosen: she is Jo's mother and Tom's wife now, keeps
   * her own father, and the first Mary is out of the tree. */
  KaLineup *lineup = ka_lineups_for_place (lineups, person (tree, "I2"));
  ok (ka_lineups_choose (lineups, lineup, 1, &error), error);
  assert_lineups (lineups, tree, "I2=I4 [I2 I4]");
  g_assert_true (ka_lineup_get_occupant (lineup) == person (tree, "I4"));
  g_assert_cmpint (person (tree, "I2")->standing, ==, KA_STANDING_RULED_OUT);
  g_assert_cmpint (person (tree, "I4")->standing, ==, KA_STANDING_SETTLED);
  assert_relatives (tree, "I3", "I4=Mother I1=Father I5=Grandfather");
  assert_relatives (tree, "I4", "I5=Father I1=Husband I3=Child");
  assert_relatives (tree, "I1", "I4=Wife I3=Child I5=Father-in-law");
  assert_relatives (tree, "I2", "");
  caption = ka_person_caption (person (tree, "I2"));
  g_assert_cmpstr (caption, ==, "b. 1902 \u00b7 ruled out");
  g_free (caption);

  /* Both are found from either record. */
  GPtrArray *involving = ka_lineups_involving (lineups, person (tree, "I4"));
  g_assert_cmpuint (involving->len, ==, 1);
  g_assert_true (g_ptr_array_index (involving, 0) == lineup);
  g_ptr_array_unref (involving);
  involving = ka_lineups_involving (lineups, person (tree, "I1"));
  g_assert_cmpuint (involving->len, ==, 0);
  g_ptr_array_unref (involving);

  /* Choosing the record that was there all along rules the other out
   * without moving anybody. */
  ok (ka_lineups_choose (lineups, lineup, 0, &error), error);
  assert_lineups (lineups, tree, "I2=I2 [I2 I4]");
  g_assert_cmpint (person (tree, "I2")->standing, ==, KA_STANDING_SETTLED);
  assert_relatives (tree, "I3", "I1=Father I2=Mother");
  assert_relatives (tree, "I4", "I5=Father");

  /* Undecided again, then the mark removed: the tree is as the file has it. */
  ok (ka_lineups_choose (lineups, lineup, 1, &error), error);
  ok (ka_lineups_choose (lineups, lineup, -1, &error), error);
  assert_lineups (lineups, tree, "I2? [I2 I4]");
  assert_relatives (tree, "I3", "I1=Father I2=Mother");
  ok (ka_lineups_choose (lineups, lineup, 1, &error), error);
  ok (ka_lineups_discard (lineups, lineup, &error), error);
  assert_lineups (lineups, tree, "");
  g_assert_cmpint (person (tree, "I2")->standing, ==, KA_STANDING_SETTLED);
  assert_relatives (tree, "I3", "I1=Father I2=Mother");
  assert_relatives (tree, "I4", "I5=Father");

  ka_lineups_free (lineups);
  ka_tree_free (tree);
  forget_lineups (path);
  g_remove (path);
  g_free (path);
}

static void
test_lineup_candidates (void)
{
  char *path = write_tree (MARYS);
  KaTree *tree = ka_tree_load_file (path, NULL);
  KaLineups *lineups = ka_lineups_open (tree, path);
  GError *error = NULL;

  /* Someone with no namesake is lined up alone, and others are added. */
  ok (ka_lineups_mark (lineups, person (tree, "I1"), &error), error);
  KaLineup *lineup = ka_lineups_for_place (lineups, person (tree, "I1"));
  assert_lineups (lineups, tree, "I1? [I1]");
  ok (ka_lineups_add_candidate (lineups, lineup, person (tree, "I5"), &error), error);
  ok (ka_lineups_add_candidate (lineups, lineup, person (tree, "I3"), &error), error);
  ok (ka_lineups_add_candidate (lineups, lineup, person (tree, "I5"), &error), error);
  assert_lineups (lineups, tree, "I1? [I1 I5 I3]");
  g_assert_true (ka_lineup_has_candidate (lineup, person (tree, "I3")));
  g_assert_false (ka_lineup_has_candidate (lineup, person (tree, "I4")));

  /* Marking twice changes nothing. */
  ok (ka_lineups_mark (lineups, person (tree, "I1"), &error), error);
  assert_lineups (lineups, tree, "I1? [I1 I5 I3]");

  /* Taking a record out keeps the choice on the record that was chosen. */
  ok (ka_lineups_choose (lineups, lineup, 1, &error), error);
  assert_lineups (lineups, tree, "I1=I5 [I1 I5 I3]");
  ok (ka_lineups_remove_candidate (lineups, lineup, 0, &error), error);
  assert_lineups (lineups, tree, "I1=I5 [I5 I3]");
  assert_relatives (tree, "I5", "I2=Wife I4=Child I3=Child");
  assert_relatives (tree, "I1", "");

  /* Taking the chosen record out leaves the person undecided. */
  ok (ka_lineups_remove_candidate (lineups, lineup, 0, &error), error);
  assert_lineups (lineups, tree, "I1? [I3]");
  g_assert_cmpint (person (tree, "I1")->standing, ==, KA_STANDING_UNCERTAIN);
  assert_relatives (tree, "I3", "I1=Father I2=Mother");

  ka_lineups_free (lineups);
  ka_tree_free (tree);
  forget_lineups (path);
  g_remove (path);
  g_free (path);
}

static void
assert_obstacle (KaLineup *lineup, guint index, const char *expected)
{
  char *actual = ka_lineup_get_obstacle (lineup, index);
  g_assert_cmpstr (actual, ==, expected);
  g_free (actual);
}

static void
test_ancestors_and_descendants_cannot_be_chosen (void)
{
  forget_lineups (FIXTURE);
  KaTree *tree = ka_tree_load_file (FIXTURE, NULL);
  KaLineups *lineups = ka_lineups_open (tree, FIXTURE);
  GError *error = NULL;

  /* The younger Ada is the elder's grandchild. She is lined up, as a
   * namesake, but cannot be her own grandmother: choosing her does nothing. */
  ok (ka_lineups_mark (lineups, person (tree, "I1"), &error), error);
  KaLineup *elder = ka_lineups_for_place (lineups, person (tree, "I1"));
  assert_lineups (lineups, tree, "I1? [I1 I5]");
  assert_obstacle (elder, 0, NULL);
  assert_obstacle (elder, 1, "Grandchild");
  ok (ka_lineups_choose (lineups, elder, 1, &error), error);
  assert_lineups (lineups, tree, "I1? [I1 I5]");
  g_assert_cmpint (person (tree, "I1")->standing, ==, KA_STANDING_UNCERTAIN);
  assert_relatives (tree, "I3", "I2=Father I1=Mother I4=Wife I5=Child");

  /* Her son cannot be her either, nor can she be someone she descends from;
   * her husband and her son's wife are no relation by descent. */
  ok (ka_lineups_add_candidate (lineups, elder, person (tree, "I3"), &error), error);
  ok (ka_lineups_add_candidate (lineups, elder, person (tree, "I2"), &error), error);
  ok (ka_lineups_add_candidate (lineups, elder, person (tree, "I4"), &error), error);
  assert_obstacle (elder, 2, "Son");
  assert_obstacle (elder, 3, NULL);
  assert_obstacle (elder, 4, NULL);
  ok (ka_lineups_mark (lineups, person (tree, "I5"), &error), error);
  KaLineup *younger = ka_lineups_for_place (lineups, person (tree, "I5"));
  assert_lineups (lineups, tree, "I1? [I1 I5 I3 I2 I4]; I5? [I5 I1]");
  assert_obstacle (younger, 1, "Grandmother");
  ok (ka_lineups_add_candidate (lineups, younger, person (tree, "I4"), &error), error);
  assert_obstacle (younger, 2, "Mother");

  /* The record already in the place can always be confirmed, and the one
   * that cannot be her is still in the line-up afterwards. */
  ok (ka_lineups_choose (lineups, elder, 0, &error), error);
  assert_lineups (lineups, tree, "I1=I1 [I1 I5 I3 I2 I4]; I5? [I5 I1 I4]");
  assert_obstacle (elder, 1, "Grandchild");

  ok (ka_lineups_discard (lineups, elder, &error), error);
  ok (ka_lineups_discard (lineups, younger, &error), error);
  ka_lineups_free (lineups);
  ka_tree_free (tree);
}

static void
test_choices_are_checked_against_each_other (void)
{
  char *path = write_tree (MARYS);
  char *file = ka_lineups_file (path);
  KaTree *tree = ka_tree_load_file (path, NULL);
  KaLineups *lineups = ka_lineups_open (tree, path);
  GError *error = NULL;

  /* Jo could be the father of the second Mary, and the second Mary could be
   * Jo's mother, but not both. Whichever is chosen first stands. */
  ok (ka_lineups_mark (lineups, person (tree, "I5"), &error), error);
  ok (ka_lineups_mark (lineups, person (tree, "I2"), &error), error);
  KaLineup *abel = ka_lineups_for_place (lineups, person (tree, "I5"));
  KaLineup *mary = ka_lineups_for_place (lineups, person (tree, "I2"));
  ok (ka_lineups_add_candidate (lineups, abel, person (tree, "I3"), &error), error);
  assert_lineups (lineups, tree, "I2? [I2 I4]; I5? [I5 I3]");
  assert_obstacle (abel, 1, NULL);
  assert_obstacle (mary, 1, NULL);

  ok (ka_lineups_choose (lineups, abel, 1, &error), error);
  assert_obstacle (mary, 1, "Grandchild");
  ok (ka_lineups_choose (lineups, mary, 1, &error), error);
  assert_lineups (lineups, tree, "I2? [I2 I4]; I5=I3 [I5 I3]");

  ok (ka_lineups_choose (lineups, abel, -1, &error), error);
  ok (ka_lineups_choose (lineups, mary, 1, &error), error);
  assert_obstacle (abel, 1, "Grandchild");
  ok (ka_lineups_choose (lineups, abel, 1, &error), error);
  assert_lineups (lineups, tree, "I2=I4 [I2 I4]; I5? [I5 I3]");
  ka_lineups_free (lineups);
  ka_tree_free (tree);

  /* A file that has both choices anyway, or the younger Ada in the elder's
   * place, is read with the impossible one undecided, and put right. */
  const char *both =
    "[lineup-1]\nperson-id=I5\nperson-name=Abel Pike\n"
    "candidate-ids=I5;I3;\ncandidate-names=Abel Pike;Jo Hale;\ncandidate-born=;1925;\n"
    "chosen=2\n"
    "[lineup-2]\nperson-id=I2\nperson-name=Mary Pike\nperson-born=1902\n"
    "candidate-ids=I2;I4;\ncandidate-names=Mary Pike;Mary Pike;\ncandidate-born=1902;1899;\n"
    "chosen=2\n";
  g_assert_true (g_file_set_contents (file, both, -1, NULL));
  tree = ka_tree_load_file (path, NULL);
  lineups = ka_lineups_open (tree, path);
  assert_lineups (lineups, tree, "I2? [I2 I4]; I5=I3 [I5 I3]");
  g_assert_cmpint (person (tree, "I2")->standing, ==, KA_STANDING_UNCERTAIN);
  assert_relatives (tree, "I4", "I3=Father I1=Grandfather I2=Grandmother");
  ka_lineups_free (lineups);
  ka_tree_free (tree);

  char *saved = NULL;
  g_assert_true (g_file_get_contents (file, &saved, NULL, NULL));
  g_assert_nonnull (strstr (saved, "[lineup-2]\nperson-id=I2\n"));
  g_assert_nonnull (strstr (saved, "candidate-born=1902;1899;\nchosen=0\n"));
  g_free (saved);

  forget_lineups (path);
  g_remove (path);
  g_free (file);
  g_free (path);
}

static void
assert_lineup_relatives (KaLineups *lineups, KaLineup *lineup, guint index, const char *expected)
{
  GPtrArray *relatives = ka_lineups_relatives (lineups, lineup, index);
  GString *text = g_string_new (NULL);

  g_assert_nonnull (relatives);
  for (guint i = 0; i < relatives->len; i++)
    {
      KaRelative *relative = g_ptr_array_index (relatives, i);
      g_string_append_printf (text, "%s%s=%s", i > 0 ? " " : "", relative->person->id,
                              relative->label);
    }
  g_assert_cmpstr (text->str, ==, expected);
  g_string_free (text, TRUE);
  g_ptr_array_unref (relatives);
}

static void
test_relatives_of_a_candidate_whatever_was_chosen (void)
{
  char *path = write_tree (MARYS);
  char *file = ka_lineups_file (path);
  KaTree *tree = ka_tree_load_file (path, NULL);
  KaLineups *lineups = ka_lineups_open (tree, path);
  GError *error = NULL;
  char *before = NULL, *after = NULL;

  ok (ka_lineups_mark (lineups, person (tree, "I2"), &error), error);
  KaLineup *lineup = ka_lineups_for_place (lineups, person (tree, "I2"));
  assert_lineup_relatives (lineups, lineup, 0, "I1=Husband I3=Child");
  assert_lineup_relatives (lineups, lineup, 1, "I5=Father");

  /* With the second Mary chosen, each record's own relatives are the same
   * to look at: the first Mary's are the ones she had, the second's do not
   * include the ones she gained. */
  ok (ka_lineups_choose (lineups, lineup, 1, &error), error);
  g_assert_true (g_file_get_contents (file, &before, NULL, NULL));
  assert_relatives (tree, "I2", "");
  assert_relatives (tree, "I4", "I5=Father I1=Husband I3=Child");
  assert_lineup_relatives (lineups, lineup, 0, "I1=Husband I3=Child");
  assert_lineup_relatives (lineups, lineup, 1, "I5=Father");

  /* Looking changed nothing: not the choice, the tree, or the saved file. */
  assert_lineups (lineups, tree, "I2=I4 [I2 I4]");
  g_assert_cmpint (person (tree, "I2")->standing, ==, KA_STANDING_RULED_OUT);
  g_assert_cmpint (person (tree, "I4")->standing, ==, KA_STANDING_SETTLED);
  g_assert_cmpint (person (tree, "I4")->sex, ==, KA_SEX_FEMALE);
  assert_relatives (tree, "I2", "");
  assert_relatives (tree, "I4", "I5=Father I1=Husband I3=Child");
  assert_relatives (tree, "I3", "I4=Mother I1=Father I5=Grandfather");
  g_assert_true (g_file_get_contents (file, &after, NULL, NULL));
  g_assert_cmpstr (after, ==, before);
  g_free (before);
  g_free (after);

  /* Confirming the first Mary instead moves nobody, so what the tree has
   * is each record's own. */
  ok (ka_lineups_choose (lineups, lineup, 0, &error), error);
  assert_lineup_relatives (lineups, lineup, 0, "I1=Husband I3=Child");
  assert_lineup_relatives (lineups, lineup, 1, "I5=Father");
  ka_lineups_free (lineups);
  ka_tree_free (tree);

  /* A record that is no longer in the file has no relatives to show. */
  const char *without_candidate =
    "0 HEAD\n"
    PERSON ("I1", "Tom /Hale/", "1900")
    PERSON ("I2", "Mary /Pike/", "1902")
    "0 @F1@ FAM\n1 HUSB @I1@\n1 WIFE @I2@\n"
    "0 TRLR\n";
  g_assert_true (g_file_set_contents (path, without_candidate, -1, NULL));
  tree = ka_tree_load_file (path, NULL);
  lineups = ka_lineups_open (tree, path);
  lineup = ka_lineups_for_place (lineups, person (tree, "I2"));
  assert_lineups (lineups, tree, "I2=I2 [I2 -]");
  g_assert_null (ka_lineups_relatives (lineups, lineup, 1));
  assert_lineup_relatives (lineups, lineup, 0, "I1=Husband");
  ka_lineups_free (lineups);
  ka_tree_free (tree);

  forget_lineups (path);
  g_remove (path);
  g_free (file);
  g_free (path);
}

static void
test_role_tells_the_sex_of_whoever_stands_there (void)
{
  char *path = write_tree (MARYS);
  KaTree *tree = ka_tree_load_file (path, NULL);
  KaLineups *lineups = ka_lineups_open (tree, path);
  GError *error = NULL;

  /* Nothing in the file says what sex the second Mary is. In the place of a
   * WIFE she is a mother; back in her own place she is not. */
  g_assert_cmpint (person (tree, "I4")->sex, ==, KA_SEX_UNKNOWN);
  ok (ka_lineups_mark (lineups, person (tree, "I2"), &error), error);
  KaLineup *lineup = ka_lineups_for_place (lineups, person (tree, "I2"));
  ok (ka_lineups_choose (lineups, lineup, 1, &error), error);
  g_assert_cmpint (person (tree, "I4")->sex, ==, KA_SEX_FEMALE);
  ok (ka_lineups_choose (lineups, lineup, -1, &error), error);
  g_assert_cmpint (person (tree, "I4")->sex, ==, KA_SEX_UNKNOWN);

  ka_lineups_free (lineups);
  ka_tree_free (tree);
  forget_lineups (path);
  g_remove (path);
  g_free (path);
}

static void
test_lineups_are_saved_with_the_tree (void)
{
  char *path = write_tree (MARYS);
  char *file = ka_lineups_file (path);
  KaTree *tree = ka_tree_load_file (path, NULL);
  KaLineups *lineups = ka_lineups_open (tree, path);
  GError *error = NULL;

  g_assert_true (g_str_has_prefix (file, g_get_tmp_dir ()));
  g_assert_false (g_file_test (file, G_FILE_TEST_EXISTS));

  ok (ka_lineups_mark (lineups, person (tree, "I2"), &error), error);
  ok (ka_lineups_choose (lineups, ka_lineups_for_place (lineups, person (tree, "I2")), 1,
                         &error), error);
  ok (ka_lineups_mark (lineups, person (tree, "I5"), &error), error);
  g_assert_true (g_file_test (file, G_FILE_TEST_EXISTS));
  ka_lineups_free (lineups);
  ka_tree_free (tree);

  /* Opened again, the choice is in force before anything else happens. */
  tree = ka_tree_load_file (path, NULL);
  assert_relatives (tree, "I3", "I1=Father I2=Mother");
  lineups = ka_lineups_open (tree, path);
  assert_lineups (lineups, tree, "I2=I4 [I2 I4]; I5? [I5]");
  g_assert_cmpuint (ka_lineups_get_unmatched (lineups), ==, 0);
  assert_relatives (tree, "I3", "I4=Mother I1=Father I5=Grandfather");
  g_assert_cmpint (person (tree, "I2")->standing, ==, KA_STANDING_RULED_OUT);
  g_assert_cmpint (person (tree, "I5")->standing, ==, KA_STANDING_UNCERTAIN);
  ka_lineups_free (lineups);
  ka_tree_free (tree);

  /* Another tree has none of them, even one with the same file name. */
  char *folder = g_dir_make_tmp ("kinship-atlas-other-XXXXXX", NULL);
  char *base = g_path_get_basename (path);
  char *other = g_build_filename (folder, base, NULL);
  g_assert_true (g_file_set_contents (other, MARYS, -1, NULL));
  tree = ka_tree_load_file (other, NULL);
  lineups = ka_lineups_open (tree, other);
  assert_lineups (lineups, tree, "");
  ka_lineups_free (lineups);
  ka_tree_free (tree);
  g_remove (other);
  g_rmdir (folder);
  g_free (other);
  g_free (base);
  g_free (folder);

  /* The file goes when the last line-up does. */
  tree = ka_tree_load_file (path, NULL);
  lineups = ka_lineups_open (tree, path);
  ok (ka_lineups_discard (lineups, ka_lineups_for_place (lineups, person (tree, "I2")),
                          &error), error);
  g_assert_true (g_file_test (file, G_FILE_TEST_EXISTS));
  ok (ka_lineups_discard (lineups, ka_lineups_for_place (lineups, person (tree, "I5")),
                          &error), error);
  g_assert_false (g_file_test (file, G_FILE_TEST_EXISTS));
  ka_lineups_free (lineups);
  ka_tree_free (tree);

  /* A damaged file is the same as none. */
  g_assert_true (g_file_set_contents (file, "not a key file\n\xff\xfe", -1, NULL));
  tree = ka_tree_load_file (path, NULL);
  lineups = ka_lineups_open (tree, path);
  assert_lineups (lineups, tree, "");
  ka_lineups_free (lineups);
  ka_tree_free (tree);

  g_remove (file);
  g_remove (path);
  g_free (file);
  g_free (path);
}

static void
test_lineups_survive_a_changed_file (void)
{
  char *path = write_tree (MARYS);
  KaTree *tree = ka_tree_load_file (path, NULL);
  KaLineups *lineups = ka_lineups_open (tree, path);
  GError *error = NULL;

  ok (ka_lineups_mark (lineups, person (tree, "I2"), &error), error);
  ok (ka_lineups_choose (lineups, ka_lineups_for_place (lineups, person (tree, "I2")), 1,
                         &error), error);
  ka_lineups_free (lineups);
  ka_tree_free (tree);

  /* The file is renumbered, the two Marys swapping IDs: each is still
   * recognised by her name and birth date. */
  const char *renumbered =
    "0 HEAD\n"
    PERSON ("P1", "Tom /Hale/", "1900")
    PERSON ("I4", "Mary /Pike/", "1902")
    PERSON ("P3", "Jo /Hale/", "1925")
    "0 @I2@ INDI\n1 NAME Mary /Pike/\n1 BIRT\n2 DATE 1899\n1 FAMC @F2@\n"
    "0 @P5@ INDI\n1 NAME Abel /Pike/\n1 SEX M\n"
    "0 @F1@ FAM\n1 HUSB @P1@\n1 WIFE @I4@\n1 CHIL @P3@\n"
    "0 @F2@ FAM\n1 HUSB @P5@\n1 CHIL @I2@\n"
    "0 TRLR\n";
  g_assert_true (g_file_set_contents (path, renumbered, -1, NULL));
  tree = ka_tree_load_file (path, NULL);
  lineups = ka_lineups_open (tree, path);
  assert_lineups (lineups, tree, "I4=I2 [I4 I2]");
  assert_relatives (tree, "P3", "I2=Mother P1=Father P5=Grandfather");
  ka_lineups_free (lineups);
  ka_tree_free (tree);

  /* The chosen Mary is deleted from the file. The line-up remembers her, but
   * nobody stands in the uncertain place except the placeholder. */
  const char *without_candidate =
    "0 HEAD\n"
    PERSON ("I1", "Tom /Hale/", "1900")
    PERSON ("I2", "Mary /Pike/", "1902")
    PERSON ("I3", "Jo /Hale/", "1925")
    "0 @F1@ FAM\n1 HUSB @I1@\n1 WIFE @I2@\n1 CHIL @I3@\n"
    "0 TRLR\n";
  g_assert_true (g_file_set_contents (path, without_candidate, -1, NULL));
  tree = ka_tree_load_file (path, NULL);
  lineups = ka_lineups_open (tree, path);
  assert_lineups (lineups, tree, "I2? [I2 -]");
  KaLineup *lineup = ka_lineups_for_place (lineups, person (tree, "I2"));
  KaLineupRecord *gone = g_ptr_array_index (lineup->candidates, 1);
  g_assert_cmpstr (gone->name, ==, "Mary Pike");
  g_assert_cmpstr (gone->birth, ==, "1899");
  g_assert_cmpint (person (tree, "I2")->standing, ==, KA_STANDING_UNCERTAIN);
  assert_relatives (tree, "I3", "I1=Father I2=Mother");
  ka_lineups_free (lineups);
  ka_tree_free (tree);

  /* The uncertain Mary herself is deleted. The line-up cannot be shown, but
   * it is not thrown away: it is still there when she is back. */
  const char *without_place =
    "0 HEAD\n"
    PERSON ("I1", "Tom /Hale/", "1900")
    PERSON ("I3", "Jo /Hale/", "1925")
    "0 @I4@ INDI\n1 NAME Mary /Pike/\n1 BIRT\n2 DATE 1899\n"
    "0 @F1@ FAM\n1 HUSB @I1@\n1 CHIL @I3@\n"
    "0 TRLR\n";
  g_assert_true (g_file_set_contents (path, without_place, -1, NULL));
  tree = ka_tree_load_file (path, NULL);
  lineups = ka_lineups_open (tree, path);
  assert_lineups (lineups, tree, "");
  g_assert_cmpuint (ka_lineups_get_unmatched (lineups), ==, 1);
  g_assert_cmpint (person (tree, "I4")->standing, ==, KA_STANDING_SETTLED);
  /* Another change is saved without losing it. */
  ok (ka_lineups_mark (lineups, person (tree, "I1"), &error), error);
  ka_lineups_free (lineups);
  ka_tree_free (tree);

  g_assert_true (g_file_set_contents (path, MARYS, -1, NULL));
  tree = ka_tree_load_file (path, NULL);
  lineups = ka_lineups_open (tree, path);
  assert_lineups (lineups, tree, "I1? [I1]; I2=I4 [I2 I4]");
  g_assert_cmpuint (ka_lineups_get_unmatched (lineups), ==, 0);
  ka_lineups_free (lineups);
  ka_tree_free (tree);

  forget_lineups (path);
  g_remove (path);
  g_free (path);
}

static void
test_lineup_of_awkward_records (void)
{
  /* No name, no dates, and a name with the character that separates the
   * entries of a saved list. */
  const char *awkward =
    "0 HEAD\n"
    "0 @I1@ INDI\n1 SEX F\n"
    "0 @I2@ INDI\n1 NAME Ada; the elder /Moss/\n1 BIRT\n2 DATE ABT 1850\n"
    "0 @I3@ INDI\n1 NAME Kit /Moss/\n"
    "0 TRLR\n";
  char *path = write_tree (awkward);
  KaTree *tree = ka_tree_load_file (path, NULL);
  KaLineups *lineups = ka_lineups_open (tree, path);
  GError *error = NULL;

  ok (ka_lineups_mark (lineups, person (tree, "I1"), &error), error);
  KaLineup *lineup = ka_lineups_for_place (lineups, person (tree, "I1"));
  ok (ka_lineups_add_candidate (lineups, lineup, person (tree, "I2"), &error), error);
  ok (ka_lineups_add_candidate (lineups, lineup, person (tree, "I3"), &error), error);
  ok (ka_lineups_choose (lineups, lineup, 1, &error), error);
  char *caption = ka_person_caption (person (tree, "I1"));
  g_assert_cmpstr (caption, ==, "ruled out");
  g_free (caption);
  ka_lineups_free (lineups);
  ka_tree_free (tree);

  tree = ka_tree_load_file (path, NULL);
  lineups = ka_lineups_open (tree, path);
  assert_lineups (lineups, tree, "I1=I2 [I1 I2 I3]");
  lineup = ka_lineups_for_place (lineups, person (tree, "I1"));
  g_assert_null (lineup->place->name);
  g_assert_null (lineup->place->birth);
  KaLineupRecord *elder = g_ptr_array_index (lineup->candidates, 1);
  g_assert_cmpstr (elder->name, ==, "Ada; the elder Moss");
  g_assert_cmpstr (elder->birth, ==, "ABT 1850");
  ka_lineups_free (lineups);
  ka_tree_free (tree);

  forget_lineups (path);
  g_remove (path);
  g_free (path);
}

static void
test_many_namesakes_are_not_lined_up_unasked (void)
{
  GString *text = g_string_new ("0 HEAD\n");
  for (int i = 1; i <= 9; i++)
    g_string_append_printf (text, "0 @I%d@ INDI\n1 NAME John /Smith/\n1 BIRT\n2 DATE %d\n",
                            i, 1800 + i);
  char *path = write_tree (text->str);
  KaTree *tree = ka_tree_load_file (path, NULL);
  KaLineups *lineups = ka_lineups_open (tree, path);
  GError *error = NULL;

  ok (ka_lineups_mark (lineups, person (tree, "I4"), &error), error);
  assert_lineups (lineups, tree, "I4? [I4]");

  ka_lineups_free (lineups);
  ka_tree_free (tree);
  forget_lineups (path);
  g_remove (path);
  g_free (path);
  g_string_free (text, TRUE);
}

int
main (int argc, char **argv)
{
  /* Keep the remembered session of these tests away from the user's own. */
  char *state = g_dir_make_tmp ("kinship-atlas-test-XXXXXX", NULL);
  g_assert_nonnull (state);
  g_setenv ("XDG_STATE_HOME", state, TRUE);
  /* And their line-ups: those are kept with the user's data. */
  char *data = g_build_filename (state, "data", NULL);
  g_setenv ("XDG_DATA_HOME", data, TRUE);

  g_test_init (&argc, &argv, NULL);

  g_test_add_func ("/fixture/loads", test_fixture_loads);
  g_test_add_func ("/fixture/two-adas-are-separate-records", test_two_adas_are_separate_records);
  g_test_add_func ("/fixture/relatives", test_fixture_relatives);
  g_test_add_func ("/kinship/names", test_relationship_names);
  g_test_add_func ("/kinship/neutral-names", test_unrecorded_sex_gets_neutral_names);
  g_test_add_func ("/kinship/siblings-without-parents", test_siblings_without_recorded_parents);
  g_test_add_func ("/kinship/partner-and-cousin", test_partner_who_is_also_a_cousin);
  g_test_add_func ("/kinship/ancestry-loop", test_ancestry_loop_terminates);
  g_test_add_func ("/gedcom/tolerant-lines", test_tolerant_line_reading);
  g_test_add_func ("/gedcom/old-mac-latin1", test_old_mac_line_endings_and_latin1);
  g_test_add_func ("/gedcom/utf16", test_utf16_file);
  g_test_add_func ("/gedcom/dates", test_dates);
  g_test_add_func ("/gedcom/one-sided-links", test_links_recorded_on_one_side_only);
  g_test_add_func ("/gedcom/names", test_names);
  g_test_add_func ("/gedcom/damaged", test_damaged_file_is_opened_with_warnings);
  g_test_add_func ("/gedcom/many-warnings", test_many_warnings_are_counted_not_stored);
  g_test_add_func ("/gedcom/not-a-tree", test_files_that_are_not_trees);

  g_test_add_func ("/session/finds-the-same-person", test_session_finds_the_same_person);
  g_test_add_func ("/session/save-and-load", test_session_is_saved_and_loaded);

  g_test_add_func ("/lineup/chosen-record-takes-the-place", test_chosen_record_takes_the_place);
  g_test_add_func ("/lineup/candidates", test_lineup_candidates);
  g_test_add_func ("/lineup/ancestors-and-descendants",
                   test_ancestors_and_descendants_cannot_be_chosen);
  g_test_add_func ("/lineup/choices-checked-against-each-other",
                   test_choices_are_checked_against_each_other);
  g_test_add_func ("/lineup/relatives-of-a-candidate",
                   test_relatives_of_a_candidate_whatever_was_chosen);
  g_test_add_func ("/lineup/role-tells-sex", test_role_tells_the_sex_of_whoever_stands_there);
  g_test_add_func ("/lineup/saved-with-the-tree", test_lineups_are_saved_with_the_tree);
  g_test_add_func ("/lineup/changed-file", test_lineups_survive_a_changed_file);
  g_test_add_func ("/lineup/awkward-records", test_lineup_of_awkward_records);
  g_test_add_func ("/lineup/many-namesakes", test_many_namesakes_are_not_lined_up_unasked);

  int status = g_test_run ();
  char *folder = g_build_filename (state, "kinship-atlas", NULL);
  char *data_folder = g_build_filename (data, "kinship-atlas", NULL);
  char *lineups_folder = g_build_filename (data_folder, "lineups", NULL);
  g_rmdir (lineups_folder);
  g_rmdir (data_folder);
  g_rmdir (data);
  g_rmdir (folder);
  g_rmdir (state);
  g_free (lineups_folder);
  g_free (data_folder);
  g_free (data);
  g_free (folder);
  g_free (state);
  return status;
}
