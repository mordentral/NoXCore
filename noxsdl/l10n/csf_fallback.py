#!/usr/bin/env python3
"""The game's own text where a player's nox.csf lacks it: NoX Core's fallback tables.

The game looks its text up in nox.csf by label ("GUIRank.c:LivesHeading"); a label the loaded csf
lacks shows as the bare label. Translations made for older releases (the Russian fan csfs) lack
the labels later releases added (the quests' splash and secret texts, the vote and rank screens),
so NoX Core supplies them in the player's language: noxsdl/res/lang/csf_<lang>.txt, read once at
start (StringTable's fallback). A csf in the player's language keeps its own text; one in another
language (an English install with Language = ru) takes the file's text over its own, so the files
cover every label the English csf has. English needs no file.

usage: python -I noxsdl/l10n/csf_fallback.py <command> [args]

  missing LANG --english EN.csf --csf A.csf [B.csf ...] [-o FILE]
        a worksheet of the labels EN.csf has and at least one of LANG's csfs lacks, whose entry in
        csf_LANG.txt is missing or stale (the English changed): each label's English, to translate
        after its '='. The worksheet holds the English: keep it out of the repository.
  apply LANG FILE [--reviewed]
        merge a filled worksheet into csf_LANG.txt (entries it doesn't name are kept as they are,
        hand fixes included); each flagged "mt" unless --reviewed or its #@ line says otherwise.
  check [--english EN.csf [--csf LANG=A.csf ...]]
        every csf_*.txt readable, each text with the English's format codes (%s, %d ...), new lines
        and tabs (its #@ line lists the codes). With --english: every label is the English csf's and
        its hash and codes are current; with --csf too: every label LANG's csfs lack has an entry.
        Each forms_*.txt too: readable, beside its csf_LANG.txt, every label one csf_LANG.txt has
        (and with --english the English csf), genders m, f, n or pl, adjectives with three forms.
  stats [--english EN.csf --csf LANG=A.csf ...]
        entries and machine translations per language (and the labels each csf lacks).

The file: a header, then per label
    #@ <hash> [mt]: <codes>
    <label> = <text>
<hash> is the English text's (FNV-1a of its UTF-8, l10n.py's), <codes> the English's format codes
in order (only those: the English text itself isn't kept), "mt" a machine translation not yet
checked by a native speaker. In a text \\n is a new line, \\t a tab, \\s a space at either end, \\\\ a
backslash; a label with several texts (the game picks one at random) gives each as <label>[N].

Beside a csf_LANG.txt, forms_LANG.txt (hand-written; only Russian so far) makes the item names
agree: "gender <label> = f|n|pl" for each noun that isn't masculine (an EquipDef's DESC) and
"form <label> = <f> | <n> | <pl>" for each adjective before it (quality, material), whose
csf_LANG.txt text is the masculine. noxcore strings/item_name.cpp applies it.

Reading csf files: untrusted input. Run with -I; the files are only read.
"""
import os
import re
import struct
import sys
from collections import OrderedDict

HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.normpath(os.path.join(HERE, "..", ".."))
LANG_DIR = os.path.join(ROOT, "noxsdl", "res", "lang")

LANGUAGES = OrderedDict([("ru", "Русский (Russian)"), ("ko", "한국어 (Korean)"),
                         ("zh", "简体中文 (Simplified Chinese)")])
# The exe's printf directives in csf text (wide sprintf: %s %S %ls %d %i %u %x %c %f, widths).
CODE_RX = re.compile(r"%[-+#0]*(?:\d+|\*)?(?:\.(?:\d+|\*))?(?:hh|h|ll|l|I64)?[diouxXeEfgGcCsSp%]")


# ----------------------------------------------------------------------------- csf reading

def cp1251(u, shift=0):
    """A unit of a Windows-1251-byte file (the Russian fan csfs) as its letter: its byte moved back
    `shift` places within its block of 64 first (string_table.hpp's LegacyText)."""
    if 0x80 <= u <= 0xFF:
        base = u & 0xC0
        b = base + ((u - base - shift) % 64)
        try:
            return bytes([b]).decode("cp1251")
        except UnicodeDecodeError:
            return chr(b)
    return chr(u)


