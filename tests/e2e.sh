#!/bin/bash
# End-to-end check with real keyboard and mouse input: start the viewer on a
# private X display, open the example tree through the file dialog, find the
# two Adas with the search box and select each of them, attach a source to
# one, then mark her as uncertain, compare the two side by side and follow a
# relative from the comparison into the tree, choose between them, come back
# to the choice, and add a source to the undecided line-up itself.
#
# Every wait has a deadline, and the viewer and the display are closed on exit
# whatever happens.

set -u

root=$(cd "$(dirname "$0")/.." && pwd)
app="$root/build/kinship-atlas"
tree="$root/fixtures/family.ged"
work=$(mktemp -d)
app_pid=
xvfb_pid=

cleanup() {
  [ -n "$app_pid" ] && kill "$app_pid" 2>/dev/null
  [ -n "$xvfb_pid" ] && kill "$xvfb_pid" 2>/dev/null
  wait 2>/dev/null
  rm -rf "$work"
}
trap cleanup EXIT

fail() {
  echo "FAIL: $*" >&2
  if command -v scrot >/dev/null && [ -n "${DISPLAY:-}" ]; then
    scrot -o "$root/build/e2e-failure.png" 2>/dev/null &&
      echo "Screenshot: $root/build/e2e-failure.png" >&2
  fi
  [ -s "$work/app.log" ] && grep . "$work/app.log" | head -n 20 | sed 's/^/  viewer: /' >&2
  exit 1
}

# wait_for DESCRIPTION COMMAND...: retry the command for up to ten seconds.
wait_for() {
  local what=$1
  shift
  for _ in $(seq 100); do
    "$@" >/dev/null 2>&1 && return 0
    sleep 0.1
  done
  fail "timed out waiting for $what"
}

window_named() {
  xdotool search --onlyvisible --name "$1" | head -n 1 | grep .
}

# The visible window with exactly this title (window_named takes a pattern,
# and titles contain brackets).
window_titled() {
  local id
  for id in $(xdotool search --onlyvisible --name 'Kinship Atlas'); do
    if [ "$(xdotool getwindowname "$id" 2>/dev/null)" = "$1" ]; then
      echo "$id"
      return 0
    fi
  done
  return 1
}

# The viewer's window title names the selected person and the open file.
title_is() {
  [ "$(xdotool getwindowname "$main" 2>/dev/null)" = "$1" ]
}

expect_title() {
  wait_for "the window title \"$1\" (it is \"$(xdotool getwindowname "$main" 2>/dev/null)\")" \
    title_is "$1"
  echo "ok - $1"
}

# Without a window manager nothing hands out keyboard focus, so take it, and
# make sure it was given: a window that has only just appeared may refuse.
focus() {
  for _ in $(seq 30); do
    xdotool windowfocus "$1" 2>/dev/null
    [ "$(xdotool getwindowfocus 2>/dev/null)" = "$1" ] && break
    sleep 0.1
  done
  [ "$(xdotool getwindowfocus 2>/dev/null)" = "$1" ] || fail "window $1 would not take keyboard focus"
  xdotool mousemove --window "$1" 300 300
  sleep 0.2
}

[ -x "$app" ] || fail "$app has not been built; run make first"

# -noreset: by default the server restarts itself whenever its last client
# disconnects, and refuses the viewer if it connects during that restart.
Xvfb -displayfd 3 -screen 0 1280x800x24 -nolisten tcp -noreset \
  3>"$work/display" >"$work/xvfb.log" 2>&1 &
xvfb_pid=$!
display_number() {
  grep -x '[0-9][0-9]*' "$work/display"
}

wait_for "the X display to start" display_number
export DISPLAY=":$(display_number)"
wait_for "the X display to accept connections" xdotool getdisplaygeometry

# The file dialog saves its settings and adds the file to the recent-files
# list, and the viewer remembers what was open. Point all of that at throwaway
# places so the test leaves the real ones alone (saving settings would also
# need a session bus, which may not exist here).
#
# start_viewer TITLE: launch with no file and wait for a window with that title.
start_viewer() {
  GSETTINGS_BACKEND=memory XDG_DATA_HOME="$work/data" XDG_STATE_HOME="$work/state" \
    timeout 90 "$app" >>"$work/app.log" 2>&1 &
  app_pid=$!
  wait_for "a viewer window titled \"$1\"" window_titled "$1"
  main=$(window_titled "$1")
  focus "$main"
}

