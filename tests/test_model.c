#include <glib.h>
#include <gio/gio.h>
#include <glib/gstdio.h>
#include <string.h>

#include "kinship.h"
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

int
main (int argc, char **argv)
{
  /* Keep the remembered session of these tests away from the user's own. */
  char *state = g_dir_make_tmp ("kinship-atlas-test-XXXXXX", NULL);
  g_assert_nonnull (state);
  g_setenv ("XDG_STATE_HOME", state, TRUE);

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

  int status = g_test_run ();
  char *folder = g_build_filename (state, "kinship-atlas", NULL);
  g_rmdir (folder);
  g_rmdir (state);
  g_free (folder);
  g_free (state);
  return status;
}
