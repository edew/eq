#!/usr/bin/env python3
"""TigerStyle rule 8 checker: the restricted preprocessor.

Counts, per file, the conditional-compilation directives that are not an
include guard, and reports every function-like macro, token paste (##),
stringize (#x) and variadic macro. Exit status 1 if any directive lacks a
justification comment (a comment on the line above or on the directive line)
or any forbidden macro form is found.

usage: check_preprocessor.py [dir-or-file ...]   (default: WinQuake QW/client QW/server)
"""
import os
import re
import sys

CONDITIONAL = re.compile(r"^\s*#\s*(if|ifdef|ifndef|elif)\b(.*)$")
DEFINE = re.compile(r"^\s*#\s*define\s+(\w+)(\()?(.*)$")
GUARD = re.compile(r"^\s*#\s*ifndef\s+(\w+_H)\s*$")


def source_files(paths):
    for path in paths:
        if os.path.isfile(path):
            yield path
            continue
        for directory, _, names in os.walk(path):
            for name in sorted(names):
                if name.endswith((".h", ".cpp")):
                    yield os.path.join(directory, name)


def logical_lines(text):
    lines = text.split("\n")
    index = 0
    while index < len(lines):
        start = index
        joined = lines[index]
        while joined.rstrip().endswith("\\") and index + 1 < len(lines):
            index += 1
            joined = joined.rstrip()[:-1] + " " + lines[index]
        yield start, joined, lines
        index += 1


def check(path):
    with open(path, encoding="latin-1") as handle:
        text = handle.read()
    conditionals = []
    problems = []
    for start, line, lines in logical_lines(text):
        number = start + 1
        match = CONDITIONAL.match(line)
        if match:
            guard = GUARD.match(line)
            if guard and start + 1 < len(lines) and re.match(
                r"^\s*#\s*define\s+" + guard.group(1) + r"\s*$", lines[start + 1]
            ):
                continue  # include guard
            justified = "//" in line or (start > 0 and lines[start - 1].lstrip().startswith("//"))
            conditionals.append((number, line.strip(), justified))
            continue
        match = DEFINE.match(line)
        if match:
            if match.group(2):
                problems.append((number, "function-like macro " + match.group(1)))
            body = match.group(3)
            body_code = re.sub(r'"(\\.|[^"\\])*"', '""', body)
            if "##" in body_code:
                problems.append((number, "token pasting in " + match.group(1)))
            elif re.search(r"(?<!#)#\s*\w", body_code) and match.group(2):
                problems.append((number, "stringizing in " + match.group(1)))
            if "..." in body_code or "__VA_ARGS__" in body_code:
                problems.append((number, "variadic macro " + match.group(1)))
    return conditionals, problems


def main():
    paths = sys.argv[1:] or ["WinQuake", "QW/client", "QW/server"]
    total = 0
    failed = False
    for path in sorted(source_files(paths)):
        conditionals, problems = check(path)
        for number, line, justified in conditionals:
            total += 1
            print("%s:%d: %s%s" % (path, number, line, "" if justified else "  [UNJUSTIFIED]"))
            failed = failed or not justified
        for number, message in problems:
            print("%s:%d: %s" % (path, number, message))
            failed = True
    print("conditional directives (excluding include guards): %d" % total)
    print("preprocessor check: %s" % ("FAIL" if failed else "ok"))
    return 1 if failed else 0


if __name__ == "__main__":
    sys.exit(main())
