"""The language files' format (noxsdl/res/lang/*.txt), read and written for l10n.py and
csf_fallback.py. The program's own reader is noxcore's strings/lang_file.cpp: the two read alike.

    # The header: comment lines (a "#" first on its line).
    [section]
    name = text
    name = text @ok
    name[part] = text

An entry's key is its section, a separator ('.' for NoX Core's own text, ':' for the game's csf
labels) and its name: under [hud.quickbar], "spell_set = ..." is hud.quickbar.spell_set; under
[modifier.db], "ArmorQuality2Desc = ..." is modifier.db:ArmorQuality2Desc. An entry before any
heading, or after "[]", has no section (its key is its name). "[part]" after a name gives one of
an entry's several texts (a plural's [one] [few] [many] [other]; a csf label's [0] [1] ...; an
adjective's [f] [n] [pl]).

Tags, at a line's end after a space: @ok (a native speaker checked it), @stale (the English
changed since it was translated), and in csf files a noun's gender @m @f @n @pl. An entry's tags
are its lines' together (the tools write them on its first line).

Escapes, in names and texts: \\n a new line, \\t a tab, \\s a space (a text's spaces at either end
need it: the line is trimmed), \\\\ a backslash, \\@ an @ (a text whose last word starts with @),
\\= \\[ \\] \\# those characters in a name. Any other backslash stays as it is.
"""
import re

ESCAPES = {"n": "\n", "t": "\t", "s": " ", "\\": "\\", "@": "@", "=": "=", "[": "[", "]": "]", "#": "#"}
TAG_RX = re.compile(r"(?:^|[ \t])@([a-z]+)$")
TAG_ORDER = ["m", "f", "n", "pl", "ok", "stale"]


def unescape(s):
    out, i = [], 0
    while i < len(s):
        if s[i] == "\\" and i + 1 < len(s) and s[i + 1] in ESCAPES:
            out.append(ESCAPES[s[i + 1]])
            i += 2
        else:
            out.append(s[i])
            i += 1
    return "".join(out)


def escape_text(s):
    out = []
    for i, ch in enumerate(s):
        if ch == "\\": out.append("\\\\")
        elif ch == "\n": out.append("\\n")
        elif ch == "\t": out.append("\\t")
        elif ch == " " and (i == 0 or i == len(s) - 1): out.append("\\s")
        else: out.append(ch)
    e = "".join(out)
    # A last word that would read as a tag: its @ escaped.
    m = re.search(r"(?:^|[ \t])(@[a-z]+)$", e)
    if m:
        e = e[:m.start(1)] + "\\" + e[m.start(1):]
    return e


def escape_name(s):
    out = []
    for i, ch in enumerate(s):
        if ch == "\\": out.append("\\\\")
        elif ch == "\n": out.append("\\n")
        elif ch == "\t": out.append("\\t")
        elif ch == " ": out.append("\\s")
        elif ch in "=[]": out.append("\\" + ch)
        elif ch == "#" and i == 0: out.append("\\#")
        else: out.append(ch)
    return "".join(out)


def _unescaped_positions(s, chars):
    """The positions of `chars` in s that no backslash escapes."""
    pos, i = [], 0
    while i < len(s):
        if s[i] == "\\" and i + 1 < len(s):
            i += 2
            continue
        if s[i] in chars:
            pos.append(i)
        i += 1
    return pos


