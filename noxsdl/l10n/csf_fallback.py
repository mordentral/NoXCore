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
        csf_LANG.txt is missing or tagged @stale: each label's English, to translate after its '='.
        The worksheet holds the English: keep it out of the repository.
  apply LANG FILE [--reviewed]
        merge a filled worksheet into csf_LANG.txt (entries it doesn't name are kept as they are,
        hand fixes, genders and forms included); each a machine translation unless --reviewed or
        its line ends in @ok.
  check [--english EN.csf [--csf LANG=A.csf ...]]
        every csf_*.txt readable and in the tools' order, no entry @stale, a label's texts numbered
        0 to N-1 with the same format codes, an adjective's forms all three; each label's format
        codes (%s, %d ...), new lines and tabs the same in every language's file. With --english:
        every label the English csf's, each text with its English's codes, as many texts; with
        --csf too: every label LANG's csfs lack has an entry.
  stale --was OLD.csf --english NEW.csf
        tag @stale, in every csf_*.txt, each label whose English differs between the two.
  format [LANG|all]
        rewrite csf_LANG.txt in the tools' order (its header kept, other comments dropped).
  stats [--english EN.csf --csf LANG=A.csf ...]
        entries, machine translations and stale ones per language (and the labels each csf lacks).

The file (noxsdl/l10n/langfile.py; CONTRIBUTING.md): a header, then "[section]" headings and
"name = text" lines, the label being section:name ("[modifier.db]", "ArmorQuality2Desc = ...");
a label with several texts (the game picks one at random) gives each as name[N]. An entry is a
machine translation unless tagged @ok; @stale: its English changed since. In a text \\n is a new
line, \\t a tab, \\s a space at either end, \\\\ a backslash.

