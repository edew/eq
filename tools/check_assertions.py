#!/usr/bin/env python3
"""TigerStyle rules 4, 5 and 7 checker: function length, assertion density and
[[nodiscard]].

Parses every .cpp under the given directories with clang's JSON AST. Every
function defined in a file under those directories (headers included, each
counted once however many translation units include it) is a function; every
call to assert_true() in its body is an assertion. assert_true itself is the
mechanism and is not counted as a function.

Also reports non-void functions that are not [[nodiscard]], and calls whose
non-void result is dropped without an explicit (void) cast.

Every function longer than --lines (default 60) lines, counted from the line of
its declaration to its closing brace after clang-format, is listed.

usage: check_assertions.py [--list] [--min N] [--lines N] [dir ...]   (default: WinQuake QW/client QW/server)
  --list   print every function with fewer than --min (default 2) assertions
Exit status 1 if a function is too long, the average is below 2, a non-void function lacks
[[nodiscard]], or a result is dropped.
"""
import json
import os
import subprocess
import sys
from concurrent.futures import ProcessPoolExecutor

FLAGS = ["-m32", "-msse2", "-mfpmath=sse", "--gcc-toolchain=/nonexistent",
         "-std=c++20", "-fno-exceptions", "-fno-rtti", "-nostdinc++",
         "-Isim", "-IQW/server", "-IQW/client", "-fsyntax-only",
         "-Xclang", "-ast-dump=json"]
STATEMENT_PARENTS = ("CompoundStmt", "CaseStmt", "DefaultStmt", "LabelStmt")
MECHANISM = ("assert_true",)


class Walker:
    def __init__(self, roots):
        self.roots = [os.path.realpath(r) + os.sep for r in roots]
        self.file = None
        self.line = 0
        self.functions = []
        self.dropped = []

    def loc(self, obj):
        if not isinstance(obj, dict):
            return None
        if "spellingLoc" in obj:
            self.loc(obj["spellingLoc"])
        if "expansionLoc" in obj:
            return self.loc(obj["expansionLoc"])
        if "file" in obj:
            self.file = obj["file"]
        if "line" in obj:
            self.line = obj["line"]
        return (self.file, self.line)

    def mine(self, path):
        path = os.path.realpath(path) if path else ""
        return any(path.startswith(r) for r in self.roots)

    @staticmethod
    def callee(node):
        callee = node["inner"][0]
        while callee.get("kind") in ("ImplicitCastExpr", "ParenExpr"):
            callee = callee["inner"][0]
        if callee.get("kind") == "DeclRefExpr":
            return callee["referencedDecl"].get("name")
        return None

    def walk(self, node, parent, index, current):
        if "loc" in node:
            self.loc(node["loc"])
        start = end = None
        if node.get("range"):
            start = self.loc(node["range"].get("begin"))
            end = self.loc(node["range"].get("end"))
        kind = node.get("kind")
        if kind == "FunctionDecl" and any(c.get("kind") == "CompoundStmt" for c in node.get("inner", [])):
            current = None
            if start and self.mine(start[0]) and node.get("name") not in MECHANISM:
                ret = node["type"]["qualType"].split("(")[0].strip()
                current = {"name": node["name"], "file": os.path.relpath(os.path.realpath(start[0])),
                           "line": start[1], "end": end[1], "asserts": 0, "void": ret == "void",
                           "nodiscard": False}
                self.functions.append(current)
        elif current is not None:
            if kind == "WarnUnusedResultAttr":
                current["nodiscard"] = True
            if kind == "CallExpr" and node.get("inner") and self.callee(node) == "assert_true":
                current["asserts"] += 1
        if kind == "WarnUnusedResultAttr" and current is not None:
            current["nodiscard"] = True
        if kind == "CallExpr" and parent is not None and start and self.mine(start[0]):
            pk = parent.get("kind")
            statement = (pk in STATEMENT_PARENTS or (pk == "IfStmt" and index >= 1)
                         or (pk == "ForStmt" and index in (0, 3, 4))
                         or (pk in ("WhileStmt", "DoStmt") and index >= 1 and not (pk == "DoStmt" and index == 1))
                         or (pk == "BinaryOperator" and parent.get("opcode") == "," and index == 0))
            if statement and node["type"]["qualType"] != "void" and node.get("inner") \
                    and self.callee(node) is not None and not self.callee(node).startswith("__builtin"):
                self.dropped.append((os.path.relpath(os.path.realpath(start[0])), start[1], self.callee(node)))
        for i, child in enumerate(node.get("inner", [])):
            self.walk(child, node, i, current)


