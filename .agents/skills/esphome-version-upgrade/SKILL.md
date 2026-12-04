---
name: esphome-version-upgrade
description: Move the M5Stack configurations to a new ESPHome release - read the release changelog, find the breaking changes and deprecations that touch components used here, update the YAML, external component pins and version fields, and verify every changed config. Use when a new ESPHome stable release is out, when the user asks to upgrade ESPHome, or when esphome config reports deprecated or removed options.
---

# Upgrading to a new ESPHome release

## 1. Versions

```bash
.venv/bin/esphome version                          # installed
.venv/bin/pip index versions esphome | head -2     # latest on PyPI
```

Upgrade the venv only with the user's agreement: `.venv/bin/pip install -U esphome==<version>`.

## 2. Read the changelog

Read `https://esphome.io/changelog/<version>/` (for example `https://esphome.io/changelog/2026.12.0/`) and
every patch release after it. Read the releases you skip as well: going from 2026.10 to 2026.12 means reading
2026.11 too. Collect the "Breaking changes" section and the deprecations in "All changes".

## 3. Find what is affected

List the components the configs use, then match them against the changelog:

```bash
git ls-files common examples configs | grep -E '\.ya?ml$' > /tmp/cfgs.txt
xargs grep -hoE '^[a-z_0-9]+:|platform: [a-z_0-9]+' < /tmp/cfgs.txt | sort | uniq -c | sort -rn
```

For each breaking change that touches a used component, find the configs with it
(`xargs grep -ln '<key>' < /tmp/cfgs.txt`). Also check:

- fork components: a release can add upstream what a fork branch supplied. If the release now has the
  component, test the upstream one and drop the `external_components` entry when it works;
- the fork branches may have been rebased for the new release; read their recent commits;
- other external components (for example `n-IA-hane/esphome-audio-stack`) usually publish a tag per ESPHome
  release; move the pin to the matching tag;
- the upstream `breaking-changes` skill explains how ESPHome deprecates keys (`cv.rename_key`, removal after
  about six months), which tells you whether a warning becomes an error in a later release.

## 4. Update

- Change the YAML for each breaking change and deprecation. Prefer the new key now, even when the old one
  still works with a warning.
- Raise `esphome: min_version` to the new release in configs that need it.
- Raise `esphome: project: version` in the factory files of devices whose firmware changes.
- Update the ESPHome badge in `README.md` when the whole repository moves.

## 5. Verify

Run `m5-firmware-verify` steps 1 to 3 on every changed config and on every factory file that includes a
changed package (find them with `grep -rl '<package file name>' examples configs`). Compare RAM and flash
with the build from the previous release, and run `m5-ui-preview` for configs with a UI.

Report per config: what changed and why (with the changelog entry), the verification result, and the
memory change.
