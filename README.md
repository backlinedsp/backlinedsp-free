English · [Español](README.es.md)

# BacklineDSP Free

Free, open-source real-time plugin host for live sound: a channel rack with plugin chains (VST3, AU and CLAP), cues with MIDI recall, SHOW
mode and remote control from a phone or tablet. Designed for mouse and touch screens, and for live use.

![BacklineDSP Free rack view: five channels with their plugins, faders and meters](docs/screenshots/rack-en.png)

**Status: beta.** It is in use and being tested, but it may still change and have bugs. Import your sessions with care and
keep backups before a live show. A paid edition will exist; this edition, **BacklineDSP Free**, is free of charge and open
source.

## What the Free edition includes

- Channels and plugins with no limit on how many, with serial and parallel chains, sends, sidechain and sums.
- Rack view and Chain view, its own plugin editor and per-channel settings.
- Cues with MIDI recall, SHOW mode that locks risky changes, and a panic button.
- Saved and loaded sessions (`.backline`); older `.wstage` sessions are imported.
- One remote control client (web) connected at a time.
- Windows and macOS.

## Screenshots

<table>
  <tr>
    <td width="70%" valign="top">
      <img src="docs/screenshots/plugin-en.png" alt="Plugin screen: the plugin's own editor inside the app, with the channel chain on the left."><br>
      <sub>Plugin screen: the plugin's own editor inside the app, with the channel chain on the left.</sub>
    </td>
    <td width="30%" rowspan="2" valign="top" align="center">
      <img src="docs/screenshots/remote-en.png" alt="The web remote on a phone: faders, mute and solo."><br>
      <sub>The web remote on a phone: faders, mute and solo.</sub>
    </td>
  </tr>
  <tr>
    <td valign="top">
      <img src="docs/screenshots/chain-en.png" alt="Chain view: two plugins in parallel, a sidechain from another channel and sends to buses."><br>
      <sub>Chain view: two plugins in parallel, a sidechain from another channel and sends to buses.</sub>
    </td>
  </tr>
</table>

## Documentation

The user manual is currently in Spanish.

- [User manual](docs/manual/README.md): installation, first sound, plugins and chains, cues, SHOW, remote control,
  shortcuts, common problems and the limits of this edition.
- [Legal notice](DISCLAIMER.md) and [terms of use](TERMS.md).
- [Third-party notices](THIRD_PARTY_NOTICES.md): the licenses of the libraries included.

## Build

You need **CMake 3.25 or later**, Git, an internet connection for the first `configure` (fixed-version dependencies are
downloaded automatically with `FetchContent`) and Python 3 to package. The first build takes a while because it compiles
JUCE.

### Windows

Visual Studio 2022 (or its Build Tools) with the C++ workload and the Windows SDK.

```text
cmake --preset win-msvc
cmake --build --preset win-msvc
ctest --preset win-msvc
```

With `bash tools/build.sh --preset win-msvc` the three steps run together, with a lock (so two builds do not run at the
same time) and a check for free memory. The executables end up in `build/win-msvc/`.

### macOS

Xcode 15 or later (the full app, not only the Command Line Tools). Minimum target: macOS 13.3.

```text
cmake --preset mac-clang
cmake --build --preset mac-clang
```

### Web remote

The remote control (`remote-ui/`) needs Node 22 or later. It is built with `-DBACKLINEDSP_BUILD_REMOTE_UI=ON`.

### Packages

`bash tools/package.sh --preset win-msvc` builds the portable `.zip` (and the installer if you have Inno Setup 6);
`bash tools/package.sh --preset mac-clang` builds the `.dmg`. Packages built this way are not signed.

## Structure

| Folder | Contents |
|---|---|
| `core/` | engine: audio, graph, plugin hosting, sessions, cues, protocol and interface |
| `free/` | the BacklineDSP Free application |
| `remote-ui/` | the web remote |
| `i18n/` | language catalogs |
| `cmake/`, `third_party/` | dependencies and CMake modules |
| `tools/` | build and packaging scripts |
| `docs/manual/` | the user manual |

## Roadmap

- [x] Channel rack with plugin chains (VST3, AU and CLAP)
- [x] Cues with MIDI recall and SHOW mode
- [x] Remote control from a phone or tablet
- [x] Windows and macOS installers
- [ ] A new interface, clearer and easier to use on stage
- [ ] Support for community-made extensions

Ideas? Write to **soporte@backlinedsp.com**.

## License

BacklineDSP Free is released under the **GNU Affero General Public License v3.0 (AGPLv3)**. The full text is in the license
file at the root of the repository. Third-party libraries keep their own licenses, listed in
[THIRD_PARTY_NOTICES.md](THIRD_PARTY_NOTICES.md).

## Support

Write to **soporte@backlinedsp.com**. Before reporting a bug, check the common-problems chapter of the manual.
