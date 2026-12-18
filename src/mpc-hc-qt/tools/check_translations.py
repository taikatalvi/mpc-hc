#!/usr/bin/env python3
"""Checks the catalogs in translations/ against the reference (Russian) one.

Every catalog must contain exactly the reference msgids, and a translation
must keep the placeholders (%1, %n, ...), the HTML tags and the file dialog
filter patterns of its source string.

Usage: check_translations.py [language code ...]   (default: all catalogs)
"""
import glob
import os
import re
import sys

HERE = os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "translations")
ENTRY = re.compile(r'msgid ((?:"(?:[^"\\]|\\.)*"\s*)+)msgstr ((?:"(?:[^"\\]|\\.)*"\s*)+)')
PIECE = re.compile(r'"((?:[^"\\]|\\.)*)"')


def load(path):
    text = open(path, encoding="utf-8").read()
    entries = {}
    for match in ENTRY.finditer(text):
        source = "".join(PIECE.findall(match.group(1)))
        target = "".join(PIECE.findall(match.group(2)))
        if source:
            entries[source] = target
    return entries


def tokens(text):
    found = re.findall(r"%\d|%n|</?[a-z0-9]+(?: [^>]*)?>|\(\*[^)]*\)|;;|\\n|PORT|https?://[^\s<\"\\]+", text)
    # Sentence punctuation after a URL belongs to the language.
    return sorted(item.rstrip(".,") if item.startswith("http") else item for item in found)


def main():
    reference = load(os.path.join(HERE, "mpc-hc-qt.ru.po"))
    codes = sys.argv[1:]
    paths = ([os.path.join(HERE, "mpc-hc-qt.%s.po" % code) for code in codes] if codes
             else sorted(glob.glob(os.path.join(HERE, "mpc-hc-qt.*.po"))))
    failed = False
    for path in paths:
        name = os.path.basename(path)
        if not os.path.exists(path):
            print("%s: missing" % name)
            failed = True
            continue
        entries = load(path)
        problems = []
        for source in reference:
            if source not in entries:
                problems.append("missing: %s" % source[:60])
            elif not entries[source]:
                problems.append("empty: %s" % source[:60])
            elif tokens(source) != tokens(entries[source]):
                problems.append("placeholders differ: %s" % source[:60])
        for source in entries:
            if source not in reference:
                problems.append("unknown msgid: %s" % source[:60])
        print("%s: %s" % (name, "ok" if not problems else "%d problem(s)" % len(problems)))
        for problem in problems[:20]:
            print("    " + problem)
        failed = failed or bool(problems)
    return 1 if failed else 0


if __name__ == "__main__":
    sys.exit(main())
