"""Tiny ABX writer used only to build test fixtures (format per ccl_abx / BinaryXmlSerializer)."""
import struct

class Abx:
    def __init__(self):
        self.b = bytearray(b"ABX\x00"); self.t = {}
        self.b.append(0x10)                      # START_DOCUMENT
    def _s(self, s):                              # raw UTF
        d = s.encode("utf-8", "surrogatepass") if False else mutf8(s)
        self.b += struct.pack(">H", len(d)) + d
    def _i(self, s):                              # interned
        if s in self.t: self.b += struct.pack(">H", self.t[s])
        else:
            self.t[s] = len(self.t); self.b += b"\xff\xff"; self._s(s)
    def start(self, n): self.b.append(0x32); self._i(n)
    def end(self, n): self.b.append(0x33); self._i(n)
    def attr_s(self, k, v): self.b.append(0x2F); self._i(k); self._s(v)
    def attr_i(self, k, v): self.b.append(0x6F); self._i(k); self.b += struct.pack(">i", v)
    def attr_b(self, k, v): self.b.append(0xCF if v else 0xDF); self._i(k)
    def attr_l(self, k, v): self.b.append(0x8F); self._i(k); self.b += struct.pack(">q", v)
    def done(self): self.b.append(0x11); return bytes(self.b)

def mutf8(s):
    out = bytearray()
    for ch in s:
        c = ord(ch)
        if c == 0: out += b"\xc0\x80"
        elif c < 0x10000: out += ch.encode("utf-8")
        else:
            c -= 0x10000; hi = 0xD800 | (c >> 10); lo = 0xDC00 | (c & 0x3FF)
            for u in (hi, lo): out += bytes([0xE0 | (u >> 12), 0x80 | ((u >> 6) & 0x3F), 0x80 | (u & 0x3F)])
    return bytes(out)

def settings_abx(version, items):
    a = Abx(); a.start("settings"); a.attr_i("version", version)
    for i, (n, v, pkg) in enumerate(items, 1):
        a.start("setting"); a.attr_s("id", str(i)); a.attr_s("name", n); a.attr_s("value", v)
        a.attr_s("package", pkg); a.attr_s("defaultValue", v); a.attr_b("defaultSysSet", True)
        a.end("setting")
    a.end("settings"); return a.done()

def settings_text(version, items, legacy_decl=True):
    h = "<?xml version='1.0' encoding='UTF-8' standalone='yes' ?>\n"
    from xml.sax.saxutils import escape
    q = lambda x: escape(x, {'"': '&quot;'})
    body = "".join('  <setting id="%d" name="%s" value="%s" package="%s" defaultValue="%s" defaultSysSet="true" />\n' % (i, n, q(v), p, q(v)) for i, (n, v, p) in enumerate(items, 1))
    return '%s<settings version="%d">\n%s</settings>\n' % (h, version, body)