# Russian letters' frequencies per thousand, А-Я (string_table.cpp's cp1251Shift).
RU_PER_MILLE = [80.1, 15.9, 45.4, 17.0, 29.8, 84.5, 9.4, 16.5, 73.5, 12.1, 34.9, 44.0, 32.1, 67.0, 109.7, 28.1,
                47.3, 54.7, 62.6, 26.2, 2.6, 9.7, 4.8, 14.4, 7.3, 3.6, 0.4, 19.0, 17.4, 3.2, 6.4, 20.1]


def cp1251_shift(counts):
    """The rotation under which the counts of U+00C0-U+00FF read most like Russian."""
    import math
    score = [math.log(RU_PER_MILLE[i % 32] / 1000.0) + math.log(0.1 if i < 32 else 0.9) for i in range(64)]
    best, best_score = 0, None
    for k in range(64):
        sc = sum(counts[v] * score[(v + 64 - k) % 64] for v in range(64))
        if best_score is None or sc > best_score:
            best, best_score = k, sc
    return best


def read_csf(path):
    """{label lowered: (label, [(text, extra)])}, the header's language: as the game reads it (the
    first entry of a label wins; text cut at a NUL, its whitespace collapsed)."""
    with open(path, "rb") as f:
        d = f.read()
    if d[:4] != b" FSC":
        raise ValueError(f"{path}: not a csf file")
    ver = struct.unpack_from("<I", d, 4)[0]
    p = 20
    lang = 0
    if ver >= 2:
        lang = struct.unpack_from("<I", d, p)[0]
        p += 4
    raw_entries = []
    while p + 4 <= len(d):
        if d[p:p + 4] != b" LBL":
            raise ValueError(f"{path}: expected LBL at {p}")
        p += 4
        count, n = struct.unpack_from("<II", d, p)
        p += 8
        label = d[p:p + n].decode("latin-1")
        p += n
        variants = []
        for _ in range(count):
            tag = d[p:p + 4][::-1].decode("latin-1")
            p += 4
            length = struct.unpack_from("<I", d, p)[0]
            p += 4
            units = list(struct.unpack_from(f"<{length}H", d, p))
            p += 2 * length
            extra = ""
            if tag.endswith("W"):
                m = struct.unpack_from("<I", d, p)[0]
                extra = d[p + 4:p + 4 + m].decode("latin-1")
                p += 4 + m
            variants.append((units, tag in ("Str ", "StrW"), extra))
        raw_entries.append((label, variants))
    # (string_table.cpp's tagsSwapped: most texts read as nothing but U+F800 up: the other way round)
    def decode(units, inverted):
        out = []
        for u in units:
            c = (~u) & 0xFFFF if inverted else u
            if u == 0 or c == 0:
                break
            out.append(c)
        return out
    nonempty = allhigh = 0
    for _, vs in raw_entries:
        for units, inv, _ in vs:
            s = decode(units, inv)
            if s:
                nonempty += 1
                allhigh += all(c >= 0xF800 for c in s)
    swapped = nonempty > 0 and allhigh * 2 > nonempty
    decoded = []
    high = letters = 0
    counts = [0] * 64
    for label, vs in raw_entries:
        texts = []
        for units, inv, extra in vs:
            s = decode(units, inv != swapped)
            for c in s:
                if 0x41 <= c <= 0x5A or 0x61 <= c <= 0x7A:
                    letters += 1
                elif 0xC0 <= c <= 0xFF:
                    counts[c - 0xC0] += 1
                    if c not in (0xD7, 0xF7):
                        high += 1
                        letters += 1
            texts.append((s, extra))
        decoded.append((label, texts))
    # (guessLegacyCodepage: a fan file's letters as Windows-1251 bytes; never one of languages 6, 8)
    legacy = lang not in (6, 8) and high >= 50 and high * 100 >= letters * 25
    shift = cp1251_shift(counts) if legacy else 0
    table = OrderedDict()
    for label, texts in decoded:
        key = label.lower()
        if key in table:
            continue
        table[key] = (label, [(collapse("".join(cp1251(c, shift) if legacy else chr(c) for c in s
                                                if not 0xD800 <= c <= 0xDFFF)), extra) for s, extra in texts])
    return table, lang


