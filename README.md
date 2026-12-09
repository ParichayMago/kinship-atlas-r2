# Kinship Atlas

A visual family research notebook for following branches and weighing uncertain records.

fixtures/family.ged is a fictional GEDCOM tree with two Ada Mosses in different generations.

## The viewer

Kinship Atlas opens a GEDCOM family tree, lists the people in it, and shows the
relatives of whichever person you select.

```
make            # builds build/kinship-atlas (needs GTK 3 and a C compiler)
make run        # opens the example tree in fixtures/family.ged
build/kinship-atlas path/to/tree.ged
```

Start it without a file and use **Open…** (Ctrl+O) to choose one.

- **People** (left): everyone in the tree, by name. Each row is one record,
  with its birth year beside the name and its record ID at the end, so the two
  Ada Mosses appear as "Ada Moss b. 1850" (I1) and "Ada Moss b. 1904" (I5).
  Search by name, year or ID (Ctrl+F); Enter selects the first match and Down
  moves into the list. Searching for "uncertain" or "ruled out" finds the
  records marked that way (see below).
- **Chart** (middle): the selected person with their grandparents, parents,
  partners, children and grandchildren. When another record has the same name,
  the heading says so and links to it.
- **Relatives** (right): every relative, with the birth year beside the name
  and the relationship underneath. They are grouped as parents, siblings,
  partners, children, grandparents, grandchildren, earlier ancestors, later
  descendants, extended family (aunts, uncles, nieces, nephews, cousins) and
  family by marriage (step-parents, stepchildren and in-laws).

A name too long for its row is cut short; the year beside it never is. When the
death year is recorded too, both are shown ("1850–1912").

Every row in both lists also ends with the record ID, shown whole. If two people
with the same name and the same year land in one group of relatives (twins,
say), the ID is what tells them apart. Only an unusually long ID is shortened,
and then in the middle, so that both of its ends stay visible.

Click a relative in the panel, or a box in the chart, to open that person: their
own relatives replace the list, so you can go from a child to her mother and on
to the mother's parents one click at a time. From the keyboard, Tab to the
panel, pick a relative with the arrow keys and press Enter.

## Uncertain people

When you are not sure that a person in the tree is who the file says, select
them and press **Mark as Uncertain** (Alt+M), above the chart. Two things
happen:

- The person becomes a placeholder. They keep their place in the tree, with
  the same parents, partners and children, but are drawn with a dashed outline
  and labelled "uncertain" in the chart, the people list and the relatives
  panel.
