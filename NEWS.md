English · [Español](NEWS.es.md)

# What's new in BacklineDSP Free 0.10.0-beta.33

BacklineDSP is a plugin host for live sound: it loads your VST3 or CLAP plugins (and AU on macOS) in chains, with cues, solos,
headphone monitoring and control from a phone or tablet. This version is a **beta**: it works, but it can still fail. If
something fails, tell us.

## About this beta

0.10.0-beta.33 replaces beta.32. It is a small version with three fixes, and it is the **release candidate for 0.10.0**: if
testing it turns up nothing, the same code will be published as 0.10.0. The packages for this version are **unsigned**.

## What's new since beta.32

### Fixes

- **OSC retries opening its port.** If the OSC port was taken by another program when the session loaded, applying the same
  settings again did not retry it; now it does.
- **SHOW mode bar of the Chain.** The latency label gets its colon back («CHANNEL LATENCY: 1.2 ms»). Outside SHOW mode the
  line does not change.
- **Plugin card.** The reason of a warning can no longer end up with a cut character when it is shortened.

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