def scan(args):
    path, roots = args
    out = subprocess.run(["clang++"] + FLAGS + [path], capture_output=True)
    if not out.stdout:
        return [], [], path
    walker = Walker(roots)
    for top in json.loads(out.stdout).get("inner", []):
        walker.walk(top, None, 0, None)
    return walker.functions, walker.dropped, None


def main():
    arguments = sys.argv[1:]
    listing = "--list" in arguments
    minimum = 2
    if "--min" in arguments:
        minimum = int(arguments[arguments.index("--min") + 1])
    lines_max = 60
    if "--lines" in arguments:
        lines_max = int(arguments[arguments.index("--lines") + 1])
    dirs = [a for a in arguments if not a.startswith("--") and not a.isdigit()] or ["WinQuake", "QW/client", "QW/server"]
    files = []
    for directory in dirs:
        for base, _, names in os.walk(directory):
            files += [os.path.join(base, n) for n in sorted(names) if n.endswith(".cpp")]
    functions = {}
    dropped = set()
    with ProcessPoolExecutor() as pool:
        for funcs, drops, failed in pool.map(scan, [(f, dirs) for f in files]):
            if failed:
                print("could not parse", failed)
            for f in funcs:
                key = (f["file"], f["line"], f["name"])
                if key not in functions or f["asserts"] > functions[key]["asserts"]:
                    functions[key] = f
            dropped.update(drops)
    values = sorted(functions.values(), key=lambda f: (f["file"], f["line"]))
    total = sum(f["asserts"] for f in values)
    if listing:
        for f in values:
            if f["asserts"] < minimum:
                print("%s:%d: %s: %d assertion(s), %d lines" % (f["file"], f["line"], f["name"], f["asserts"], f["end"] - f["line"] + 1))
    long_functions = [f for f in values if f["end"] - f["line"] + 1 > lines_max]
    for f in long_functions:
        print("%s:%d: %s: %d lines (more than %d)" % (f["file"], f["line"], f["name"], f["end"] - f["line"] + 1, lines_max))
    nonvoid = [f for f in values if not f["void"]]
    missing = [f for f in nonvoid if not f["nodiscard"] and f["name"] != "main"]
    for f in missing:
        print("%s:%d: %s: non-void function without [[nodiscard]]" % (f["file"], f["line"], f["name"]))
    for path, line, name in sorted(dropped):
        print("%s:%d: result of %s dropped without (void)" % (path, line, name))
    average = total / max(1, len(values))
    print("functions: %d  assertions: %d  average: %.2f" % (len(values), total, average))
    print("functions with fewer than %d assertions: %d" % (minimum, sum(1 for f in values if f["asserts"] < minimum)))
    print("non-void functions: %d  [[nodiscard]]: %d  missing: %d  dropped results: %d"
          % (len(nonvoid), len(nonvoid) - len(missing), len(missing), len(dropped)))
    longest = max(values, key=lambda f: f["end"] - f["line"] + 1)
    print("functions longer than %d lines: %d  longest: %s (%d lines)"
          % (lines_max, len(long_functions), longest["name"], longest["end"] - longest["line"] + 1))
    return 1 if (long_functions or average < 2 or missing or dropped) else 0


if __name__ == "__main__":
    sys.exit(main())
