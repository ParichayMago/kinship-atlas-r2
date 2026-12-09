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
  moves into the list.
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

- `test-model`: reading GEDCOM, naming relationships and matching a remembered
  person to a tree (no display needed).
- `test-ui`: the real window on a private Xvfb display, driven from code.
- `test-e2e`: the built viewer on a private Xvfb display, driven with xdotool
  keyboard and mouse input, including the file dialog and quitting and
  starting again.

The tests keep their remembered session in a temporary folder, not yours.

The display tests need `xvfb-run`, `Xvfb` and `xdotool`. Each is time-limited
and closes the viewer and the display it started.

## Layout

- `src/model.c`: the GEDCOM reader and the people and families it produces.
- `src/kinship.c`: who is related to whom, and what the relationship is called.
- `src/session.c`: remembering the open tree and person between launches.
- `src/chart.c`: the family chart.
- `src/personcell.c`: a row in the people list and the relatives panel.
- `src/window.c`, `src/main.c`: the window and the application.