def collapse(s):
    """The game's whitespace pass (string_table.cpp's collapseWhitespace)."""
    out = []
    prev, line_start = "￿", True
    for c in s:
        if c == " ":
            if prev != " " and not line_start:
                out.append(c)
                line_start = False
                prev = c
        elif c in "\n\t":
            if prev == " ":
                out.pop()
            out.append(c)
            line_start, prev = True, c
        else:
            out.append(c)
            line_start, prev = False, c
    if prev == " ":
        out.pop()
    return "".join(out)


# ----------------------------------------------------------------------------- the fallback files

def fnv(s):
    h = 2166136261
    for b in s.encode("utf-8"):
        h ^= b
        h = (h * 16777619) & 0xFFFFFFFF
    return f"{h:08x}"


def english_hash(texts):
    """The hash of a label's English: its texts joined by U+001F."""
    return fnv("\x1f".join(texts))


def codes(s):
    """What a translation keeps exactly: the format codes in order, then the new lines and tabs."""
    return CODE_RX.findall(s) + ["\\n"] * s.count("\n") + ["\\t"] * s.count("\t")


def codes_text(cs):
    return " ".join(cs)


def unescape(s):
    out, i = [], 0
    while i < len(s):
        if s[i] == "\\" and i + 1 < len(s) and s[i + 1] in "nts\\":
            out.append({"n": "\n", "t": "\t", "s": " ", "\\": "\\"}[s[i + 1]])
            i += 2
        else:
            out.append(s[i])
            i += 1
    return "".join(out)


def escape(s):
    out = []
    for i, ch in enumerate(s):
        if ch == "\\": out.append("\\\\")
        elif ch == "\n": out.append("\\n")
        elif ch == "\t": out.append("\\t")
        elif ch == " " and (i == 0 or i == len(s) - 1): out.append("\\s")
        else: out.append(ch)
    return "".join(out)



def parse_file(path):
    """{label lowered: {'label', 'hash', 'mt', 'codes', 'texts': {n: text}, 'line'}}, errors; as
    csf_fallback.cpp reads it."""
    entries, errors = OrderedDict(), []
    pending = None
    with open(path, encoding="utf-8") as f:
        text = f.read()
    if text.startswith("﻿"):
        text = text[1:]
    for n, raw in enumerate(text.split("\n"), 1):
        line = raw.strip(" \t\r")
        if not line:
            continue
        if line.startswith("#@"):
            m = re.match(r"#@\s+([0-9a-f]{8})((?:\s+\w+)*)\s*:(.*)$", line)
            if not m:
                errors.append(f"{n}: a '#@' line without an 8-digit hash and ':'")
                pending = None
                continue
            pending = (m.group(1), "mt" in m.group(2).split(), m.group(3).split())
            continue
        if line.startswith("#"):
            continue
        if " = " not in line and not line.endswith(" ="):
            errors.append(f"{n}: not 'label = text'")
            continue
        label, _, val = line.partition(" =")
        label, val = label.strip(), unescape(val.strip(" \t\r"))
        index = 0
        m = re.match(r"^(.*)\[(\d+)\]$", label)
        if m:
            label, index = m.group(1), int(m.group(2))
        if not label or any(c <= " " or c > "~" for c in label):
            errors.append(f"{n}: bad label {label!r}")
            continue
        e = entries.get(label.lower())
        if e is None:
            if pending is None:
                errors.append(f"{n}: {label} has no '#@' line before it")
                continue
            e = entries[label.lower()] = {"label": label, "hash": pending[0], "mt": pending[1],
                                          "codes": pending[2], "texts": {}, "line": n}
        if index in e["texts"]:
            errors.append(f"{n}: {label}[{index}] given twice")
        e["texts"][index] = val
        pending = None
    return entries, errors