start_viewer 'Kinship Atlas'

# Open the tree through the file dialog.
xdotool key ctrl+o
wait_for "the file dialog" window_named '^Open a family tree$'
dialog=$(window_named '^Open a family tree$')
focus "$dialog"
xdotool key ctrl+l
sleep 0.3
xdotool type --delay 5 "$tree"
sleep 0.3
xdotool key Return
expect_title "family.ged - Kinship Atlas"
focus "$main"

# GTK's own file dialog sometimes logs a warning when it switches to its
# location box. From here on, with the dialog gone, the log must stay quiet.
sleep 0.3
dialog_log_lines=$(wc -l <"$work/app.log")

# Both Adas match the search; Enter selects the first, Down moves to the second.
xdotool key ctrl+f
xdotool type --delay 20 "ada"
xdotool key Return
expect_title "Ada Moss (b. 1850) - family.ged - Kinship Atlas"
xdotool key Down
xdotool key Down
expect_title "Ada Moss (b. 1904) - family.ged - Kinship Atlas"

# Clearing the search brings everyone back; click the first row of the list.
xdotool key ctrl+f
xdotool key Escape
sleep 0.5
xdotool mousemove --window "$main" 120 122 click 1
expect_title "Ada Moss (b. 1850) - family.ged - Kinship Atlas"

# Follow relatives with the mouse alone. Ada's first relative is her husband
# Ellis; his first relative is Ada again, in the row the pointer is already
# on, so the second click arrives without the pointer having moved. The pause
# keeps the two clicks from counting as one double-click.
xdotool mousemove --window "$main" 1000 165 click 1
expect_title "Ellis Reed (b. 1847) - family.ged - Kinship Atlas"
sleep 0.7
xdotool click 1
expect_title "Ada Moss (b. 1850) - family.ged - Kinship Atlas"

# The viewer is still running and wrote no warnings.
kill -0 "$app_pid" 2>/dev/null || fail "the viewer exited unexpectedly"
if tail -n "+$((dialog_log_lines + 1))" "$work/app.log" | grep -E "CRITICAL|WARNING" >/dev/null; then
  fail "the viewer logged warnings"
fi

# Go to the younger Ada and quit straight away with Ctrl+Q.
quit_viewer() {
  xdotool key ctrl+q
  for _ in $(seq 50); do
    kill -0 "$app_pid" 2>/dev/null || break
    sleep 0.1
  done
  kill -0 "$app_pid" 2>/dev/null && fail "the viewer did not quit on Ctrl+Q"
  wait "$app_pid"
  local status=$?
  app_pid=
  [ "$status" -eq 0 ] || fail "the viewer exited with status $status"
}

xdotool key ctrl+f
xdotool type --delay 20 "1904"
xdotool key Return
expect_title "Ada Moss (b. 1904) - family.ged - Kinship Atlas"
quit_viewer

# Started again with no file, it comes back to the same tree and the same Ada.
start_viewer 'Ada Moss (b. 1904) - family.ged - Kinship Atlas'
echo "ok - reopened on Ada Moss (b. 1904)"

# Switch to the elder Ada, then cut the viewer off without letting it close,
# as a power cut would. She is the one who comes back.
xdotool mousemove --window "$main" 120 118 click 1
expect_title "Ada Moss (b. 1850) - family.ged - Kinship Atlas"
sleep 1
# $app_pid is the `timeout` guarding the viewer; the viewer is its child.
pkill -KILL -P "$app_pid"
wait "$app_pid" 2>/dev/null
app_pid=
for _ in $(seq 50); do
  window_titled "Ada Moss (b. 1850) - family.ged - Kinship Atlas" >/dev/null || break
  sleep 0.1
done
start_viewer 'Ada Moss (b. 1850) - family.ged - Kinship Atlas'
echo "ok - reopened on Ada Moss (b. 1850) after being killed"

# Sources are saved with the viewer's own data, one file per tree.
source_has() {
  grep -qx "$1" "$work"/data/kinship-atlas/sources/family.ged-*.ini
}

expect_source() {
  wait_for "the saved sources to have the line \"$1\"" source_has "$1"
  echo "ok - saved $1"
}

