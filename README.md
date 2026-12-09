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
  (and death year when recorded) and its record ID. The line-up starts with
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
  shows the tree as the file has it.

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
  person to a tree, and line-ups and what choosing does to the tree (no
  display needed).
- `test-ui`: the real window on a private Xvfb display, driven from code.
- `test-e2e`: the built viewer on a private Xvfb display, driven with xdotool
  keyboard and mouse input, including the file dialog, marking a person as
  uncertain and choosing between the two Adas, and quitting and starting
  again.

The tests keep their remembered session and their line-ups in a temporary
folder, not yours.

The display tests need `xvfb-run`, `Xvfb` and `xdotool`. Each is time-limited
and closes the viewer and the display it started.

## Layout

- `src/model.c`: the GEDCOM reader and the people and families it produces.
- `src/kinship.c`: who is related to whom, and what the relationship is called.
- `src/session.c`: remembering the open tree and person between launches.
- `src/lineup.c`: uncertain people, the records lined up for them, and the
  choices made, saved per tree.
- `src/chart.c`: the family chart.
- `src/personcell.c`: a row in the people list and the relatives panel.
- `src/window.c`, `src/main.c`: the window and the application.