Item names agree (csf_ru.txt so far; noxcore strings/item_name.cpp applies it): a noun that isn't
masculine (an EquipDef's DESC) is tagged with its gender, @f, @n or @pl; an adjective before it
(quality, material), whose text is the masculine, gives its other forms as name[f], name[n] and
name[pl].

Reading csf files: untrusted input. Run with -I; the files are only read.
"""
import os
import re
import struct
import sys
from collections import OrderedDict

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)  # (run with -I: this folder's langfile.py, the files' format, by its path)
import langfile  # noqa: E402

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

CSF_TAGS = {"ok", "stale", "m", "f", "n", "pl"}
GENDERS = ["m", "f", "n", "pl"]
FORM_PARTS = ["f", "n", "pl"]


def codes(s):
    """What a translation keeps exactly: the format codes in order, then the new lines and tabs."""
    return CODE_RX.findall(s) + ["\\n"] * s.count("\n") + ["\\t"] * s.count("\t")


def unescape(s):
    return langfile.unescape(s)


def escape(s):
    return langfile.escape_text(s)


def parse_text(text):
    """{label lowered: {'label', 'tags', 'texts': {n: text}, 'gender', 'forms': {f|n|pl: text},
    'line'}}, errors; as csf_fallback.cpp reads it."""
    entries, errors = OrderedDict(), []
    lines, errs = langfile.parse(text, ":", CSF_TAGS)
    errors += errs
    for e in lines:
        label, part, n = e["key"], e["part"], e["line"]
        if not label or any(c <= " " or c > "~" for c in label):
            errors.append(f"{n}: bad label {label!r}")
            continue
        k = label.lower()
        t = entries.get(k)
        if t is None:
            t = entries[k] = {"label": label, "tags": set(), "texts": {}, "gender": None, "forms": {}, "line": n}
        for g in [x for x in e["tags"] if x in GENDERS]:
            if t["gender"] not in (None, g):
                errors.append(f"{n}: {label}: two genders")
            t["gender"] = g
        t["tags"].update(x for x in e["tags"] if x not in GENDERS)
        if part is None or part.isdigit():
            index = int(part) if part else 0
            if part is not None and len(part) > 4:
                errors.append(f"{n}: {label}[{part}]: no such text")
                continue
            if index in t["texts"]:
                errors.append(f"{n}: {label}[{index}] given twice")
            t["texts"][index] = e["text"]
        elif part in FORM_PARTS:
            if part in t["forms"]:
                errors.append(f"{n}: {label}[{part}] given twice")
            t["forms"][part] = e["text"]
        else:
            errors.append(f"{n}: {label}[{part}]: not a text's number or f, n, pl")
    return entries, errors


def parse_file(path):
    with open(path, encoding="utf-8") as f:
        return parse_text(f.read())


def file_path(code):
    return os.path.join(LANG_DIR, f"csf_{code}.txt")


def default_header(code):
    name = LANGUAGES.get(code, code)
    return [
        f"# The game's own text (nox.csf's labels) in NoX Core's translation: {name}. UTF-8; written by",
        "# noxsdl/l10n/csf_fallback.py (missing, apply, format; hand fixes are kept).",
        "# Machine translation unless marked @ok (a native speaker checked it).",
        "# Over the csf's text when the csf in use isn't in this language (an English install), else only",
        "# for a label it lacks. [section], then \"name = text\": the label is section:name; name[0] [1] ...",
        "# a label's several texts. Keep the English's %s / %d codes, new lines and tabs. @stale: the",
        "# English changed since. \\n is a new line, \\t a tab, \\s a space at either end, \\\\ a backslash.",
    ]


FORMS_NOTE = [
    "# Item names agree: an item noun's gender @f @n @pl (@m, the default, isn't written), and an",
    "# adjective's [f] [n] [pl] forms beside its masculine text (the quality and material words).",
]


def render_items(entries):
    items = []
    for e in entries.values():
        idx = sorted(e["texts"])
        parts = [(f"{i}" if len(idx) > 1 or i else None, e["texts"][i]) for i in idx]
        parts += [(p, e["forms"][p]) for p in FORM_PARTS if p in e["forms"]]
        tags = sorted(e["tags"]) + ([e["gender"]] if e["gender"] and e["gender"] != "m" else [])
        items.append((e["label"], parts, tags))
    return items


def write_file(code, entries):
    p = file_path(code)
    header = []
    if os.path.exists(p):
        with open(p, encoding="utf-8") as f:
            header = langfile.header_of(f.read())
    if not header:
        header = default_header(code)
        if any(e["gender"] or e["forms"] for e in entries.values()):
            header += FORMS_NOTE
    with open(p, "w", encoding="utf-8", newline="\n") as f:
        f.write(langfile.render(header, render_items(entries), ":"))


def check_entry(e, english=None):
    """A fallback entry's problems: its texts (and with the English csf, against the English's)."""
    problems = []
    label = e["label"]
    if "stale" in e["tags"]:
        problems.append(f"{label}: stale (@stale: the English changed since)")
    if not e["texts"]:
        problems.append(f"{label}: no text (only forms)")
        return problems
    if sorted(e["texts"]) != list(range(len(e["texts"]))):
        problems.append(f"{label}: texts {sorted(e['texts'])}, not 0 to {len(e['texts']) - 1}")
    if e["forms"] and sorted(e["forms"]) != sorted(FORM_PARTS):
        problems.append(f"{label}: forms {sorted(e['forms'])}: give all of [f] [n] [pl]")
    for p, t in e["forms"].items():
        if not t:
            problems.append(f"{label}[{p}]: empty")
    first = e["texts"].get(0, "")
    for i, t in e["texts"].items():
        if not t:
            problems.append(f"{label}: empty")
        if i and sorted(CODE_RX.findall(t)) != sorted(CODE_RX.findall(first)):
            problems.append(f"{label}[{i}]: format codes {CODE_RX.findall(t)} differ from [0]'s {CODE_RX.findall(first)}")
    if english is not None:
        texts = [t for t, _ in english[1]]
        if sorted(e["texts"]) != list(range(len(texts))):
            problems.append(f"{label}: {len(e['texts'])} texts, the English has {len(texts)}")
        for i, t in e["texts"].items():
            if i < len(texts) and codes(texts[i]) != codes(t):
                problems.append(f"{label}[{i}]: codes {codes(t)} differ from the English's {codes(texts[i])}")
    return problems


def cross_problems(tables):
    """Without the English csf: each label's codes (format codes, new lines, tabs) the same in every
    language's file that has it, text by text (each file kept to the English's: they must agree)."""
    problems = []
    labels = {}
    for code, entries in tables.items():
        for k, e in entries.items():
            labels.setdefault(k, []).append((code, e))
    for k, have in labels.items():
        if len(have) < 2:
            continue
        for i in sorted({i for _, e in have for i in e["texts"]}):
            seen = {}
            for code, e in have:
                if i in e["texts"]:
                    seen.setdefault(tuple(codes(e["texts"][i])), []).append(code)
            if len(seen) > 1:
                each = "; ".join(f"{'/'.join(cs)}: {list(c)}" for c, cs in seen.items())
                problems.append(f"{have[0][1]['label']}[{i}]: the languages' codes differ ({each})")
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
             f"{code} <this file>. End a line with @ok for a text a native speaker wrote or checked.",
             "# It holds the English csf's text: never commit it.", ""]
    count = 0
    last_sec = None
    for k in labels:
        label, variants = english[k]
        texts = [t for t, _ in variants]
        t = have.get(k)
        if t is not None and "stale" not in t["tags"]:
            continue
        count += 1
        sec, name = langfile.split_key(label, ":")
        if sec != last_sec:
            lines += ["[" + langfile.escape_name(sec) + "]"]
            last_sec = sec
        lacks = [os.path.basename(c) for c, tb in zip(csfs, tables) if k not in tb]
        lines.append(f"# lacked by {', '.join(lacks)}{'  (stale: the English changed)' if t else ''}")
        for i, s in enumerate(texts):
            lines.append(f"# en{'[' + str(i) + ']' if len(texts) > 1 else ''}: {escape(s)}")
        for i in range(len(texts)):
            lines.append(f"{langfile.escape_name(name)}{'[' + str(i) + ']' if len(texts) > 1 else ''} = ")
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
        if not e["texts"] or any(not t for t in e["texts"].values()):
            skipped.append(e["label"])
            continue
        e["tags"] = {"ok"} if reviewed or "ok" in e["tags"] else set()
        old = entries.get(k)
        if old is not None:
            # (the gender and the forms kept unless the worksheet gives them)
            e["gender"] = e["gender"] or old["gender"]
            e["forms"] = e["forms"] or old["forms"]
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


def cmd_stale(args):
    """Tags @stale every label whose English differs between two English csfs (a new release's)."""
    was = read_csf(take(args, "--was"))[0]
    now = read_csf(take(args, "--english"))[0]
    changed = {k for k in now if k in was and [t for t, _ in was[k][1]] != [t for t, _ in now[k][1]]}
    for code in fallback_codes():
        entries, errs = parse_file(file_path(code))
        if errs:
            print(f"csf_{code}.txt: {len(errs)} unreadable lines: left as it is")
            continue
        tagged = [k for k in changed if k in entries and "stale" not in entries[k]["tags"]]
        for k in tagged:
            entries[k]["tags"].add("stale")
        if tagged:
            write_file(code, entries)
        print(f"csf_{code}.txt: {len(tagged)} tagged @stale")
    return 0


def cmd_format(args):
    codes_ = fallback_codes() if not args or args[0] == "all" else args
    bad = 0
    for code in codes_:
        entries, errs = parse_file(file_path(code))
        if errs:
            print(f"csf_{code}.txt: {len(errs)} unreadable lines, left as it is: " + "; ".join(errs[:5]))
            bad += 1
            continue
        write_file(code, entries)
        print(f"csf_{code}.txt: {len(entries)} entries, in the tools' order")
    return 1 if bad else 0


def fallback_codes():
    return [c for c in LANGUAGES if os.path.exists(file_path(c))] + sorted(
        f[4:-4] for f in os.listdir(LANG_DIR)
        if re.match(r"^csf_[a-z]{2,3}\.txt$", f) and f[4:-4] not in LANGUAGES)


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
    tables = {}
    for code in fallback_codes():
        name = f"csf_{code}.txt"
        with open(file_path(code), encoding="utf-8") as f:
            text = f.read()
        entries, errs = parse_text(text)
        tables[code] = entries
        failures += [f"{name}:{e}" for e in errs]
        order = langfile.order_problems(text, ":")
        if order:
            failures += [f"{name}:{p}" for p in order[:5]]
            failures.append(f"{name}: not in the tools' order ({len(order)} places): "
                            f"run `python -I noxsdl/l10n/csf_fallback.py format {code}`")
        for k, e in entries.items():
            if english is not None and k not in english:
                failures.append(f"{name}: {e['label']}: no such label in the English csf")
                continue
            failures += [f"{name}: {p}" for p in check_entry(e, english[k] if english else None)]
        if english is not None and code in per_lang:
            labels, _ = lacking(english, per_lang[code])
            gone = [english[k][0] for k in labels if k not in entries]
            if gone:
                failures.append(f"{name}: {len(gone)} labels its csfs lack have no entry: {', '.join(gone[:10])}")
    if english is None:
        failures += cross_problems(tables)
    for f in failures:
        print(f)
    forms = [c for c, t in tables.items() if any(e["gender"] or e["forms"] for e in t.values())]
    print(f"csf fallbacks: {', '.join(fallback_codes()) or 'none'} (item-name forms: {', '.join(forms) or 'none'}): " +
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
        mt = sum(1 for e in entries.values() if "ok" not in e["tags"])
        stale = sum(1 for e in entries.values() if "stale" in e["tags"])
        line = f"{code}: {len(entries)} entries, {mt} machine translated, {stale} stale"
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
    commands = {"missing": cmd_missing, "apply": cmd_apply, "check": cmd_check, "stats": cmd_stats,
                "stale": cmd_stale, "format": cmd_format}
    if cmd not in commands:
        print(__doc__)
        return 2
    return commands[cmd](args)


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))
