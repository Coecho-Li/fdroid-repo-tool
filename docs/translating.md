# Translating fdroid-repo-tool

`fdroid-repo-tool` and `fdroid-repo-client` use gettext PO catalogs at runtime.
The source code only contains a stable message-key → English source table;
every other language is loaded from `po/<locale>.po`, so new languages can be
added without recompiling.

Weblate hosts the translations (see the project's Weblate component). The
component settings are:

| Setting | Value |
|---|---|
| File format | Gettext PO |
| File mask | `po/*.po` |
| Base file for new translations | `po/fdroid-repo-tool.pot` |
| Monolingual translations | No (standard gettext PO) |

## Message format

Each entry has three fields:

```po
#: src/i18n.cpp
msgctxt "common.yes"
msgid "Yes"
msgstr "是"
```

- `msgctxt` is the stable message key used by the code. Never translate or
  rename it.
- `msgid` is the English source text shown to translators. Do not edit it in
  a translation file; update the source table and regenerate the POT instead.
- `msgstr` is the translation. An empty `msgstr` falls back to the English
  `msgid` at runtime.

Some messages contain `{}` placeholders (C++ `std::format` style), for example
`common.count`: keep every placeholder and keep them in the same order as the
English source. Weblate's built-in format check may not understand unnamed
`{}` placeholders, so translators should copy the English placeholder layout
verbatim. Do not add, remove, or reorder braces.

## Updating the source strings

1. Edit the `kTable[]` entries in `src/i18n.cpp` (key → English text). Keys
   must remain unique and stable; changing an existing English text changes
   the `msgid` and makes existing translations fuzzy in Weblate, so prefer
   keeping the English wording unless it is actually wrong.
2. Regenerate the template and validate every catalog:

   ```bash
   python3 scripts/i18n_extract.py --write-pot
   python3 scripts/i18n_extract.py --check
   ```

   `--write-pot` rewrites `po/fdroid-repo-tool.pot`. `--check` verifies that
   the POT is current, that `po/zh_CN.po` translates every key with the
   expected English `msgid`, and that any other `po/*.po` only uses known keys
   with matching `msgid`s. It runs in CI.

The initial Chinese catalog `po/zh_CN.po` is kept complete; other catalogs
managed by Weblate may be partial. Missing or empty entries fall back to
English. Do not edit `po/fdroid-repo-tool.pot` by hand.

## Runtime discovery

At runtime the tool discovers every `*.po` file in the first matching
directories (in order):

1. `$FRT_LOCALE_DIR` or `$FRT_PO_DIR`
2. `po/` and `locale/` next to the executable, its parent directory, and
   `../share/fdroid-repo-tool/po`
3. `/usr/local/share/fdroid-repo-tool/po` and
   `/usr/share/fdroid-repo-tool/po`
4. the build-tree and install-time `po/` directories baked in by CMake

All discovered catalogs appear automatically in the TUI/Web language
selectors and are accepted by `--lang` / `?lang=`. `en-US` is the built-in
source language and always available. A language tag such as `de`, `de-DE`,
or `pt_BR` maps to a catalog filename with `-` replaced by `_` (for example
`de.po`, `de_DE.po`, `pt_BR.po`); locale directories are searched in the order
above.

## Testing a new language locally

Without installing anything, drop a PO file into a temporary directory and
point the tools at it:

```bash
mkdir -p /tmp/frt-po
msginit --no-translator -l de --input=po/fdroid-repo-tool.pot \
        --output-file=/tmp/frt-po/de.po
# translate some msgstr values, then:
msgfmt --check -o /dev/null /tmp/frt-po/de.po
FRT_LOCALE_DIR=/tmp/frt-po fdroid-repo-tool --lang de --help
```

When a catalog is missing or incomplete the tool falls back to English
rather than failing.
