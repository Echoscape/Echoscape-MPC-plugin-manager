#!/bin/sh
# ECHOSCAPE Store launcher. The MPC runs this when the tile in the mode menu is pressed.
#
# The store needs the screen, so the MPC software has to be closed, and MPC closes without saving. MPC asks nothing
# before it runs a launcher, so the first press only changes the tile to "SAVED? TAP TO OPEN" (the mode menu reads
# launcher.json again each time it opens). A second press within two minutes opens the store.
#
# Whatever happens to the store, the end of this script starts the MPC software again.
D=${AZ0X_SCRIPT_SRCDIR:-$(pwd)}
RAM=${ECHOSCAPE_RAM:-/tmp/echoscape-store}
LOG=$D/store.log
WAIT=${ECHOSCAPE_CONFIRM:-120}
SVC=acvs
mkdir -p "$RAM"; cd "$RAM" || exit 1
say() { echo "$(date '+%Y-%m-%d %H:%M:%S') $*" >> "$LOG" 2>/dev/null; }
tile() { cp "$D/tiles/$1.json" "$D/launcher.new" 2>/dev/null && cp "$D/tiles/$1.png" "$D/button.png" 2>/dev/null && mv -f "$D/launcher.new" "$D/launcher.json"; }

# one store at a time
if [ -f "$RAM/pid" ] && kill -0 "$(cat "$RAM/pid")" 2>/dev/null; then exit 0; fi

now=$(date +%s); armed=$(cat "$RAM/armed" 2>/dev/null || echo 0); age=$((now - armed))
if [ "$age" -lt 0 ] || [ "$age" -gt "$WAIT" ]; then
  echo "$now" > "$RAM/armed"
  tile armed || say "could not change the tile (is the drive read-only?): press it a second time to open the store"
  sleep "$WAIT"
  [ "$(cat "$RAM/armed" 2>/dev/null)" = "$now" ] && { rm -f "$RAM/armed"; tile idle; }
  exit 0
fi
echo $$ > "$RAM/pid"; rm -f "$RAM/armed"; tile idle
tail -n 200 "$LOG" > "$RAM/log" 2>/dev/null && cp "$RAM/log" "$LOG"

# The program for this MPC, from RAM: drives can be mounted so that nothing on them may run.
case $(uname -m) in aarch64|arm64) BIN=store-arm64 ;; x86_64) BIN=store-x86_64 ;; *) BIN=store-arm32 ;; esac
ok=
for R in "$RAM" /run/echoscape-store /dev/shm/echoscape-store; do
  mkdir -p "$R" 2>/dev/null && cp "$D/bin/$BIN" "$R/store" 2>/dev/null && cp "$D/bin/store.dat" "$R/store.dat" 2>/dev/null && chmod 755 "$R/store" || continue
  "$R/store" --check "$D" 2>> "$LOG"; r=$?
  [ $r = 126 ] && continue          # not allowed to run from here
  [ $r = 0 ] && ok=1
  break
done
if [ -z "$ok" ]; then say "this MPC can't show the store (code $r): MPC was left running"; rm -rf "$RAM/pid" "$R/store" "$R/store.dat"; exit 1; fi

CHILD=
back() {
  trap '' EXIT TERM INT HUP
  if [ -n "$CHILD" ] && kill -0 "$CHILD" 2>/dev/null; then kill "$CHILD"; wait "$CHILD"; fi
  sync
  [ -x /usr/bin/az0x-splashctl ] && [ -S /run/az0x-splash-control ] && /usr/bin/az0x-splashctl drop-display >/dev/null 2>&1
  n=0
  while [ $n -lt 4 ]; do
    systemctl reset-failed $SVC 2>/dev/null; systemctl start $SVC; sleep "${ECHOSCAPE_SETTLE:-6}"
    systemctl is-active --quiet $SVC && { say "MPC is back"; rm -f "$RAM/pid" "$R/store" "$R/store.dat"; exit 0; }
    n=$((n + 1)); say "MPC did not start (try $n)"
  done
  say "restarting the unit"; sync; reboot
}
trap back EXIT TERM INT HUP
say "store opens on $(uname -m)"
sync
systemctl stop $SVC
if systemctl is-active --quiet $SVC; then say "MPC did not stop"; exit 1; fi
"$R/store" --run "$D" "$R" 2>> "$LOG" &
CHILD=$!
wait "$CHILD"; say "store closed (code $?)"