def file_path(code):
    return os.path.join(LANG_DIR, f"csf_{code}.txt")


def forms_path(code):
    return os.path.join(LANG_DIR, f"forms_{code}.txt")


def parse_forms(path):
    """{label lowered: ('gender', label, g)} / ('form', label, [f, n, pl]), errors; as
    csf_fallback.cpp's parseWordForms reads it."""
    entries, errors = OrderedDict(), []
    with open(path, encoding="utf-8") as f:
        text = f.read()
    if text.startswith("\ufeff"):
        text = text[1:]
    for n, raw in enumerate(text.split("\n"), 1):
        line = raw.strip(" \t\r")
        if not line or line.startswith("#"):
            continue
        m = re.match(r"^(\S+)[ \t]+(\S+)[ \t]*=(.*)$", line)
        if not m:
            errors.append(f"{n}: not 'gender <label> = <g>' or 'form <label> = <f> | <n> | <pl>'")
            continue
        kind, label, value = m.group(1), m.group(2), m.group(3).strip(" \t")
        if any(c <= " " or c > "~" for c in label):
            errors.append(f"{n}: bad label {label!r}")
            continue
        key = (kind, label.lower())
        if key in entries:
            errors.append(f"{n}: {label}: {kind} given twice")
            continue
        if kind == "gender":
            if value not in ("m", "f", "n", "pl"):
                errors.append(f"{n}: {label}: gender {value!r} (m, f, n or pl)")
                continue
            entries[key] = ("gender", label, value)
        elif kind == "form":
            forms = [x.strip(" \t") for x in value.split("|")]
            if len(forms) != 3 or not all(forms):
                errors.append(f"{n}: {label}: not three forms (feminine | neuter | plural)")
                continue
            entries[key] = ("form", label, forms)
        else:
            errors.append(f"{n}: {kind!r}: not gender or form")
    return entries, errors


def write_file(code, entries):
    total = len(entries)
    mt = sum(1 for e in entries.values() if e["mt"])
    name = LANGUAGES.get(code, code)
    status = ("machine translation, not yet reviewed by a native speaker" if mt == total and total else
              f"{total - mt} of {total} entries reviewed; those flagged \"mt\" are machine translations")
    lines = [
        f"# The game's own text in NoX Core's translation: {name}",
        f"# Status: {status}.",
        "# Over the csf's text when the csf in use isn't in this language (an English install), else",
        "# only for a label it lacks (its own text wins). Written by",
        "# noxsdl/l10n/csf_fallback.py (missing / apply; hand fixes are kept). Each entry is",
        "# \"label = text\" after a \"#@ <hash> [mt]: <codes>\" line: <hash> is the English text's, <codes>",
        "# its format codes, new lines and tabs, which the text must keep. \"mt\" marks a machine",
        "# translation (drop it once a native speaker has checked it). \\n is a new line, \\t a tab, \\s",
        "# a space at either end.",
        "",
    ]
    last = None
    for key in sorted(entries, key=lambda k: (k.split(":")[0], k)):
        e = entries[key]
        area = key.split(":")[0]
        if last is not None and area != last:
            lines.append("")
        last = area
        lines.append(f"#@ {e['hash']}{' mt' if e['mt'] else ''}:{(' ' + codes_text(e['codes'])) if e['codes'] else ''}")
        idx = sorted(e["texts"])
        for i in idx:
            suffix = f"[{i}]" if len(idx) > 1 or i else ""
            lines.append(f"{e['label']}{suffix} = {escape(e['texts'][i])}")
    with open(file_path(code), "w", encoding="utf-8", newline="\n") as f:
        f.write("\n".join(lines) + "\n")


