English · [Español](NEWS.es.md)

# What's new in BacklineDSP Free 0.10.0-beta.32

BacklineDSP is a plugin host for live sound: it loads your VST3 or CLAP plugins (and AU on macOS) in chains, with cues, solos,
headphone monitoring and control from a phone or tablet. This version is a **beta**: it works, but it can still fail. If
something fails, tell us.

## About this beta

0.10.0-beta.32 replaces beta.31. It is a small version with three fixes. The packages for this version are **unsigned**.

## What's new since beta.31

### Fixes

- **Plugin screen:** a tap on a parameter's track no longer moves the value. Only the knob grabs and drags, without a jump.
  The mouse wheel moves 1 % per notch (0.1 % with Shift) or one step on discrete parameters, and a double click on the knob
  resets it to its default value. A switch toggles when you tap its knob.
- **Menu bar shortcuts follow the language.** In English the access keys are Alt+F, V, A and H; in Spanish they do not change.
- **Saving no longer fails if the file has just been written.** On Windows an antivirus or the indexer could hold the file
  for an instant and make saving a session or a preference fail; the app now retries for a few tenths of a second before
  reporting an error.

## License: AGPLv3

BacklineDSP Free is under the GNU Affero General Public License v3 (AGPLv3). The text is in [LICENSE](LICENSE). Third-party
licenses, including the GPLv3 text that still applies to the ASIO SDK, are in [THIRD_PARTY_NOTICES.md](THIRD_PARTY_NOTICES.md).

## Known limits

- **Unsigned packages.** Windows (SmartScreen) or macOS may show a warning when you install. That is expected for an
  unsigned beta.
- **Audio interface.** This version has not been tested with a real audio interface. Dropouts, latency and recovery after
  losing the interface must be confirmed on your own system.
- **English.** Not reviewed by a native speaker.
- **Manual.** The manual is still in Spanish only.
- **macOS.** Not tested on a Mac in this version.

## Where to write

If something does not work as described, write to **soporte@backlinedsp.com** with the exact text of the warning, the time
and what you were doing. If you can, attach the diagnostic report (see chapter 7 of the manual, in Spanish).
