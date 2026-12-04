#!/usr/bin/env python3
"""run_all.py -- regenerate every analysis artefact in one go.

Runs the six section scripts, tees their output to docs/analysis/elf_raw.txt
(the log the report's numbers come from), and re-writes the two deliverables
imports_needed_*.txt.

  C:\\Users\\Administrator\\AppData\\Local\\Programs\\Python\\Python313\\python.exe run_all.py
"""
import io
import os
import sys
import contextlib

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)

from elf_common import DOCS  # noqa: E402

SCRIPTS = ["elf_structure.py", "elf_buildinfo.py", "elf_imports.py",
           "elf_exports.py", "elf_strings.py", "elf_thunks.py"]


def main():
    os.makedirs(DOCS, exist_ok=True)
    log = os.path.join(DOCS, "elf_raw.txt")
    buf = io.StringIO()
    for name in SCRIPTS:
        path = os.path.join(HERE, name)
        print("running %s ..." % name, file=sys.stderr)
        out = io.StringIO()
        try:
            ns = {"__name__": "__main__", "__file__": path}
            with contextlib.redirect_stdout(out):
                exec(compile(open(path, encoding="utf-8").read(), path, "exec"), ns)
        except SystemExit:
            pass
        buf.write("=" * 78 + "\n# %s\n" % name + "=" * 78 + "\n")
        buf.write(out.getvalue())
        buf.write("\n")
    with open(log, "w", encoding="utf-8") as f:
        f.write(buf.getvalue())
    print("wrote %s (%d bytes)" % (os.path.relpath(log), len(buf.getvalue())),
          file=sys.stderr)
    return 0


if __name__ == "__main__":
    sys.exit(main())