def check_entry(e, english=None):
    """A fallback entry's problems: its texts' codes against its #@ line's (and the English's)."""
    problems = []
    want = e["codes"]
    if english is not None:
        texts = [t for t, _ in english[1]]
        if english_hash(texts) != e["hash"]:
            problems.append(f"{e['label']}: stale (the English changed)")
        if codes(texts[0]) != want:
            problems.append(f"{e['label']}: the #@ line's codes {want} aren't the English's {codes(texts[0])}")
        if sorted(e["texts"]) != list(range(len(texts))):
            problems.append(f"{e['label']}: {len(e['texts'])} texts, the English has {len(texts)}")
        for i, t in e["texts"].items():
            if i < len(texts) and codes(texts[i]) != codes(t):
                problems.append(f"{e['label']}[{i}]: codes {codes(t)} differ from the English's {codes(texts[i])}")
        return problems
    for i, t in e["texts"].items():
        if i == 0 and codes(t) != want:
            problems.append(f"{e['label']}: codes {codes(t)} differ from the English's {want}")
        elif i and sorted(CODE_RX.findall(t)) != sorted(c for c in want if c.startswith("%")):
            problems.append(f"{e['label']}[{i}]: format codes {CODE_RX.findall(t)} differ from the English's")
        if not t:
            problems.append(f"{e['label']}: empty")
    return problems


# ----------------------------------------------------------------------------- commands

def take(args, flag, many=False):
    if flag not in args:
        return [] if many else None
    i = args.index(flag)
    if many:
        vals = []
        j = i + 1
        while j < len(args) and not args[j].startswith("-"):
            vals.append(args[j])
            j += 1
        del args[i:j]
        return vals
    v = args[i + 1]
    del args[i:i + 2]
    return v


def lacking(english, csfs):
    """The labels (lowered) the English has and at least one of `csfs` lacks, in the English's order."""
    tables = [read_csf(p)[0] for p in csfs]
    return [k for k in english if any(k not in t for t in tables)], tables


def cmd_missing(args):
    out = take(args, "-o")
    en_path = take(args, "--english")
    csfs = take(args, "--csf", many=True)
    code = args[0]
    english = read_csf(en_path)[0]
    labels, tables = lacking(english, csfs)
    p = file_path(code)
    have = parse_file(p)[0] if os.path.exists(p) else {}
    lines = [f"# csf fallback worksheet ({code}): translate each text after its '=' (keep every %s / %d,",
             "# new line (\\n) and tab), then: python -I noxsdl/l10n/csf_fallback.py apply "
             f"{code} <this file>.", "# It holds the English csf's text: never commit it.", ""]
    count = 0
    for k in labels:
        label, variants = english[k]
        texts = [t for t, _ in variants]
        t = have.get(k)
        if t is not None and t["hash"] == english_hash(texts):
            continue
        count += 1
        lacks = [os.path.basename(c) for c, tb in zip(csfs, tables) if k not in tb]
        lines.append(f"# lacked by {', '.join(lacks)}{'  (stale: the English changed)' if t else ''}")
        for i, s in enumerate(texts):
            lines.append(f"# en{'[' + str(i) + ']' if len(texts) > 1 else ''}: {escape(s)}")
        lines.append(f"#@ {english_hash(texts)} mt:{(' ' + codes_text(codes(texts[0]))) if codes(texts[0]) else ''}")
        for i in range(len(texts)):
            lines.append(f"{label}{'[' + str(i) + ']' if len(texts) > 1 else ''} = ")
        lines.append("")
    text = "\n".join(lines) + "\n"
    if out:
        with open(out, "w", encoding="utf-8", newline="\n") as f:
            f.write(text)
        print(f"{code}: {len(labels)} labels lacking, {count} to translate: {out}")
    else:
        sys.stdout.reconfigure(encoding="utf-8")
        print(text)
    return 0


def cmd_apply(args):
    reviewed = "--reviewed" in args
    args = [a for a in args if a != "--reviewed"]
    code, sheet = args[0], args[1]
    new, errs = parse_file(sheet)
    for e in errs:
        print(f"{sheet}: {e}")
    p = file_path(code)
    entries = parse_file(p)[0] if os.path.exists(p) else OrderedDict()
    applied, skipped = 0, []
    for k, e in new.items():
        if any(not t for t in e["texts"].values()):
            skipped.append(e["label"])
            continue
        if reviewed:
            e["mt"] = False
        problems = check_entry(e)
        if problems:
            print("\n".join(problems))
            errs.append(problems[0])
            continue
        entries[k] = e
        applied += 1
    write_file(code, entries)
    print(f"csf_{code}.txt: {applied} entries applied, {len(entries)} in all" +
          (f"; {len(skipped)} left empty: " + ", ".join(skipped[:10]) if skipped else ""))
    return 1 if errs else 0


