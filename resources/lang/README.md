# ImgVw translations

Edit [messages.json](messages.json) in UTF-8. Each stable message ID has English (`en`) and Canadian French
(`fr-CA`) text. Keep numbered placeholders such as `{0}` in both translations. A tilde marks the mnemonic
letter. Windows uses an ampersand for that marker and GTK uses an underscore on buttons.
Shortcut labels are separate entries because GTK formats accelerators itself.

Run these commands from the repository root after changing text, the Windows template or the CMake project version.

```sh
python3 scripts/generate-localizations.py
python3 scripts/generate-localizations.py --check
```

Commit the generated files alongside the inputs so building the application does not require Python.
When Python is available, CTest runs the same check.

- [windows.rc2.in](windows.rc2.in) contains the Win32 layout, resource IDs and references to catalog entries.
  The generator writes `en.rc2` and `fr.rc2` as Windows-1252 with CRLF. Only text used by Windows must be
  representable in that encoding. Keep the Windows file version in `resources/ImgVw.rc` synchronized separately.
- [Messages.h](../../src/ui/gtk/Messages.h) contains UTF-8 message pairs. Use `Text(Messages::Welcome)` in GTK.
  Entries beginning with `Error` also translate existing English error details at the UI boundary. Keep those
  English values synchronized with the originating errors. Unknown native errors pass through unchanged.
