# Third-party notices

NOT AN OFFICIAL MINECRAFT PRODUCT. NOT APPROVED BY OR ASSOCIATED WITH MOJANG OR MICROSOFT.

| What | Where | Licence |
| --- | --- | --- |
| [Blood](https://github.com/anomalyco/blood) v0.0.30 (standard library, `pkg/abi`, `pkg/color`, `pkg/gpu`, `pkg/image`, `pkg/motion`, `pkg/semver`, `pkg/tar`, `pkg/ui` and its subpackages, `pkg/zip`), not in this repository | Compiled into the launcher binary (locked in `package.lock`) | MIT, Copyright (c) 2026 Anomaly (text below; see also Blood's [THIRD-PARTY-NOTICES.md](https://github.com/anomalyco/blood/blob/v0.0.30/THIRD-PARTY-NOTICES.md) and [UNICODE-LICENSE.txt](https://github.com/anomalyco/blood/blob/v0.0.30/UNICODE-LICENSE.txt)) |
| Geist and Geist Mono | `fonts/` in packed releases (`launcher/fonts/` in this repository) | SIL Open Font License 1.1, in `fonts/OFL.txt` (`launcher/fonts/OFL.txt` in this repository) |
| Captures from [MarrowMC/marrow](https://github.com/MarrowMC/marrow), and the icons cut from them | `art/` in packed releases (`launcher/art/` in this repository) | MIT for MarrowMC's captures only, in `art/LICENSE` (`launcher/art/LICENSE` in this repository); underlying Minecraft visuals belong to Mojang/Microsoft |
| [wgpu-native](https://github.com/gfx-rs/wgpu-native) 29.0.1.1, not in this repository | `lib/libwgpu_native.so` in the finished folder for Linux, put there by `scripts/pack.sh` | MIT or Apache-2.0, taken under MIT, in `licences/wgpu-native.txt` and beside the library as `lib/libwgpu_native.LICENSE.txt` |
| The Rust crates inside wgpu-native | the same library | MIT, BSD, Apache-2.0, Zlib, ISC, Unicode-3.0 and CC0, each with its notice in `licences/wgpu-native-crates.txt` and beside the library as `lib/libwgpu_native.THIRD_PARTY.txt` |

On macOS app bundles, `fonts/`, `art/`, `LICENSE` and `THIRD_PARTY_NOTICES.md` live inside `Marrow.app/Contents/Resources/`.

## Blood v0.0.30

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

Components incorporated in Blood v0.0.30's standard library, `pkg/image` and `pkg/ui` carry these
upstream notices (the MIT License permission text under `## Blood v0.0.30` above applies to each
MIT-listed subcomponent below, with the copyright holder and year named in its entry; the full
Unicode License V3, Zstandard BSD and wlr-protocols HPND-sell-variant texts are reproduced below, and
Blood's full upstream `THIRD-PARTY-NOTICES.md` and `UNICODE-LICENSE.txt` are linked in the table
above):

- **Unicode character and IDNA data** (`std/unicode.blood`, `std/url/idna/data.blood`): Copyright © 1991-2026 Unicode, Inc. Unicode License V3 (text below).
- **Zstandard** (`std/compress/deflate/encode/`): Copyright (c) Meta Platforms, Inc. and affiliates. All rights reserved. BSD License (text below).
- **libdeflate** (`std/compress/deflate/encode/mid.blood`): Copyright 2016 Eric Biggers; Copyright 2024 Google LLC. MIT License.
- **FDLIBM** (`std/math/`): Copyright (C) 1993 by Sun Microsystems, Inc. All rights reserved. Developed at SunPro, a Sun Microsystems, Inc. business. Also: Copyright (C) 1993 by Sun Microsystems, Inc. All rights reserved. Developed at SunSoft, a Sun Microsystems, Inc. business. Also (`k_tan.c`, 2004 revision): Copyright 2004 Sun Microsystems, Inc. All Rights Reserved. Permission to use, copy, modify, and distribute this software is freely granted, provided that this notice is preserved.
- **Żmij** (`std/text/f32.blood`, `std/text/f64.blood`): Copyright (c) 2025 Victor Zverovich. MIT License.
- **Dragonbox** (`std/text/f32.blood`, `std/text/f64.blood`): Copyright 2020-2025 Junekey Jeon. Apache License 2.0 with LLVM Exceptions.
- **image-rs** (`pkg/image/`): Copyright (c) PistonDevelopers and image-rs contributors. MIT or Apache-2.0, taken under MIT.
- **wayland-protocols** (`pkg/ui/linux/third_party/`, Linux): `xdg-shell` (Copyright (c) 2008-2013 Kristian Høgsberg; 2013 Rafael Antognolli; 2013 Jasper St. Pierre; 2010-2013 Intel Corporation; 2015-2017 Samsung Electronics Co., Ltd; 2015-2017 Red Hat Inc.), `xdg-decoration-unstable-v1` (Copyright (c) 2018 Simon Ser), `cursor-shape-v1` (Copyright 2018 The Chromium Authors; 2023 Simon Ser), `viewporter` (Copyright (c) 2013-2016 Collabora, Ltd.), `fractional-scale-v1` (Copyright (c) 2022 Kenny Levinsen). MIT License.
- **wlr-protocols** (`pkg/ui/linux/protocols/`, Linux): `wlr-layer-shell` (Copyright © 2017 Drew DeVault). HPND-sell-variant (text below).
- **Ghostty / libghostty-vt** (`pkg/ui/tokens/kitty.blood`): Kitty graphics protocol Unicode placeholder diacritic table from `libghostty-vt` 1.1.0. Copyright (c) Mitchell Hashimoto and Ghostty contributors. MIT License.

### Unicode License V3

```text
UNICODE LICENSE V3

COPYRIGHT AND PERMISSION NOTICE

Copyright © 1991-2026 Unicode, Inc.

NOTICE TO USER: Carefully read the following legal agreement. BY
DOWNLOADING, INSTALLING, COPYING OR OTHERWISE USING DATA FILES, AND/OR
SOFTWARE, YOU UNEQUIVOCALLY ACCEPT, AND AGREE TO BE BOUND BY, ALL OF THE
TERMS AND CONDITIONS OF THIS AGREEMENT. IF YOU DO NOT AGREE, DO NOT
DOWNLOAD, INSTALL, COPY, DISTRIBUTE OR USE THE DATA FILES OR SOFTWARE.

Permission is hereby granted, free of charge, to any person obtaining a
copy of data files and any associated documentation (the "Data Files") or
software and any associated documentation (the "Software") to deal in the
Data Files or Software without restriction, including without limitation
the rights to use, copy, modify, merge, publish, distribute, and/or sell
copies of the Data Files or Software, and to permit persons to whom the
Data Files or Software are furnished to do so, provided that either (a)
this copyright and permission notice appear with all copies of the Data
Files or Software, or (b) this copyright and permission notice appear in
associated Documentation.

THE DATA FILES AND SOFTWARE ARE PROVIDED "AS IS", WITHOUT WARRANTY OF ANY
KIND, EXPRESS OR IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF
MERCHANTABILITY, FITNESS FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT OF
THIRD PARTY RIGHTS.

IN NO EVENT SHALL THE COPYRIGHT HOLDER OR HOLDERS INCLUDED IN THIS NOTICE
BE LIABLE FOR ANY CLAIM, OR ANY SPECIAL INDIRECT OR CONSEQUENTIAL DAMAGES,
OR ANY DAMAGES WHATSOEVER RESULTING FROM LOSS OF USE, DATA OR PROFITS,
WHETHER IN AN ACTION OF CONTRACT, NEGLIGENCE OR OTHER TORTIOUS ACTION,
ARISING OUT OF OR IN CONNECTION WITH THE USE OR PERFORMANCE OF THE DATA
FILES OR SOFTWARE.

Except as contained in this notice, the name of a copyright holder shall
not be used in advertising or otherwise to promote the sale, use or other
dealings in these Data Files or Software without prior written
authorization of the copyright holder.
```

### BSD License (Zstandard)

```text
BSD License

For Zstandard software

Copyright (c) Meta Platforms, Inc. and affiliates. All rights reserved.

Redistribution and use in source and binary forms, with or without modification,
are permitted provided that the following conditions are met:

 * Redistributions of source code must retain the above copyright notice, this
   list of conditions and the following disclaimer.

 * Redistributions in binary form must reproduce the above copyright notice,
   this list of conditions and the following disclaimer in the documentation
   and/or other materials provided with the distribution.

 * Neither the name Facebook, nor Meta, nor the names of its contributors may
   be used to endorse or promote products derived from this software without
   specific prior written permission.

THIS SOFTWARE IS PROVIDED BY THE COPYRIGHT HOLDERS AND CONTRIBUTORS "AS IS" AND
ANY EXPRESS OR IMPLIED WARRANTIES, INCLUDING, BUT NOT LIMITED TO, THE IMPLIED
WARRANTIES OF MERCHANTABILITY AND FITNESS FOR A PARTICULAR PURPOSE ARE
DISCLAIMED. IN NO EVENT SHALL THE COPYRIGHT HOLDER OR CONTRIBUTORS BE LIABLE FOR
ANY DIRECT, INDIRECT, INCIDENTAL, SPECIAL, EXEMPLARY, OR CONSEQUENTIAL DAMAGES
(INCLUDING, BUT NOT LIMITED TO, PROCUREMENT OF SUBSTITUTE GOODS OR SERVICES;
LOSS OF USE, DATA, OR PROFITS; OR BUSINESS INTERRUPTION) HOWEVER CAUSED AND ON
ANY THEORY OF LIABILITY, WHETHER IN CONTRACT, STRICT LIABILITY, OR TORT
(INCLUDING NEGLIGENCE OR OTHERWISE) ARISING IN ANY WAY OUT OF THE USE OF THIS
SOFTWARE, EVEN IF ADVISED OF THE POSSIBILITY OF SUCH DAMAGE.
```

### HPND-sell-variant (wlr-protocols)

```text
Copyright © 2017 Drew DeVault

Permission to use, copy, modify, distribute, and sell this
software and its documentation for any purpose is hereby granted
without fee, provided that the above copyright notice appear in
all copies and that both that copyright notice and this permission
notice appear in supporting documentation, and that the name of
the copyright holders not be used in advertising or publicity
pertaining to distribution of the software without specific,
written prior permission.  The copyright holders make no
representations about the suitability of this software for any
purpose.  It is provided "as is" without express or implied
warranty.

THE COPYRIGHT HOLDERS DISCLAIM ALL WARRANTIES WITH REGARD TO THIS
SOFTWARE, INCLUDING ALL IMPLIED WARRANTIES OF MERCHANTABILITY AND
FITNESS, IN NO EVENT SHALL THE COPYRIGHT HOLDERS BE LIABLE FOR ANY
SPECIAL, INDIRECT OR CONSEQUENTIAL DAMAGES OR ANY DAMAGES
WHATSOEVER RESULTING FROM LOSS OF USE, DATA OR PROFITS, WHETHER IN
AN ACTION OF CONTRACT, NEGLIGENCE OR OTHER TORTIOUS ACTION,
ARISING OUT OF OR IN CONNECTION WITH THE USE OR PERFORMANCE OF
THIS SOFTWARE.
```