# Attach the 1851 census to the elder Ada from the keyboard. Alt+S opens her
# sources with the keyboard on the year; Enter moves on to the note, and
# Enter there attaches the source. Escape puts the list away.
xdotool key alt+s
sleep 0.7
xdotool type --delay 20 "1851"
xdotool key Return
xdotool type --delay 10 "Census: Ada Moss, daughter, aged 1"
xdotool key Return
expect_source 'years=1851;'
expect_source 'notes=Census: Ada Moss, daughter, aged 1;'
xdotool key Escape
sleep 0.5

# Line-ups are saved with the viewer's own data, one file per tree.
lineup_has() {
  grep -qx "$1" "$work"/data/kinship-atlas/lineups/family.ged-*.ini
}

expect_saved() {
  wait_for "the saved line-up to have the line \"$1\"" lineup_has "$1"
  echo "ok - saved $1"
}

# Mark the elder Ada as uncertain with Alt+M. She becomes a placeholder and
# the two Adas are lined up side by side.
xdotool key alt+m
expect_title "Ada Moss (b. 1850 · uncertain) - family.ged - Kinship Atlas"
expect_saved 'candidate-ids=I1;I5;'
expect_saved 'chosen=0'

# Alt+H sets the two Adas side by side in a window of its own: the parents
# and siblings of each, the events of their lives and the sources of each.
# The younger Ada's father, Robin, is the first row of her column. A click on
# him opens him in the tree, and the comparison is put away for it.
comparison_closed() {
  ! window_named '^Compare Households$'
}

sleep 0.5
xdotool key alt+h
wait_for "the comparison of the two Adas" window_named '^Compare Households$'
compare=$(window_named '^Compare Households$')
sleep 0.5
xdotool mousemove --window "$compare" 380 212 click 1
expect_title "Robin Moss (b. 1876) - family.ged - Kinship Atlas"
wait_for "the comparison to close" comparison_closed

# Back on the elder Ada, the first row of the people list, the comparison
# opens again, and Escape puts it away. Looking is not choosing: she is
# still the one on show, uncertain, and the line-up is undecided.
xdotool mousemove --window "$main" 120 122 click 1
expect_title "Ada Moss (b. 1850 · uncertain) - family.ged - Kinship Atlas"
sleep 0.5
xdotool key alt+h
wait_for "the comparison of the two Adas" window_named '^Compare Households$'
compare=$(window_named '^Compare Households$')
focus "$compare"
xdotool key Escape
wait_for "the comparison to close" comparison_closed
focus "$main"
title_is "Ada Moss (b. 1850 · uncertain) - family.ged - Kinship Atlas" ||
  fail "comparing the two Adas changed who is shown"
lineup_has 'chosen=0' || fail "comparing the two Adas changed the choice"
echo "ok - the two Adas were compared side by side without changing the choice"

# The younger Ada is the elder's grandchild, so she cannot be the elder: her
# card is there to say so, with no "Choose" on it. Alt+C presses the only
# "Choose" there is, the elder's own (with two it would only move between
# them), so she is confirmed and is no longer a placeholder.
sleep 0.5
xdotool key alt+c
expect_title "Ada Moss (b. 1850) - family.ged - Kinship Atlas"
expect_saved 'chosen=1'

# The younger Ada's card has folded into the line under the elder's, "Ruled
# out: Ada Moss b. 1904 (I5)". A click on the line puts the card back.
#
# "Relatives" on that card pops her relatives up over it. While they are up,
# a click anywhere else only puts them away, so a click on the younger Ada in
# the people list does not open her: without the card back in place there
# would be nothing under the first click and the second would open her. The
# elder is still the one on show and the one chosen.
sleep 0.5
xdotool mousemove --window "$main" 400 367 click 1
sleep 0.7
xdotool mousemove --window "$main" 551 350 click 1
sleep 1
xdotool mousemove --window "$main" 120 151 click 1
sleep 1
title_is "Ada Moss (b. 1850) - family.ged - Kinship Atlas" ||
  fail "the younger Ada's card did not reopen with her relatives, or doing so changed who is shown"
lineup_has 'chosen=1' || fail "looking at the younger Ada's relatives changed the choice"
echo "ok - the younger Ada's card reopened and showed her relatives without changing the choice"

