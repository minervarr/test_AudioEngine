#!/usr/bin/env python3
# SPDX-License-Identifier: AGPL-3.0-or-later
"""Checks that the test catalogue (manual chapter 5) lists every registered ctest test.

Run:  python3 -I tools/check_test_catalog.py [path/to/05-test-catalogue.tex]
The chapter path can also come from the environment variable AE_CATALOG_TEX
(the argument wins).  Default: ../doc-audio-engine/manual/chapters/05-test-catalogue.tex (sibling repository).

Fails (exit 1) when
  * a test registered with add_test(NAME <name> ...) in any CMakeLists.txt of the repo
    (third_party/ and build directories excluded) is not written as \\texttt{<name>} in the chapter, or
  * the chapter writes as \\texttt{...} a name that ends in _test, _bench or _check (the shape of
    this engine's test names, which share no prefix) and that is not registered.
Exit 2 on a usage or read error.  Standard library only.
"""
import os
import re
import sys

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
DEFAULT_TEX = os.path.join(os.path.dirname(ROOT), "doc-audio-engine", "manual", "chapters", "05-test-catalogue.tex")
SKIP_DIRS = {"third_party", ".git", "node_modules"}

# add_test( NAME name ...), the name may be on the next line.  The engine registers its tests in a
# loop, foreach(t a b c) add_test(NAME ${t} ...), so a ${var} name is expanded by hand below.
ADD_TEST = re.compile(r"add_test\s*\(\s*NAME\s+([^\s)]+)", re.IGNORECASE)
TEXTTT = re.compile(r"\\texttt\{([^{}]*)\}")
TEST_SHAPE = re.compile(r"^[a-z0-9_]+_(test|bench|check)$")


def is_build_dir(name):
    return name == "build" or name.startswith("build-") or name.startswith("build_") or name == "CMakeFiles"


def cmake_files():
    for dirpath, dirnames, filenames in os.walk(ROOT):
        dirnames[:] = [d for d in dirnames if d not in SKIP_DIRS and not is_build_dir(d)]
        if "CMakeCache.txt" in filenames:  # a build tree, wherever it is called
            dirnames[:] = []
            continue
        if "CMakeLists.txt" in filenames:
            yield os.path.join(dirpath, "CMakeLists.txt")


def strip_comments(text):
    return re.sub(r"(?m)#.*$", "", text)


def foreach_items(text, var):
    """Items of every `foreach(<var> a b c ...)` in the text (literal words only)."""
    items = []
    for m in re.finditer(r"foreach\s*\(\s*" + re.escape(var) + r"\s+([^)]*)\)", text):
        items.extend(w for w in m.group(1).split() if not w.startswith("${"))
    return items


def registered_tests():
    names = {}
    for path in cmake_files():
        with open(path, encoding="utf-8", errors="replace") as f:
            text = strip_comments(f.read())
        for m in ADD_TEST.finditer(text):
            name = m.group(1)
            var = re.search(r"\$\{(\w+)\}", name)
            if var:
                for item in foreach_items(text, var.group(1)):
                    names[name.replace(var.group(0), item)] = path
            else:
                names[name] = path
    return names


def main(argv):
    tex_path = argv[1] if len(argv) > 1 else os.environ.get("AE_CATALOG_TEX", DEFAULT_TEX)
    try:
        with open(tex_path, encoding="utf-8") as f:
            tex = f.read()
    except OSError as e:
        print("check_test_catalog: cannot read %s: %s" % (tex_path, e), file=sys.stderr)
        return 2
    tex = re.sub(r"(?m)(?<!\\)%.*$", "", tex)  # LaTeX comments do not count as documentation
    documented = {m.group(1).replace("\\_", "_").strip() for m in TEXTTT.finditer(tex)}

    tests = registered_tests()
    if not tests:
        print("check_test_catalog: no add_test found under %s" % ROOT, file=sys.stderr)
        return 2
    missing = sorted(n for n in tests if n not in documented)
    unknown = sorted(n for n in documented if TEST_SHAPE.match(n) and n not in tests)
    if missing or unknown:
        for n in missing:
            print("MISSING in the catalogue: %s (registered in %s)" % (n, os.path.relpath(tests[n], ROOT)))
        for n in unknown:
            print("NOT REGISTERED but in the catalogue: %s" % n)
        print("test catalogue FAILED: %d missing, %d not registered (%s)"
              % (len(missing), len(unknown), tex_path))
        return 1
    print("test catalogue ok: %d tests" % len(tests))
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv))
