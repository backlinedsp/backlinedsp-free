English · [Español](NEWS.es.md)

# What's new in BacklineDSP Free 0.10.0-beta.30

BacklineDSP is a plugin host for live sound: it loads your VST3 or CLAP plugins (and AU on macOS) in chains, with cues, solos,
headphone monitoring and control from a phone or tablet. This version is a **beta**: it works, but it can still fail. If
something fails, tell us.

## About this beta

0.10.0-beta.30 replaces beta.29. It clarifies what the app warns about when something goes wrong, and it changes how the
faders move (see below). The packages for this version are **unsigned**.

The application's interface is currently in Spanish; labels are quoted as shown, with a translation in parentheses.

## What's new since beta.29

### Clearer warnings

- If a plugin gives an internal error, the warnings list says which plugin it is and what it was doing (for example,
  «… dio un error interno al mostrar un valor» ("… gave an internal error while displaying a value")). It appears in
  amber and does not open the list by itself. Audio keeps running.
- The engine's internal error appears at most once per minute for each part of the engine.
- Warnings name the plugin or the channel («EQ voz», «Canal 2») instead of internal codes.
- The message «Se han quitado los solos» (solos cleared) says whether the cause was the monitor output or the audio device.
- A plugin or channel with a fault stops showing red when you remove or replace it.

### Faders that move only with the fader cap

- A click on the track of a fader no longer moves it. The value changes when you grab the fader cap and drag it.
- The mouse wheel over a fader raises or lowers it (1 dB, or 0.1 dB with Shift).
- This affects the faders in the Rack, the Chain, headphone monitoring and the web remote. It is checked with automated
  tests, not yet by hand with mouse and touch screen. The parameters on the plugin screen still jump on a click; that
  change is still pending.

### More robust

- A plugin that fails to load no longer loses the values of a recall that arrives at that moment.
- If the audio interface disconnects for a moment and then comes back by itself, what you changed in the meantime is kept
  when the sound returns, and the solos stay on. This was tested with a test engine; not yet with a real interface.
- An error when retrying to open the interface after losing it no longer stops the engine (not tested with a real loss).

### macOS

- In macOS, the menu bar commands («Guardar» (Save), «Dispositivo» (Device), «Pánico» (Panic)) are available again, and the
  «Pánico» menu switches to «Desactivar pánico» (Disable panic) when panic is active. Not yet tested on a Mac.

### Other changes

- The indicator in the top bar is no longer truncated with four-digit cue numbers or large text.
- On Windows, the data folder can be in a path with non-Latin characters (for example, a user name in another alphabet).
  Checked with automated tests of those paths.
- The manual explains these warnings in the chapters on [audio cuts](docs/manual/20-cortes-de-audio.md) and
  [common problems](docs/manual/07-problemas-frecuentes.md). Those chapters are currently in Spanish.

## License: AGPLv3

BacklineDSP Free moves from the GPLv3 to the GNU Affero General Public License v3 (AGPLv3). The text is in
[LICENSE](LICENSE). Third-party licenses, including the GPLv3 text that still applies to the ASIO SDK, are in
[THIRD_PARTY_NOTICES.md](THIRD_PARTY_NOTICES.md).

## Known limits

- **Unsigned packages.** Windows (SmartScreen) or macOS may show a warning when you install. That is expected for an
  unsigned beta.
- **Audio interface.** This version has not been tested with a real audio interface. Dropouts, latency and recovery after
  losing the interface must be confirmed on your own system.
- **Third-party plugins.** Plugin errors were tested with a test plugin built to fail, not with commercial plugins that
  really fail.
- **Plugin screen.** The parameters still jump on a click (see Faders above).
- **macOS.** Not tested on a Mac in this version.

## Where to write

If something does not work as described, write to **soporte@backlinedsp.com** with the exact text of the warning, the time
and what you were doing. If you can, attach the diagnostic report (see chapter 7 of the manual).