# Each card counts its record's sources: "1 source" on the elder's, "No
# sources" on the younger's. A click on the younger's count opens her sources
# over the card, where the 1911 census is attached to her without opening her
# or changing the choice.
xdotool mousemove --window "$main" 650 266 click 1
sleep 0.7
xdotool type --delay 20 "1911"
xdotool key Tab
xdotool type --delay 10 "Census: Ada, 7"
xdotool key Return
expect_source 'years=1911;'
expect_source 'notes=Census: Ada, 7;'
expect_source 'years=1851;'
xdotool key Escape
sleep 0.5
title_is "Ada Moss (b. 1850) - family.ged - Kinship Atlas" ||
  fail "attaching a source from the younger Ada's card changed who is shown"
lineup_has 'chosen=1' || fail "attaching a source from the younger Ada's card changed the choice"
echo "ok - a source was attached to the younger Ada from her card"
quit_viewer

# The choice is still there after quitting. "Undo Choice" (Alt+U) is only
# there to press when the line-up came back with a choice made; it makes her
# the placeholder again and puts the keyboard on her card's "Choose".
start_viewer 'Ada Moss (b. 1850) - family.ged - Kinship Atlas'
xdotool key alt+u
expect_title "Ada Moss (b. 1850 · uncertain) - family.ged - Kinship Atlas"
expect_saved 'chosen=0'
sleep 0.5
xdotool key space
expect_title "Ada Moss (b. 1850) - family.ged - Kinship Atlas"
expect_saved 'chosen=1'

# A choice survives the viewer being killed as well.
pkill -KILL -P "$app_pid"
wait "$app_pid" 2>/dev/null
app_pid=
for _ in $(seq 50); do
  window_titled "Ada Moss (b. 1850) - family.ged - Kinship Atlas" >/dev/null || break
  sleep 0.1
done
start_viewer 'Ada Moss (b. 1850) - family.ged - Kinship Atlas'
xdotool key alt+u
expect_title "Ada Moss (b. 1850 · uncertain) - family.ged - Kinship Atlas"

# The line-up is undecided again. Alt+E adds a source to the line-up itself,
# for the cards to be checked against, rather than to either Ada: it is
# saved with the line-up, and nothing is chosen by it.
sleep 0.5
xdotool key alt+e
sleep 0.7
xdotool type --delay 20 "1861"
xdotool key Return
xdotool type --delay 10 "Census: Ada, 11"
xdotool key Return
expect_saved 'source-years=1861;'
expect_saved 'source-notes=Census: Ada, 11;'
expect_saved 'chosen=0'
source_has 'years=1851;1861;' && fail "a source added to the line-up was attached to a record"
xdotool key Escape
sleep 0.5
title_is "Ada Moss (b. 1850 · uncertain) - family.ged - Kinship Atlas" ||
  fail "adding a source to the line-up changed who is shown"

# Accepting the elder Ada with Alt+C takes that source with her. It stays
# saved with the line-up, whose choice it follows, until the line-up goes.
sleep 0.5
xdotool key alt+c
expect_title "Ada Moss (b. 1850) - family.ged - Kinship Atlas"
expect_saved 'chosen=1'
expect_saved 'source-years=1861;'

# Discarding the line-up with Alt+D puts everything back as the file has it.
sleep 0.5
xdotool key alt+d
expect_title "Ada Moss (b. 1850) - family.ged - Kinship Atlas"
wait_for "the saved line-up to be removed" eval '! lineup_has ".*"'
echo "ok - line-up discarded"

# The sources attached to the records are still saved, each with its own Ada.
# The one that was added to the line-up followed the elder Ada when she was
# accepted, and is left attached to her record rather than being lost.
expect_source 'years=1851;1861;'
source_has 'person-born=1850' && source_has 'person-born=1904' && source_has 'years=1911;' ||
  fail "the sources did not outlast the line-up"
echo "ok - all three sources kept"

kill -0 "$app_pid" 2>/dev/null || fail "the viewer exited unexpectedly"
if tail -n "+$((dialog_log_lines + 1))" "$work/app.log" | grep -E "CRITICAL|WARNING" >/dev/null; then
  fail "the viewer logged warnings"
fi
quit_viewer

echo "PASS"
