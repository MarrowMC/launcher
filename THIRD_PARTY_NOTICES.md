# Third-party notices

NOT AN OFFICIAL MINECRAFT PRODUCT. NOT APPROVED BY OR ASSOCIATED WITH MOJANG OR MICROSOFT.

| What | Where | Licence |
| --- | --- | --- |
| [Blood](https://github.com/anomalyco/blood) v0.0.22 (standard library, `pkg/abi`, `pkg/image`, `pkg/semver`, `pkg/tar`, `pkg/ui` and its subpackages, `pkg/zip`), not in this repository | Compiled into the launcher binary (locked in `package.lock`) | MIT, Copyright (c) 2026 Anomaly (text below; see also Blood's [THIRD-PARTY-NOTICES.md](https://github.com/anomalyco/blood/blob/v0.0.22/THIRD-PARTY-NOTICES.md) and [UNICODE-LICENSE.txt](https://github.com/anomalyco/blood/blob/v0.0.22/UNICODE-LICENSE.txt)) |
| Geist and Geist Mono | `fonts/` in packed releases (`launcher/fonts/` in this repository) | SIL Open Font License 1.1, in `fonts/OFL.txt` (`launcher/fonts/OFL.txt` in this repository) |
| Captures from [MarrowMC/marrow](https://github.com/MarrowMC/marrow), and the icons cut from them | `art/` in packed releases (`launcher/art/` in this repository) | MIT for MarrowMC's captures only, in `art/LICENSE` (`launcher/art/LICENSE` in this repository); underlying Minecraft visuals belong to Mojang/Microsoft |
| [wgpu-native](https://github.com/gfx-rs/wgpu-native) 29.0.1.1, not in this repository | `lib/libwgpu_native.so` in the finished folder for Linux, put there by `scripts/pack.sh` | MIT or Apache-2.0, taken under MIT, in `licences/wgpu-native.txt` and beside the library as `lib/libwgpu_native.LICENSE.txt` |
| The Rust crates inside wgpu-native | the same library | MIT, BSD, Apache-2.0, Zlib, ISC, Unicode-3.0 and CC0, each with its notice in `licences/wgpu-native-crates.txt` and beside the library as `lib/libwgpu_native.THIRD_PARTY.txt` |

On macOS app bundles, `fonts/`, `art/`, `LICENSE` and `THIRD_PARTY_NOTICES.md` live inside `Marrow.app/Contents/Resources/`.

## Blood v0.0.22

```text
MIT License

Copyright (c) 2026 Anomaly

Permission is hereby granted, free of charge, to any person obtaining a copy
of this software and associated documentation files (the "Software"), to deal
in the Software without restriction, including without limitation the rights
to use, copy, modify, merge, publish, distribute, sublicense, and/or sell
copies of the Software, and to permit persons to whom the Software is
furnished to do so, subject to the following conditions:

The above copyright notice and this permission notice shall be included in all
copies or substantial portions of the Software.

THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND, EXPRESS OR
IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF MERCHANTABILITY,
FITNESS FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT. IN NO EVENT SHALL THE
AUTHORS OR COPYRIGHT HOLDERS BE LIABLE FOR ANY CLAIM, DAMAGES OR OTHER
LIABILITY, WHETHER IN AN ACTION OF CONTRACT, TORT OR OTHERWISE, ARISING FROM,
OUT OF OR IN CONNECTION WITH THE SOFTWARE OR THE USE OR OTHER DEALINGS IN THE
SOFTWARE.
```

Components incorporated in Blood v0.0.22's standard library, `pkg/image` and `pkg/ui` carry these
upstream notices (full texts in Blood's `THIRD-PARTY-NOTICES.md` and `UNICODE-LICENSE.txt` linked above):

- **Unicode character and IDNA data** (`std/unicode.blood`, `std/url/idna/data.blood`): Copyright (c) 1991-2026 Unicode, Inc., Unicode License V3.
- **Zstandard** (`std/compress/deflate/encode/`): Copyright (c) Meta Platforms, Inc. and affiliates. All rights reserved. BSD License.
- **libdeflate** (`std/compress/deflate/encode/mid.blood`): Copyright 2016 Eric Biggers; Copyright 2024 Google LLC. MIT License.
- **FDLIBM** (`std/math/`): Copyright (C) 1993 by Sun Microsystems, Inc. All rights reserved. Developed at SunPro, a Sun Microsystems, Inc. business. Permission to use, copy, modify, and distribute this software is freely granted, provided that this notice is preserved.
- **Zmij** (`std/text/f32.blood`, `std/text/f64.blood`): Copyright (c) 2025 Victor Zverovich. MIT License.
- **Dragonbox** (`std/text/f32.blood`, `std/text/f64.blood`): Copyright 2020-2025 Junekey Jeon. Apache License 2.0 with LLVM Exceptions.
- **image-rs** (`pkg/image/`): Copyright (c) PistonDevelopers and image-rs contributors. MIT License (or Apache License 2.0).
- **wayland-protocols** (`pkg/ui/linux/third_party/`, Linux): `xdg-shell` (Copyright (c) 2008-2013 Kristian Hogsberg; 2013 Rafael Antognolli; 2013 Jasper St. Pierre; 2010-2013 Intel Corporation; 2015-2017 Samsung Electronics Co., Ltd; 2015-2017 Red Hat Inc.), `xdg-decoration-unstable-v1` (Copyright (c) 2018 Simon Ser), `cursor-shape-v1` (Copyright 2018 The Chromium Authors; 2023 Simon Ser). MIT License.
