<!-- SPDX-FileCopyrightText: 2026 Thomas Stoll
     SPDX-License-Identifier: Apache-2.0 -->

# eng_i18n

Languages for the web interface. Requires: `eng_core`, `eng_web`.

## How translation works

Translations map the **English text** to the target language:

```json
{
  "_language": "Deutsch",
  "Save": "Speichern",
  "{used} of {total} used": "{used} von {total} belegt"
}
```

Missing entries stay English. The web interface translates everything it
shows: its own texts, module titles, setting labels and help, status labels,
messages from the device, and the texts of extension pages. Modules do not
call anything; they only write English texts. Placeholders are `{name}`.
C texts that a module passes on to the interface in another way (messages in
an API response, for example) are marked with `ENG_TEXT("...")` so that
`tools/check_i18n.py` finds them.

## Sources (later ones win)

1. Built-in catalogs: German for the whole engine
   (`i18n/engine_de.json`, `CONFIG_ENG_I18N_GERMAN`), plus catalogs a project
   adds with `eng_i18n_add_catalog()`.
2. A language file `languages/<code>.json` from the file source. With
   [`eng_i18n_storage`](../eng_i18n_storage) it is read from the SD card
   first, then from internal memory. A file can add a new language
   (`fil.json`) or change single texts of a built-in one (`de.json` with
   only the entries to replace).

Language files are uploaded with the file manager (Administration → Files,
folder `languages`). Invalid JSON is ignored and logged.

## Choosing the language

- The header has a language selector; each browser remembers its choice.
- Browsers without a choice use the device default: Settings → Language,
  initial value `CONFIG_ENG_I18N_DEFAULT_LANGUAGE` (default `en`).

## Project texts

```c
extern const char my_de_start[] asm("_binary_my_de_json_start");
extern const char my_de_end[] asm("_binary_my_de_json_end");

/* in init() of a module that lists "i18n" in depends */
eng_i18n_add_catalog("de", my_de_start, my_de_end - my_de_start);
```

Embed the file with `EMBED_TXTFILES`. In page scripts use `Engine.t('Text')`
or `Engine.t('{n} files', { n: 3 })`; in page HTML mark elements with
`data-t`. See `examples/minimal/main`.

## Checking translations

```powershell
python tools/check_i18n.py
python tools/check_i18n.py --project examples/minimal/main --catalog examples/minimal/main/i18n/demo_de.json
```

It collects every visible text from the web pages and the C sources and
lists texts without a German translation.

## API

| Route | Method | Access |
| --- | --- | --- |
| `/api/i18n/languages` | GET | public |
| `/api/i18n/catalog?lang=de` | GET | public |
| `/api/i18n/default` | POST `{"lang":"de"}` | login |
