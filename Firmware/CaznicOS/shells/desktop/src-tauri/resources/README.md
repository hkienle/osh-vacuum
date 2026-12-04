# Bundled resources

`tools/copy-firmware.mjs` (`npm run firmware:copy`) writes the firmware images and `manifest.json` into
`firmware/` here (git-ignored). The desktop app flashes exactly these files; without them it reports that no
firmware is bundled. This README keeps the folder, and so the bundle's `resources` entry, present in a fresh checkout.
