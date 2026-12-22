#!/usr/bin/env bash
# Simulates the recovery environment on a fake /data tree. Usage: test_install.sh <zip> [shell]
set -u
ZIP=$(readlink -f "$1"); SH=${2:-sh}
HERE=$(cd "$(dirname "$0")" && pwd)
fails=0
ok()   { echo "PASS $1"; }
bad()  { echo "FAIL $1"; fails=$((fails+1)); }
chk()  { if eval "$2"; then ok "$1"; else bad "$1"; fi; }
mk() { python3 - "$HERE" "$@" <<'PY'
import sys; sys.path.insert(0, sys.argv[1])
from abx import settings_abx, settings_text
kind, base, ver = sys.argv[2], sys.argv[3], int(sys.argv[4])
import os; os.makedirs(base, exist_ok=True)
g = [("mode_ringer","2","android"),("device_provisioned","0","android"),("device_name","Phone","android")]
s = [("user_setup_complete","0","android"),("android_id","abc123","android")]
y = [("screen_brightness","102","android")]
for n, it in (("global", g), ("secure", s), ("system", y)):
    data = settings_abx(ver, it) if kind == "abx" else settings_text(ver, it).encode()
    open(os.path.join(base, "settings_%s.xml" % n), "wb").write(data)
PY
}
run() { # name -> sets OUT, RC
  NSW_TEST=1 NSW_DATA="$D" NSW_WORK="$T/work" $SH "$T/ub" 1 1 "$ZIP" > "$T/out.txt" 2>&1; RC=$?; OUT=$(cat "$T/out.txt"); }
setup() { T=$(mktemp -d); D=$T/data; mkdir -p "$D"; unzip -p "$ZIP" META-INF/com/google/android/update-binary > "$T/ub"; }
val() { "$T/work/bin/nsw-x86_64" get "$1" "$2"; }

echo "# A8.1-A11 style (text XML, stale .bak present)"
setup; mk text "$D/system/users/0" 169; echo stale > "$D/system/users/0/settings_secure.xml.bak"
run
chk "text: exit 0" '[ $RC -eq 0 ]'
chk "text: device_provisioned=1" '[ "$(val $D/system/users/0/settings_global.xml device_provisioned)" = 1 ]'
chk "text: user_setup_complete=1" '[ "$(val $D/system/users/0/settings_secure.xml user_setup_complete)" = 1 ]'
chk "text: setup_wizard_has_run inserted" '[ "$(val $D/system/users/0/settings_system.xml setup_wizard_has_run)" = 1 ]'
chk "text: other keys untouched" 'grep -q "name=\"android_id\" value=\"abc123\"" $D/system/users/0/settings_secure.xml'
chk "text: stale .bak removed" '[ ! -e $D/system/users/0/settings_secure.xml.bak ]'
chk "text: backup written" 'ls $D/local/tmp/nsw-backup-*/settings_secure.xml >/dev/null 2>&1'
chk "text: log copied" '[ -s $D/local/tmp/nsw-install.log ]'
echo "# second run is idempotent"; run
chk "idempotent: exit 0" '[ $RC -eq 0 ]'
chk "idempotent: reports unchanged" 'echo "$OUT" | grep -q unchanged'

echo "# A12+ style (ABX binary XML)"
setup; mk abx "$D/system/users/0" 229; run
chk "abx: exit 0" '[ $RC -eq 0 ]'
chk "abx: detected" 'echo "$OUT" | grep -q "\[ABX\]"'
chk "abx: device_provisioned=1" '[ "$(val $D/system/users/0/settings_global.xml device_provisioned)" = 1 ]'
chk "abx: user_setup_complete=1" '[ "$(val $D/system/users/0/settings_secure.xml user_setup_complete)" = 1 ]'
chk "abx: converted file starts with <?xml" '[ "$(head -c 5 $D/system/users/0/settings_secure.xml)" = "<?xml" ]'
chk "abx: version attr kept" 'grep -q "settings version=\"229\"" $D/system/users/0/settings_secure.xml'

echo "# never booted, with root manager"
setup; mkdir -p "$D/adb"; run
chk "fresh+root: exit 0" '[ $RC -eq 0 ]'
chk "fresh+root: hook installed" '[ -x $D/adb/service.d/nsw-boot.sh ]'
chk "fresh+root: no settings created" '[ ! -e $D/system/users/0/settings_global.xml ]'
echo "# never booted, no root manager"
setup; run
chk "fresh: exit 0, instructions printed" '[ $RC -eq 0 ] && echo "$OUT" | grep -q "flash this zip again"'
echo "# encrypted-looking /data/system"
setup; mkdir -p "$D/system/Zk3q9xYw"; run
chk "encrypted: aborts, nothing written" '[ $RC -ne 0 ] && echo "$OUT" | grep -qi decrypt'
echo "# corrupt secure file -> rollback"
setup; mk text "$D/system/users/0" 169; printf 'garbage' > "$D/system/users/0/settings_secure.xml"; run
chk "corrupt: reports problem" '[ $RC -ne 0 ]'
chk "corrupt: file restored byte-exact" '[ "$(cat $D/system/users/0/settings_secure.xml)" = garbage ]'
echo "FAILS: $fails"; exit $((fails>0))
