# Contributing to NoX Core

Bug reports and pull requests are welcome on GitHub. Please keep a change focused (one fix or
feature per pull request), build it on Windows or Linux as BUILDING.txt says, and run `ctest`
before you send it.

## Where code goes: keep `main.cpp` lean

`noxsdl/src/main.cpp` is the client's startup and frame loop. A feature keeps its work in its own
files and gives `main.cpp` as little as it can: one call where the frame needs it, not the
feature's logic inline. If a feature needs something built from the app each frame, make a
function for it in the feature's own file (the 3D view's frame is `drawWorld3D` in
`view3d_app.cpp`). The same goes for the other shared files (`app.hpp`, `map_view`,
`live_scene`): a getter or a field, not a feature's code.

## Text that players see: always through the translations

NoX Core shows its own text (menus, Options, the HUD, hosting screens, the map editor, the
Content Editor) in the player's language. The game's own text comes from the installed game's
nox.csf; NoX Core's comes from `noxsdl/res/lang/<code>.txt`, copied to a `lang` folder beside the
program. English is built in and is the source: every other language translates it.

**The rule: whoever adds or changes English text that a player sees updates every language file
in the same commit.** `ctest` (the `l10n_check` test) and the automatic build fail otherwise.

### Writing text in the code

Wrap the English where it is used, with a stable key (lower-case, dotted: `area.screen.name`),
with the macros of noxcore/include/noxcore/strings/l10n.hpp:

```cpp
w->text = NOX_TR("menus.main.game_modes", "Game Modes");          // const std::string&
ImGui::TextUnformatted(NOX_TRC("editor.props.none", "Nothing selected"));  // const char*
if (ImGui::Button(NOX_TRI("editor.common.save", "Save")))          // a Dear ImGui label: its id stays English
status(nox::l10n::format(NOX_TR("editor.status.saved", "Saved {name}"), {{"name", name}}));
text = nox::l10n::format(NOX_TRP("game.votes", "{n} vote", "{n} votes", n), {{"n", n}});
static constexpr nox::l10n::Key kNames[] = {NOX_TRK("options.weather.off", "Off"), ...};  // tables: tr(kNames[i])
```

- The key and the English must be string literals at the call site.
- Values go in named `{placeholders}`, never by gluing strings together, so a translation can put
  them in any order. Counted text uses `NOX_TRP` (each language has its own plural forms).
- Never pass translated text to printf as its format.
- Not translated: log lines, the developer console, command-line help, names from the game's files
  (things, maps, nox.csf labels) and text whose exact bytes a file format or the network needs
  (what is saved, sent to other players, compared or parsed). Text that is both shown and used as
  a key keeps its English as the key and is translated only where it is shown.

### Updating the languages

```
python noxsdl/l10n/l10n.py extract           # the English catalog, noxsdl/res/lang/en.txt
python noxsdl/l10n/l10n.py todo all -o work.txt   # what each language lacks or has stale
python noxsdl/l10n/l10n.py apply ru work.txt # once per language, after filling in work.txt
python noxsdl/l10n/l10n.py check             # must pass
```

`work.txt` lists each language's entries under a `#### <code>` line, each with its English in a
`# en:` comment: write the translation after each `name = ` (one line each; a plural has a line per
form).

### The language files' format

Every file in `noxsdl/res/lang` (NoX Core's own text, `<code>.txt`, and the game's own text in our
translation, `csf_<code>.txt`) is UTF-8 text in one format, read once when the program starts:

```
# The header: comment lines.
[menus.main]
game_modes = Spielmodi
quit = Beenden @ok

[game]
votes[one] = {n} Stimme
votes[other] = {n} Stimmen
```

- **Sections and names.** A `[section]` heading, then one `name = text` line per entry. The key is
  the section and the name: `game_modes` under `[menus.main]` is `menus.main.game_modes`. In the
  `csf_` files the section and the name are joined by `:` (`LivesHeading` under `[GUIRank.c]` is the
  game's label `GUIRank.c:LivesHeading`). Sections are sorted, and the names within each, so every
  language lists the same text in the same place; `l10n.py format` puts a file in that order and
  `check` fails when it isn't.
- **Several texts.** `name[part] = text`: a plural's forms `[one]`, `[few]`, `[many]`, `[other]` (each
  language its own); a game label with several texts (the game picks one at random) `[0]`, `[1]` ...;
  an adjective's other forms `[f]`, `[n]`, `[pl]` (below).
- **Tags** at the end of a line, after a space: `@ok`, a native speaker wrote or checked the entry
  (without it, an entry is a machine translation still to review); `@stale`, the English changed
  since it was translated (the program shows the English; `check` fails until it is translated again
  and the tag removed). An entry's tags are those of all its lines.
- **Escapes**, in texts and names: `\n` a new line, `\t` a tab, `\s` a space (a line is trimmed, so
  a space at either end of a text needs it), `\\` a backslash, `\@` an `@` (for a text whose last
  word would otherwise read as a tag), and `\=` `\[` `\]` `\#` for those characters in a name.
- Keep every `{placeholder}`, printf directive (`%d`, `%s`) and `##` id the English has, and in the
  `csf_` files every new line and tab too. The program never shows a translation whose printf
  directives differ from the English's (or, for the game's text, from the installed nox.csf's).
- No hashes, copies of the English or places in the code: en.txt, which `extract` writes, is the
  English. When `extract` finds a key's English changed from the en.txt it replaces, it tags that
  key `@stale` in every language in the same run; a new key shows as missing.

Item names in some languages agree in gender (Russian: "Прочная Кольчуга"). In `csf_ru.txt` an item
noun that isn't masculine carries its gender as a tag, `@f`, `@n` or `@pl`, and an adjective placed
before it (a quality or a material) gives its other forms beside its masculine text:

```
[modifier.db]
ArmorQuality2Desc = Прочный
ArmorQuality2Desc[f] = Прочная
ArmorQuality2Desc[n] = Прочное
ArmorQuality2Desc[pl] = Прочные
ChainTunicDesc = Кольчуга @f
```

`check` fails when a key is missing from a language, stale, or orphaned (no English any more), when
a translation's placeholders, printf directives, `##` ids or plural forms differ from the English's,
when a file isn't in the tools' order, and when new English appears in the UI code (the client, the
map editor and its model, the Content Editor) without `NOX_TR`. Text no player sees goes in
`noxsdl/l10n/lint_allow*.txt` with the reason. `noxsdl/l10n/csf_fallback.py check` does the same for
the `csf_` files.

### Adding a language

Copy `noxsdl/res/lang/en.txt` to `<code>.txt` (`de`, `pl`...: the two-letter code), replace its
header, translate each text, and run `check`. NoX Core picks the language from `Language = <code>`
in noxcore.cfg, else the language nox.csf is in, else the system's; a language without a file
shows English. Its letters must be in NoX Core's fonts: Latin, Cyrillic, Greek and Hangul are.
