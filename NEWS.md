English · [Español](NEWS.es.md)

# What's new in BacklineDSP Free 0.10.0-beta.31

BacklineDSP is a plugin host for live sound: it loads your VST3 or CLAP plugins (and AU on macOS) in chains, with cues, solos,
headphone monitoring and control from a phone or tablet. This version is a **beta**: it works, but it can still fail. If
something fails, tell us.

## About this beta

0.10.0-beta.31 replaces beta.30. The main change: **the interface now comes in English and Spanish**. The packages for this
version are **unsigned**.

## What's new since beta.30

### The interface in English and Spanish

- **Settings › Language** lets you choose English or Spanish for the whole interface. When you confirm, only the interface
  restarts: the engine keeps running and the audio does not cut. The change is blocked while SHOW mode is on and while a
  session is being saved, opened or created.
- The web remote has its own language row. It changes at once and only on that device. You can also open the remote with
  `?lang=en` (or `?lang=es`) in its address.
- On first start the app uses the language of your system if it is English or Spanish; if your system is in another
  language, it starts in English. You can force one with `--lang=en` or `--lang=es` on the command line.
- The «?» help texts, the chain's node-type sheet, the menus, the warnings and the engine's messages (session loading,
  device errors, the reason for an audio dropout, latency measurement) follow the interface language.
- A new session is called «Untitled» in English and «Sin título» in Spanish, and so are the other default names the app
  creates («Channel 3», «Group 1», «New plugin»). Names you already saved are yours and are not translated.
- Numbers follow the language: «3.77 ms» in English, «3,77 ms» in Spanish. You can type a value with a comma or a point in
  either language, on the desktop and in the remote.
- The English text has **not** been reviewed by a native speaker yet. If something reads wrong, tell us.

### Fixes

- A fader value typed with a comma and read by a screen reader («−3,5») was read as «−3»; it is now read in full. Text that
  is not a number no longer sets the control to 0: it is ignored.
- Some accessible names with an accent («Añadir plugin», «Función bloqueada») reached screen readers garbled; they now
  arrive correctly.
- On macOS, «Quit» from the Dock and shutting down the computer now ask about unsaved changes, like File › Quit. Not yet
  tested on a Mac.

## License: AGPLv3

BacklineDSP Free is under the GNU Affero General Public License v3 (AGPLv3). The text is in [LICENSE](LICENSE). Third-party
licenses, including the GPLv3 text that still applies to the ASIO SDK, are in [THIRD_PARTY_NOTICES.md](THIRD_PARTY_NOTICES.md).

## Known limits

- **Unsigned packages.** Windows (SmartScreen) or macOS may show a warning when you install. That is expected for an
  unsigned beta.
- **Audio interface.** This version has not been tested with a real audio interface. Dropouts, latency and recovery after
  losing the interface must be confirmed on your own system.
- **English.** Not reviewed by a native speaker. The access keys (Alt+letter) of the menu bar are still the Spanish ones in
  English.
- **Manual.** The manual is still in Spanish only.
- **macOS.** Not tested on a Mac in this version.

## Where to write

If something does not work as described, write to **soporte@backlinedsp.com** with the exact text of the warning, the time
and what you were doing. If you can, attach the diagnostic report (see chapter 7 of the manual, in Spanish).