- A line-up appears under their name: the records that might be this person,
  side by side as cards. Each card shows the record's name, its birth year
  (and death year when recorded), its record ID and how many sources it has
  (see [Sources](#sources)). The line-up starts with
  the record itself and any others with the same name, so marking the elder
  Ada Moss lines up "Ada Moss, b. 1850, Record I1" beside "Ada Moss, b. 1904,
  Record I5". (With more than six namesakes it starts with the record alone.)
  **Add a Record…** (Alt+A) lines up anyone else from the tree, found by name,
  year or ID; the ✕ in a card's corner takes it out.

Press **Choose** on a card (Alt+C moves between them) and that record takes
the placeholder's place, unless it cannot be the person (see below). It now
has the placeholder's parents, partners and children, in the chart and in
everyone's relatives, as well as any family of its own. The view follows it
there, and its card is marked "✓ Chosen".

The cards that were not chosen fold into one line under the chosen card,
naming them: "▸ Ruled out: Ada Moss b. 1904 (I5)". Click the line and the
cards are back beside the chosen one, dimmed and marked "✗ Ruled out", with
everything that was on them; click it again to fold them away. Opening and
folding is only a way of looking and changes nothing about the choice. The
cards stay open as you move between people, and fold again when you make a
new pick or start the viewer again. With more than four ruled out, the line
names the first three and counts the rest.

If the record that was the placeholder is ruled out, it leaves the tree, stays
in the people list labelled "ruled out", and still shows the line-up when
selected. Choosing the record that was there all along simply confirms it and
rules out the others.

**Relatives** on a card (Alt+R moves between them) shows that record's
relatives in a list that pops up over the card: the same groups and
relationships as the relatives panel, to read and put away again with Escape.
It does not open the record or change what is chosen, so a ruled-out card can
be checked against the chosen one from where you are. The list is the
record's own relatives whatever has been chosen: a record ruled out of its
own place still shows the relatives it had there, and the chosen record shows
its own without the ones it gained. A note in the list says so in those two
cases.

The line-up is also shown on the page of every record in it, so you can open
a candidate (click its name on the card), look at its chart, and choose from
there. A choice is never final:

- **Choose** on a ruled-out card (click the "Ruled out" line to see it)
  switches to that record.
- **Undo Choice** (Alt+U) goes back to undecided, placeholder and all.
- **Discard Line-up** (Alt+D) removes the uncertain mark and the line-up, and
  shows the tree as the file has it. Sources that were added to the line-up
  itself are kept (see [Sources](#sources)).

### Comparing two households

**Compare Households** (Alt+H), under the cards, sets two records of the
line-up side by side in a window of its own, to read and put away again with
Escape. Each record has a column, headed by its name, years and record ID, in
the order of the cards. Down the columns are:

- **Parents** and **Siblings**, eldest first, each as the relatives panel
  shows them: name, year and record ID, with the relationship underneath.
- **Life events**: the birth date, birthplace, death date and place of death,
  as far as the file records them.
- **Sources**: the sources each record has, earliest first (see below).

What the two records have in common shares a row, so that it can be read
straight across. What only one of them has is a row with a dash on the other
side. The last column says what to make of each row:

- "= Same record": one record is the parent or sibling of both.
- "= Each other": the two records are each other's sibling.
- "≈ Same name": two different records with one name, whose birth years do
  not disagree (the same year, or none recorded for one or both). They may be
  one person entered twice; the viewer does not say that they are. A namesake
  born in another year is someone else, and is not paired.
- "= Same", "≈ Same year" or "≠ Different" for a date or a place that both
  records have. "12 Jan 1850" and "about 1850" are the same year; places are
  the same whatever the capitals.
- "≠ Only I5": only that record has it.

The "≠" rows are the differences. They are tinted and their last column is in
bold, and the line above the columns counts them: "3 differences", or "7
differences · 2 close matches · 1 the same". A section in which neither
record has anything says "None for either".

The first line of the window says in a sentence what tells the two records
apart, the surest things first:

- that one is the other's relative: "each is the other's sister", "I4 is
  I1's mother";
- that their births disagree: "born 54 years apart (1850 and 1904)" when
  each date names a year ("c. 1850" for an approximate one), and "different
  birth dates" otherwise;
- where the households disagree: "different mothers", "different parents",
  "different siblings", or "some different siblings" when they have others in
  common;
- where the other life events disagree: "born in different places", "died 8
  years apart (1912 and 1920)", "died in different places";
- what one record has more of, "I1 has another sibling", and what only one
  has any of at all: "only I5 has parents on record", "only I1 has a birthplace and
  a death on record".

It is made from the "≠" rows, and from "= Each other", which is no
difference between the households but shows that the two are two people. A
close match is not in it, and neither are the sources, which are not
compared. It stays on one line; when there is
more than fits, it is cut short and pointing at it shows the rest. Two
records with no such row get "Nothing on record here tells them apart".

In the example tree, marking the elder Ada and pressing **Compare Households**
shows "What tells them apart: born 54 years apart (1850 and 1904); only I5
has parents on record" above "Ada Moss b. 1850 (I1)" beside "Ada Moss b. 1904
(I5)". The younger
Ada's father Robin Moss and mother Clara Lane are a row each with a dash on
the elder's side, "≠ Only I5"; neither has siblings; and their birth dates,
1850 and 1904, share a row marked "≠ Different".

The sources are listed, not compared. A source is attached to one record and
says nothing about the other, so each is a row to itself, in the column of the
record it is attached to, with the other column left blank: the year, the note
underneath, and "Attached to I1" at the end of the row. With the 1851 census
attached to the elder Ada and the 1911 census to the younger, the 1851 row is
under "Ada Moss b. 1850 (I1)" and the 1911 row under "Ada Moss b. 1904 (I5)".
Two sources never share a row, even when the same year and note have been
attached to both records, and a source is never counted as a difference.
Pointing at a row shows its note in full and the record it is attached to.

They are the sources the record's card counts. A source added to the line-up
itself (see [Sources](#sources)) is under neither record while the line-up is
undecided, and under the record chosen once there is one.

With more than two records lined up, the first two cards are compared to
begin with, and **Compare** and **with** above the columns pick any other
two; the first line follows them. Picking the record that is already on the other side swaps them. A
record that is no longer in the file cannot be compared, and the button waits
for two that are.

To check a parent or a sibling in the tree, click them in the comparison.
That person opens, with their own chart and relatives, and the comparison is
put away so that the tree can be seen. From the keyboard, move to the person
with the arrow keys (Left and Right move between the two records' columns)
and press Enter. Pointing at a person says who a click will open. Dates,
places and sources are not links. Go back to the person you came from and
press **Compare Households** again, and it opens on the two records it was
left on, until the line-up is discarded or the viewer is closed.

Like **Relatives** on a card, the comparison is of each record's own
household whatever has been chosen, and says so when a choice has changed
them in the tree. Reading it, and following a relative from it, changes
nothing in the line-up: sources are attached and removed from the cards, as
before.

### Records that cannot be the person

A record that the tree already has as an ancestor or a descendant of the
uncertain person cannot be that person: nobody is their own grandmother. Such
a record can still be lined up, and is when it shares the name, but its card
has no **Choose**. It stays in the line-up, dimmed, marked "✗ Cannot be this
person" with the reason underneath, and folds into the "Ruled out" line with
the others once a record is chosen. In the example tree the younger Ada is
the elder's grandchild, so in the elder's line-up her card reads "Already this
person's grandchild in the tree", and in the younger's line-up the elder's
reads "Already this person's grandmother in the tree". Neither can be swapped
in for the other; each can only be confirmed as herself.

This is checked against the tree as your other choices leave it, and again
whenever the tree is opened. A saved choice that has become impossible,
because the file changed, goes back to undecided, with the card saying why.

### Coming back to a choice

Marks, line-ups and choices are your notes about a tree, not part of it: the
GEDCOM file is never changed. They are saved the moment you make them, in a
small file per tree under `~/.local/share/kinship-atlas/lineups/` (or under
`$XDG_DATA_HOME`), and are in force again whenever that tree is opened, by
whatever route. They belong to the tree at that path: a copy of the file
somewhere else starts without them.

The records in a line-up are remembered the same way as the person you were
last looking at (see below), by record ID together with name and birth date,
so a choice survives the file being renumbered by another program. If a
candidate is no longer in the file, its card says so. If the uncertain person
themself cannot be found, the line-up is not shown, a notice says that it has
been kept, and it comes back if the person does.

## Sources

A source is something you have found about a person: a census return, a parish
register, a letter. Select the person and press **Sources** (Alt+S), above the
chart. The number on the button is how many sources that record has, and the
list it opens shows them, earliest first, each with its year, its note in
full and the record it is attached to.

To attach one, type the year it dates from ("1851") and a note saying what it
is and what it says, then press **Attach** or Enter. A source needs both, and
the year has to be a whole number; the list says so if either is missing. The
✕ beside a source removes it, and **Undo** puts it straight back if that was a
slip.

A source is attached to one record, never to a name. The 1851 census attached
to "Ada Moss b. 1850" (I1) is not among the sources of "Ada Moss b. 1904" (I5).

### Counting sources in a line-up

Every card in a line-up says how many sources its record has, beside its year
and record ID: "No sources", "1 source", "2 sources". With the 1851 census
attached to the elder Ada, her card reads "1 source" and the younger's "No
sources", which is what there is to go on when judging which Ada it supports.
The counts change the moment a source is attached or removed.

The count is a button (Alt+S moves between the counts and **Sources**). It
opens that record's sources over the card, to read them and to attach or
remove one from where you are, without opening the record or changing what is
chosen. Each source in the list names the record it is attached to under its
note, so the 1911 census on the younger Ada's card reads "Attached to Ada Moss
b. 1904 (I5)" and cannot be taken for the elder's.

A source attached to a record stays with that record whatever is chosen. A
record that takes the uncertain person's place keeps its own sources and does
not gain the placeholder's, and discarding a line-up leaves them as they were.
Only the sources added to a line-up itself go with the choice (see below).

### Checking a source against a line-up

While a line-up is undecided you may have a source that is about the uncertain
person without knowing which record it belongs to. **Add a Source…** (Alt+E),
beside the line-up's description, adds it to the line-up itself: the same
year and note, the same list with ✕ and **Undo**, but attached to no record
until one is chosen. The list says of each "In this line-up, not attached to a
record", and nobody's count changes.

Every card is then marked, under its status, with whether the source's year
fits the birth year of its record. With the 1851 census added to the elder
Ada's line-up, her card reads "✓ 1851 fits: born 1850" and the younger's
"✗ 1851 does not fit: born 1904". Each source the line-up has is one mark on
each card, earliest first, and pointing at a mark shows the source's note. The
marks appear the moment the source is added and go when it is removed.

Only the birth is checked, and only a source from before it does not fit: one
from the year of the birth fits, and so does one from long afterwards, or
after the death. The birth is taken as the card shows it:

- "born c. 1850" (about, estimated, calculated) is compared as 1850;
- "born before 1850" fits a source from 1850 or later, and a source from
  earlier "? may fit", since the file does not say how long before;
- "born after 1850" does not fit a source from before 1850, and one from 1850
  or later "? may fit";
- a record with no birth year reads "? 1851 cannot be checked: no birth year".

A record that has since left the file is checked against the birth it had.

The marks are not a choice: nothing is chosen or ruled out by them.

### When a record is accepted

Press **Choose** on a card and the sources that were added in the line-up
follow that record. They are its sources now: its card and its **Sources**
button count them, and its list has them among its own, earliest first, each
reading "Attached to Ada Moss b. 1850 (I1) · from the line-up". There they can
be read and removed like any other. The records that were not chosen gain
nothing.

They go with the choice, wherever it goes:

- **Choose** on another card moves them to that record.
- **Undo Choice**, or taking the chosen card out, puts them back with the
  line-up alone, attached to nobody, as they were while it was undecided.
- A source added to the line-up after the choice goes straight onto the record
  that was kept.
- **Discard Line-up** leaves them attached to the record that was kept, like
  any source of its own. Discarded while undecided, they are attached to the
  uncertain person's own record, whom they were about. Either way nothing you
  typed is lost.

The cards keep their marks after a choice, and the line-up's own list then
says of each source "Attached to Ada Moss b. 1850 (I1), the record chosen".

A line-up's sources are saved with the line-up, whatever is chosen.

### Where sources are kept

Like line-ups, sources are your notes about a tree and the GEDCOM file is never
changed. They are saved the moment you attach or remove one, in a small file
per tree under `~/.local/share/kinship-atlas/sources/` (or under
`$XDG_DATA_HOME`), and belong to the tree at that path.

Each record's sources are remembered by record ID together with name and birth
date, so they stay with the right Ada when another program renumbers the file.
If a record is no longer in the file, its sources are not shown, a notice says
that they have been kept, and they come back if the record does.

## Picking up where you left off

Start the viewer without a file and it reopens the tree that was open last
time, on the person you were looking at. Opening that same tree by name or
through **Open…** goes back to that person too; opening a different tree starts
with nobody selected.

The person is remembered by record ID, together with their name and birth date,
and the three are checked against the tree when it is reopened:

- If nothing has changed, the record with that ID is shown. Each Ada Moss
  comes back as herself.
- If another program has rewritten the file and renumbered it, so the ID now
  belongs to someone else (even the other Ada), the one record with the
  remembered name and birth date is shown instead.
- If the person cannot be identified for certain, nobody is selected and a
  notice says who was open last time. The viewer does not guess between
  namesakes.

If the tree itself has been moved or deleted, the viewer starts empty and says
which file it could not open. What was open is saved a moment after every
change, in `~/.local/state/kinship-atlas/session.ini` (or under
`$XDG_STATE_HOME`), so it survives a crash or power cut. Delete that file to
start fresh.

## How people are identified

People are told apart by record ID only, never by name. "Mother", "son" and the
like come from the SEX line, or failing that from a HUSB or WIFE role; with
neither, the viewer says "parent" or "child".

Files with problems (lines that are not GEDCOM, links to records that are
missing, a record ID used twice) still open, with a notice saying what was
wrong. UTF-8, UTF-16 and older single-byte files are all read.

## Tests

```
make test
```

runs three suites:

- `test-model`: reading GEDCOM, naming relationships, matching a remembered
  person to a tree, line-ups and what choosing does to the tree, sources and
  the records they stay with, whether a source's year fits a birth, and how
  two records' households and life events are matched row by row while their
  sources stay apart, and the line on what tells the two apart (no display
  needed).
- `test-ui`: the real window on a private Xvfb display, driven from code.
- `test-e2e`: the built viewer on a private Xvfb display, driven with xdotool
  keyboard and mouse input, including the file dialog, attaching a source to
  each Ada, marking a person as uncertain, comparing the two Adas side by
  side and following a relative from the comparison into the tree, choosing
  between them, adding a source to the undecided line-up, and
  quitting and starting again.

The tests keep their remembered session, their line-ups and their sources in a
temporary folder, not yours.

The display tests need `xvfb-run`, `Xvfb` and `xdotool`. Each is time-limited
and closes the viewer and the display it started.

## Layout

- `src/model.c`: the GEDCOM reader and the people and families it produces.
- `src/kinship.c`: who is related to whom, and what the relationship is called.
- `src/session.c`: remembering the open tree and person between launches.
- `src/lineup.c`: uncertain people, the records lined up for them, and the
  choices made, saved per tree.
- `src/source.c`: the sources attached to records, saved per tree.
- `src/compare.c`: two records side by side: their parents, siblings and life
  events, matched row by row, the sources of each, kept apart, and the line
  on what tells the two apart.
- `src/chart.c`: the family chart.
- `src/personcell.c`: a row in the people list and the relatives panel.
- `src/window.c`, `src/main.c`: the window and the application.
