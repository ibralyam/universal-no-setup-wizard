import subprocess, sys, os, tempfile, shutil
sys.path.insert(0, os.path.dirname(__file__))
from abx import settings_abx, settings_text, Abx
NSW = sys.argv[1]
CCL = sys.argv[2] if len(sys.argv) > 2 else None
fails = 0
def run(*a): return subprocess.run([NSW, *a], capture_output=True, text=True)
def check(name, cond):
    global fails
    print(("PASS " if cond else "FAIL ") + name)
    if not cond: fails += 1
tmp = tempfile.mkdtemp()
items = [("mode_ringer", "2", "android"), ("device_name", "Pixel 😀 &<\"x", "android"), ("device_provisioned", "0", "android")]
for fmt in ("text", "abx"):
    f = os.path.join(tmp, "g_" + fmt + ".xml")
    open(f, "wb").write(settings_abx(229, items) if fmt == "abx" else settings_text(169, items).encode())
    r = run("get", f, "device_provisioned"); check(fmt + " get existing", r.returncode == 0 and r.stdout.strip() == "0")
    r = run("set", f, "device_provisioned", "1"); check(fmt + " set existing", r.stdout.strip() == "changed")
    r = run("get", f, "device_provisioned"); check(fmt + " readback", r.stdout.strip() == "1")
    r = run("set", f, "device_provisioned", "1"); check(fmt + " idempotent", r.stdout.strip() == "unchanged")
    r = run("set", f, "setup_wizard_has_run", "1"); check(fmt + " insert new", r.stdout.strip() == "changed")
    r = run("get", f, "setup_wizard_has_run"); check(fmt + " readback new", r.stdout.strip() == "1")
    txt = open(f, encoding="utf-8").read()
    check(fmt + " new id = max+1", 'id="4" name="setup_wizard_has_run"' in txt)
    check(fmt + " other keys kept", 'name="mode_ringer" value="2"' in txt and "Pixel 😀" in txt)
    check(fmt + " version kept", '<settings version="' + ("229" if fmt == "abx" else "169") + '">' in txt)
    import xml.etree.ElementTree as ET
    try: ET.fromstring(txt.split("?>", 1)[1]); ok = True
    except Exception as e: print(e); ok = False
    check(fmt + " well-formed xml", ok)
# secure file missing the key and with no value attr
f = os.path.join(tmp, "s.xml")
open(f, "w").write("<?xml version='1.0' encoding='UTF-8' standalone='yes' ?>\n<settings version=\"169\">\n  <setting id=\"7\" name=\"user_setup_complete\" package=\"android\" />\n</settings>\n")
check("value attr missing -> added", run("set", f, "user_setup_complete", "1").stdout.strip() == "changed" and run("get", f, "user_setup_complete").stdout.strip() == "1")
# garbage / wrong inputs must not touch file
g = os.path.join(tmp, "bad.xml"); open(g, "wb").write(b"ABX\x00\x10\x32\xff")
before = open(g, "rb").read(); r = run("set", g, "a", "1"); check("truncated ABX rejected", r.returncode == 3 and open(g, "rb").read() == before)
g2 = os.path.join(tmp, "notxml"); open(g2, "w").write("hello"); r = run("set", g2, "a", "1"); check("non-settings rejected", r.returncode == 3)
check("bad key rejected", run("set", f, "a b", "1").returncode == 2)
check("bad value rejected", run("set", f, "a", "1\"><x").returncode == 2)
check("missing file", run("get", os.path.join(tmp, "none"), "a").returncode == 2)
# ABX reader cross-check against reference parser
if CCL:
    sys.path.insert(0, CCL)
    import ccl_abx
    x = os.path.join(tmp, "x.xml"); open(x, "wb").write(settings_abx(229, [(n, v.replace("😀", "e"), p) for n, v, p in items]))
    ref = ccl_abx.AbxReader(open(x, "rb")).read()
    mine = run("dump", x).stdout
    import xml.etree.ElementTree as ET
    m = ET.fromstring(mine.split("?>", 1)[1])
    rs = [(e.get("name"), e.get("value")) for e in ref.getroot()]; ms = [(e.get("name"), e.get("value")) for e in m]
    check("matches reference ABX parser", rs == ms and ref.getroot().get("version") == m.get("version"))
shutil.rmtree(tmp); print("FAILS:", fails); sys.exit(1 if fails else 0)