def parse(text, sep, tags_allowed):
    """The file's lines: [{'key', 'section', 'name', 'part' (None or str), 'text', 'tags' (list),
    'line'}] in order, and the errors ("line: why")."""
    out, errors = [], []
    if text.startswith("﻿"):
        text = text[1:]
    section = ""
    for n, raw in enumerate(text.split("\n"), 1):
        line = raw.strip(" \t\r")
        if not line or line.startswith("#"):
            continue
        if line.startswith("["):
            closes = _unescaped_positions(line, "]")
            if not closes or closes[-1] != len(line) - 1:
                errors.append(f"{n}: a heading without its ']'")
                continue
            section = unescape(line[1:-1])
            continue
        eq = _unescaped_positions(line, "=")
        if not eq:
            errors.append(f"{n}: not 'name = text'")
            continue
        raw_name, value = line[:eq[0]].strip(" \t"), line[eq[0] + 1:].strip(" \t")
        part = None
        if raw_name.endswith("]"):
            br = _unescaped_positions(raw_name, "[]")
            if len(br) >= 2 and br[-1] == len(raw_name) - 1 and raw_name[br[-2]] == "[":
                part = unescape(raw_name[br[-2] + 1:-1])
                raw_name = raw_name[:br[-2]].rstrip(" \t")
        name = unescape(raw_name)
        if not name:
            errors.append(f"{n}: no name before '='")
            continue
        tags = []
        while True:
            m = TAG_RX.search(value)
            if not m:
                break
            tags.insert(0, m.group(1))
            value = value[:m.start()].rstrip(" \t")
        bad = [t for t in tags if t not in tags_allowed]
        if bad:
            errors.append(f"{n}: unknown tag{'s' if len(bad) > 1 else ''} {', '.join('@' + t for t in bad)}")
            tags = [t for t in tags if t in tags_allowed]
        key = section + sep + name if section else name
        out.append({"key": key, "section": section, "name": name, "part": part, "text": unescape(value),
                    "tags": tags, "line": n})
    return out, errors


def split_key(key, sep):
    """(section, name): NoX Core's keys at their last '.', csf labels at their first ':'."""
    if sep == ".":
        i = key.rfind(".")
    else:
        i = key.find(sep)
    return ("", key) if i < 0 else (key[:i], key[i + 1:])


def sort_key(s):
    return (s.lower(), s)


def render(header, entries, sep):
    """The file's text: `header` (comment lines), then each entry (key, [(part or None, text)],
    tags) under its section, sections and names sorted."""
    by_section = {}
    for key, parts, tags in entries:
        sec, name = split_key(key, sep)
        by_section.setdefault(sec, []).append((name, parts, tags))
    lines = list(header)
    for sec in sorted(by_section, key=sort_key):
        if lines:
            lines.append("")
        if sec:
            lines.append("[" + escape_name(sec) + "]")
        for name, parts, tags in sorted(by_section[sec], key=lambda e: sort_key(e[0])):
            tag_text = "".join(" @" + t for t in sorted(set(tags), key=TAG_ORDER.index))
            for i, (part, text) in enumerate(parts):
                head = escape_name(name) + ("" if part is None else "[" + escape_name(part) + "]")
                body = escape_text(text)
                lines.append(f"{head} = {body}{tag_text if i == 0 else ''}".rstrip(" "))
    return "\n".join(lines) + "\n"


def header_of(text):
    """A file's header: its comment lines before the first heading or entry."""
    if text.startswith("﻿"):
        text = text[1:]
    out = []
    for raw in text.split("\n"):
        line = raw.rstrip("\r")
        if line.startswith("#"):
            out.append(line)
        elif line.strip():
            break
    return out


def order_problems(text, sep):
    """Where a file's sections or names aren't in the tools' order (each section once, sorted; its
    names sorted, each entry's lines together): ["line: why"]."""
    problems = []
    lines, _ = parse(text, sep, set(TAG_ORDER))
    seen_sections, last_sec, last_name = set(), None, None
    for e in lines:
        sec = e["section"]
        if sec != last_sec:
            if sec in seen_sections:
                problems.append(f"{e['line']}: [{sec}] given again")
            elif last_sec is not None and sort_key(sec) < sort_key(last_sec):
                problems.append(f"{e['line']}: [{sec}] out of order (after [{last_sec}])")
            seen_sections.add(sec)
            last_sec, last_name = sec, None
        if last_name is not None and e["name"] != last_name and sort_key(e["name"]) < sort_key(last_name):
            problems.append(f"{e['line']}: {e['key']} out of order (after {last_name})")
        last_name = e["name"]
    return problems