def fallback_codes():
    return [c for c in LANGUAGES if os.path.exists(file_path(c))] + sorted(
        f[4:-4] for f in os.listdir(LANG_DIR)
        if re.match(r"^csf_[a-z]{2,3}\.txt$", f) and f[4:-4] not in LANGUAGES)


def forms_codes():
    return sorted(f[6:-4] for f in os.listdir(LANG_DIR) if re.match(r"^forms_[a-z]{2,3}\.txt$", f))


def lang_csfs(specs):
    out = {}
    for s in specs:
        code, _, path = s.partition("=")
        out.setdefault(code, []).append(path)
    return out


def cmd_check(args):
    en_path = take(args, "--english")
    per_lang = lang_csfs(take(args, "--csf", many=True))
    english = read_csf(en_path)[0] if en_path else None
    failures = []
    for code in fallback_codes():
        entries, errs = parse_file(file_path(code))
        failures += [f"csf_{code}.txt:{e}" for e in errs]
        for k, e in entries.items():
            if english is not None and k not in english:
                failures.append(f"csf_{code}.txt: {e['label']}: no such label in the English csf")
                continue
            failures += [f"csf_{code}.txt: {p}" for p in check_entry(e, english[k] if english else None)]
        if english is not None and code in per_lang:
            labels, _ = lacking(english, per_lang[code])
            gone = [english[k][0] for k in labels if k not in entries]
            if gone:
                failures.append(f"csf_{code}.txt: {len(gone)} labels its csfs lack have no entry: {', '.join(gone[:10])}")
    for code in forms_codes():
        name = f"forms_{code}.txt"
        if not os.path.exists(file_path(code)):
            failures.append(f"{name}: no csf_{code}.txt beside it (its words are that file's)")
            continue
        texts, _ = parse_file(file_path(code))
        forms, errs = parse_forms(forms_path(code))
        failures += [f"{name}:{e}" for e in errs]
        for (kind, k), (_, label, value) in forms.items():
            if k not in texts:
                failures.append(f"{name}: {label}: no such label in csf_{code}.txt")
            if english is not None and k not in english:
                failures.append(f"{name}: {label}: no such label in the English csf")
    for f in failures:
        print(f)
    print(f"csf fallbacks: {', '.join(fallback_codes()) or 'none'}; forms: {', '.join(forms_codes()) or 'none'}: " +
          ("clean" if not failures else f"{len(failures)} problems"))
    return 1 if failures else 0


def cmd_stats(args):
    en_path = take(args, "--english")
    per_lang = lang_csfs(take(args, "--csf", many=True))
    english = read_csf(en_path)[0] if en_path else None
    if english is not None:
        print(f"English csf: {len(english)} labels")
    for code in sorted(set(fallback_codes()) | set(per_lang)):
        p = file_path(code)
        entries = parse_file(p)[0] if os.path.exists(p) else {}
        mt = sum(1 for e in entries.values() if e["mt"])
        line = f"{code}: {len(entries)} entries, {mt} machine translated"
        if english is not None and code in per_lang:
            labels, tables = lacking(english, per_lang[code])
            each = ", ".join(f"{os.path.basename(c)} {sum(1 for k in english if k not in t)}"
                             for c, t in zip(per_lang[code], tables))
            line += f"; {len(labels)} labels lacking in at least one csf ({each})"
        print(line)
    return 0


def main(argv):
    if not argv or argv[0] in ("-h", "--help", "help"):
        print(__doc__)
        return 0
    cmd, args = argv[0], list(argv[1:])
    commands = {"missing": cmd_missing, "apply": cmd_apply, "check": cmd_check, "stats": cmd_stats}
    if cmd not in commands:
        print(__doc__)
        return 2
    return commands[cmd](args)


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))
