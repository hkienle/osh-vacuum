# Bundled resources

`tools/copy-firmware.mjs` (`npm run firmware:copy`) writes the firmware images and `manifest.json` into
`firmware/` here (git-ignored). `build.rs` compiles exactly these files into the executable, and the app flashes them
from there: the app is one file that needs nothing beside it (also the Windows .exe without an installer). Without
them the app reports that no firmware is bundled. `THIRD-PARTY-NOTICES.txt` goes into the bundles as a file.
