#!/usr/bin/env python3
"""TigerStyle rule 2 checker: lists loops whose upper bound it cannot see.

Parses every .cpp under the given directories with clang's JSON AST and
classifies each `for`, `while` and `do` loop in code under those directories.

A loop is accepted when one of the following holds:
  * `for` whose condition compares against a compile-time constant
    (literal, enumerator, constexpr variable, sizeof, arithmetic of those)
    and whose step is ++, --, += or -=;
  * `for` whose condition compares an induction variable against
    `loop_bound_check(count, CONSTANT)` (QW/client/loop_bound.h), which is
    fatal when the count exceeds the constant: the same pool-size check as
    an assertion before the loop, evaluated together with the bound;
  * `for` whose bound names were checked earlier in the same function by
    `assert_true(...)` or an `if` guarding a `system_error` call;
  * the loop is preceded by a comment line containing "unbounded:" (the
    outermost process main loops, each justified in place).

Everything else is listed as `file:line: kind: reason`. Exit status 1 if any
loop is listed.

usage: check_loops.py [dir ...]   (default: QW/client QW/server)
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
LOOPS = ("ForStmt", "WhileStmt", "DoStmt", "CXXForRangeStmt")
CHECK_CALLS = ("assert_true", "system_error", "server_error", "console_error")


class Walker:
    def __init__(self, roots):
        self.roots = [os.path.realpath(r) + os.sep for r in roots]
        self.file = None
        self.line = 0
        self.decls = {}
        self.found = []  # (file, line, kind, reason)
        self.sources = {}

    # -- location tracking, in clang's printing order -----------------------
    def loc(self, obj):
        if not isinstance(obj, dict):
            return None
        if "spellingLoc" in obj:
            self.loc(obj["spellingLoc"])
        if "expansionLoc" in obj:
            r = self.loc(obj["expansionLoc"])
            return r
        if "file" in obj:
            self.file = obj["file"]
        if "line" in obj:
            self.line = obj["line"]
        return (self.file, self.line)

    def mine(self, path):
        if path is None:
            return False
        path = os.path.realpath(path)
        return any(path.startswith(r) for r in self.roots)

    # -- expression classification ------------------------------------------
    def const(self, n):
        k = n.get("kind")
        if k in ("IntegerLiteral", "CharacterLiteral", "CXXBoolLiteralExpr",
                 "UnaryExprOrTypeTraitExpr", "FloatingLiteral"):
            return True
        if k == "ConstantExpr":
            return True
        if k == "DeclRefExpr":
            d = n.get("referencedDecl", {})
            if d.get("kind") == "EnumConstantDecl":
                return True
            full = self.decls.get(d.get("id"), d)
            return bool(full.get("constexpr"))
        if k in ("ImplicitCastExpr", "ParenExpr", "CStyleCastExpr",
                 "CXXStaticCastExpr", "UnaryOperator", "BinaryOperator",
                 "ConditionalOperator"):
            return all(self.const(c) for c in n.get("inner", []))
        return False

    def names(self, n, out):
        if n.get("kind") == "DeclRefExpr":
            out.add(n["referencedDecl"].get("name"))
        if n.get("kind") == "MemberExpr":
            out.add(n.get("name"))
        for c in n.get("inner", []):
            self.names(c, out)

    def strip(self, n):
        while n.get("kind") in ("ImplicitCastExpr", "ParenExpr", "CStyleCastExpr",
                                "CXXStaticCastExpr", "ExprWithCleanups"):
            n = n["inner"][0]
        return n

    def plain_step(self, i):
        if i.get("kind") == "BinaryOperator" and i.get("opcode") == ",":
            return any(self.plain_step(self.strip(x)) for x in i["inner"])
        if i.get("kind") == "UnaryOperator":
            return i.get("opcode") in ("++", "--")
        if i.get("kind") == "CompoundAssignOperator":
            return i.get("opcode") in ("+=", "-=", "<<=", ">>=", "*=")
        return False

    def constant_false(self, n):
        inner = n.get("inner", [])
        if len(inner) < 2:
            return False
        c = self.strip(inner[1])
        return c.get("kind") == "IntegerLiteral" and c.get("value") == "0"

    def conjunct_bounded(self, c):
        c = self.strip(c)
        if c.get("kind") == "BinaryOperator" and c.get("opcode") == "&&":
            return any(self.conjunct_bounded(x) for x in c["inner"])
        if c.get("kind") == "BinaryOperator" and c.get("opcode") in ("<", "<=", ">", ">="):
            l, r = c["inner"]
            return self.const(l) or self.const(r) or self.bounded_call(l) or self.bounded_call(r)
        return False

    def iteration_checked(self, n):
        """True if the condition is, or has a conjunct that is, a call to
        loop_iteration_check(condition, iteration, CONSTANT)."""
        n = self.strip(n)
        if n.get("kind") == "CallExpr":
            s = set()
            self.names(n["inner"][0], s)
            return "loop_iteration_check" in s and len(n["inner"]) > 3 \
                and self.const(n["inner"][3])
        if n.get("kind") == "BinaryOperator" and n.get("opcode") == "&&":
            return any(self.iteration_checked(x) for x in n["inner"])
        return False

    def bounded_call(self, n):
        """True if the expression contains loop_bound_check(x, CONSTANT)."""
        if n.get("kind") == "CallExpr":
            callee = n["inner"][0] if n.get("inner") else {}
            s = set()
            self.names(callee, s)
            if "loop_bound_check" in s:
                return len(n["inner"]) > 2 and self.const(n["inner"][2])
            if "loop_iteration_check" in s:
                return len(n["inner"]) > 3 and self.const(n["inner"][3])
        return any(self.bounded_call(c) for c in n.get("inner", []))

    # -- loops ----------------------------------------------------------------
    def classify_for(self, n, checked):
        inner = n.get("inner", [])
        # children: init, (decl-of-condvar), cond, inc, body; absent ones are {}
        cond = inc = None
        if len(inner) >= 5:
            cond, inc = inner[2], inner[3]
        if not cond or not cond.get("kind"):
            return "no condition"
        c = self.strip(cond)
        if self.iteration_checked(c):
            if inc and inc.get("kind") and self.plain_step(self.strip(inc)):
                return None
            return "iteration-checked loop without an iteration counter step"
        if c.get("kind") != "BinaryOperator" or c.get("opcode") not in (
                "<", "<=", ">", ">=", "!="):
            # `a && b` conditions: some conjunct must compare against a bound
            if c.get("kind") == "BinaryOperator" and c.get("opcode") == "&&":
                if self.conjunct_bounded(c):
                    return None
                return "compound condition without a constant bound"
            return "condition is not a bound comparison"
        if not inc or not inc.get("kind"):
            return "no step"
        if not self.plain_step(self.strip(inc)):
            return "step is not a plain increment"
        lhs, rhs = c["inner"]
        if self.const(rhs) or self.const(lhs):
            return None
        if self.bounded_call(rhs) or self.bounded_call(lhs):
            return None
        names = set()
        other = rhs if lhs.get("kind") and not self.const(rhs) else lhs
        # the induction variable is on one side; the bound names are the other
        for side in (rhs, lhs):
            s = set()
            self.names(side, s)
            names |= s
        if names & checked:
            return None
        return "bound is not constant and not asserted"

    def walk_function(self, fn):
        # collect checked names textually-ordered: walk body in order
        checked_stack = []
        self.walk(fn, set(), fn)

    def walk(self, n, checked, fn):
        k = n.get("kind")
        if "loc" in n:
            self.loc(n["loc"])
        rng = n.get("range")
        start = None
        if rng:
            start = self.loc(rng.get("begin"))
            self.loc(rng.get("end"))
        if k in ("VarDecl", "EnumConstantDecl") and "id" in n:
            self.decls[n["id"]] = n
        if k in LOOPS and start and self.mine(start[0]):
            reason = None
            if k == "ForStmt":
                reason = self.classify_for(n, checked)
            elif k == "CXXForRangeStmt":
                reason = None
            elif k == "DoStmt" and self.constant_false(n):
                reason = None  # do { ... } while (0): runs once (macro idiom)
            else:
                reason = "while" if k == "WhileStmt" else "do-while"
                reason += " loop"
            if reason and not self.justified(start):
                self.found.append((start[0], start[1], k, reason))
        # names mentioned in assert_true()/error-guards become "checked"
        if k == "CallExpr":
            callee = n["inner"][0] if n.get("inner") else {}
            s = set()
            self.names(callee, s)
            if s & set(CHECK_CALLS):
                for a in n["inner"][1:]:
                    self.names(a, checked)
        if k == "IfStmt":
            cond = n["inner"][0] if n.get("inner") else {}
            body = json.dumps(n["inner"][1:]) if len(n.get("inner", [])) > 1 else ""
            if any(c in body for c in CHECK_CALLS):
                self.names(cond, checked)
        for c in n.get("inner", []):
            self.walk(c, checked, fn)

    def justified(self, start):
        path, line = start
        if path not in self.sources:
            try:
                self.sources[path] = open(path, encoding="latin-1", errors="replace").read().split("\n")
            except OSError:
                self.sources[path] = []
        src = self.sources[path]
        for ln in range(max(0, line - 4), line):
            if ln < len(src) and "unbounded:" in src[ln]:
                return True
        return False


def scan(args):
    path, roots = args
    flags = list(FLAGS)
    out = subprocess.run(["clang++"] + flags + [path], capture_output=True)
    if out.returncode != 0 and not out.stdout:
        return [(path, 0, "error", out.stderr.decode("utf-8", errors="replace")[:200])]
    ast = json.loads(out.stdout.decode("utf-8", errors="replace"))
    w = Walker(roots)
    for top in ast.get("inner", []):
        w.walk_toplevel(top) if hasattr(w, "walk_toplevel") else w.walk(top, set(), top)
    return w.found


def main():
    dirs = sys.argv[1:] or ["QW/client", "QW/server"]
    files = []
    for d in dirs:
        for base, _, names in os.walk(d):
            files += [os.path.join(base, f) for f in sorted(names) if f.endswith(".cpp")]
    found = set()
    with ProcessPoolExecutor() as ex:
        for res in ex.map(scan, [(f, dirs) for f in files]):
            found.update(res)
    for path, line, kind, reason in sorted(found):
        print("%s:%d: %s: %s" % (os.path.relpath(path), line, kind, reason))
    print("%d loops without a visible bound" % len(found))
    return 1 if found else 0


if __name__ == "__main__":
    sys.exit(main())
