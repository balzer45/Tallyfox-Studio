# Tallyfox Studio module for Bitfocus Companion

Control [Tallyfox Studio](../README.md) from Companion: Stream Deck buttons, tally, variables.

It is a fork of the Bitfocus **vMix** module
([companion-module-studiocoast-vmix](https://github.com/bitfocus/companion-module-studiocoast-vmix),
MIT licence, © Bitfocus AS, William Viker, Håkon Nessjøen and the vMix module's maintainers;
see [LICENSE](LICENSE)). Everything the vMix module does with Tallyfox still works. The
Tallyfox additions are in [`src/tallyfox/`](src/tallyfox), and what the module offers is in
[companion/HELP.md](companion/HELP.md).

## Install in Companion

1. Download `tallyfox-studio-<version>.tgz` from the Tallyfox Studio release on GitHub.
2. In Companion (4.0 or later), go to **Modules** and choose **Import module package**,
   then pick the file.
3. Go to **Connections**, add **Tallyfox: Tallyfox Studio**, and enter the computer running OBS.

Your buttons for the vMix module keep working, and both modules can be used at the same time.
Their actions and feedbacks have the same names, so new buttons can use either.

## Build it yourself

Needs Node.js 22 and Yarn 4 (`corepack enable`):

```
yarn install
yarn build                    # compile to dist/
yarn companion-module-build   # make tallyfox-studio-<version>.tgz
```

To try changes without packaging, set Companion's **Developer modules path** to the folder
holding this one.

## How it follows Tallyfox

- **TCP API (8099)**: the vMix protocol (FUNCTION, XML, TALLY, ACTS), as in the vMix module.
  All actions, the Tallyfox ones included, are sent here.
- **Web API (8088)**: `/events?lite=1`, a Server-Sent Events stream that sends Tallyfox's
  state as JSON whenever it changes (no meters or clocks). The `/functions` list fills the
  "Run any Tallyfox function" picker.
