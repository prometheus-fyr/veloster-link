#!/usr/bin/env python3
"""ui_text.txt -> ui_text.h: every character as a \\x code, which the CE compiler takes whatever its code page is."""
import os
here = os.path.dirname(os.path.abspath(__file__))
rows = [[c.strip() for c in l.split("|")] for l in open(os.path.join(here, "ui_text.txt"), encoding="utf-8") if l.strip() and l[0] != "#"]
assert all(len(r) == 3 and all(r) for r in rows), "every line needs a name and two texts"
code = lambda t: 'L"%s"' % "".join("\\x%04X" % ord(c) for c in t)
out = ["/* made by mkstr.py from ui_text.txt, do not edit */", "enum { " + ",\n       ".join(r[0] for r in rows) + ", UI_TEXTS };",
       "#ifdef UI_TEXT_TABLE", "static const WCHAR *const g_text[UI_TEXTS][2] = {      /* Korean, English */"]
out += ["    { %s,\n      %s }," % (code(r[1]), code(r[2])) for r in rows] + ["};", "#endif"]
open(os.path.join(here, "ui_text.h"), "w", encoding="ascii", newline="\n").write("\n".join(out) + "\n")
