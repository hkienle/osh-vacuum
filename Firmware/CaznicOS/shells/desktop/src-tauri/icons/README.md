# App icon

The white xi (ξ) of the caznic profile pictures (Noto Sans Bold, outlined) as frosted glass on the caznic purple.

- `icon.icon`: the source, an Icon Composer document. The macOS build compiles it into the app (Liquid Glass, macOS 26
  and later); this needs Xcode 26 or later.
- Everything else is the same icon as pictures, for Windows, Linux and older macOS. After a change to `icon.icon`,
  export it from Icon Composer (macOS, Default), place it at 824 × 824 px in the middle of a transparent 1024 × 1024 px
  PNG, and run `npx tauri icon <that PNG> -o <temporary folder>`; then copy the files listed here.
