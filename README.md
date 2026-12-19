<p align="center">
  <a href="https://plugdata.org/documentation/">
    <img src="https://github.com/plugdata-team/plugdata/assets/44585538/17062f59-bb1b-442e-a0ba-a96a74327460" alt="Logo" width=130 height=130>
  </a>
  <h1 align="center">plugdata</h1>
  <p align="center">
    A visual programming environment for audio, based on Pure Data.
  </p>
  <p align="center">
    <a href="https://github.com/plugdata-team/plugdata/actions/workflows/cmake.yml"><img src="https://github.com/plugdata-team/plugdata/actions/workflows/cmake.yml/badge.svg" alt="Workflows"></a>
  </p>
  <p align="center">
    <a href="https://github.com/plugdata-team/plugdata/releases/latest"><img src="https://img.shields.io/github/downloads/plugdata-team/plugdata/total.svg?colorB=007ec6" alt="Downloads"></a>
    <a href="https://github.com/plugdata-team/plugdata/releases/latest"><img src="https://img.shields.io/github/release/plugdata-team/plugdata.svg?include_prereleases" alt="Release"></a>
    <a href="https://github.com/plugdata-team/plugdata/blob/main/LICENSE"><img src="https://img.shields.io/badge/license-GPL--v3-blue.svg" alt="License"></a>
  </p>
  <p align="center">
    <a href="https://discord.gg/eT2RxdF9Nq"><img src="https://img.shields.io/discord/993531159956955256?label=discord&logo=discord" alt="Discord"></a>
  </p>
</p>

<p align="middle">
<img width="2188" height="1464" alt="preview-plain-v2-light-edit" src="https://github.com/user-attachments/assets/0378953c-b3a9-4813-927a-a58b8a512134" />
<img width="2188" height="1464" alt="readme-cipher-fangs-edit" src="https://github.com/user-attachments/assets/95281ebf-5662-4bb5-9ac2-774438fa0339" />
</p>

plugdata is a free, open-source visual programming environment for audio, built on Miller Puckette's [Pure Data](https://puredata.info) (Pd). Instead of writing code, you connect objects on a canvas, and hear the result while you work. Use it to build your own instruments, effects and generative music, as a standalone app or as a plugin (VST3, AU, LV2 and CLAP) inside your DAW.

Most existing Pd patches open as they are. On top of Pd, plugdata adds:

- **A modern interface**: tabs, split views, an object browser and themes
- **A larger object library**: [ELSE](https://github.com/porres/pd-else) and [cyclone](https://github.com/porres/pd-cyclone) come included, plus [Gem](https://gem.iem.at/) for graphics and video on desktop
- **Scripting in Lua**: write your own objects with the included [pd-lua](https://github.com/agraef/pd-lua)
- **DAW integration**: automatable parameters, tempo and transport sync, and MIDI in and out
- **Compilation**: turn patches into C++ code, audio plugins, Pd externals, web pages or firmware, using the [Heavy compiler](https://github.com/Wasted-Audio/hvcc)

plugdata runs on Windows, macOS, Linux (including the Raspberry Pi) and iOS. To get started, read the [documentation](https://plugdata.org/documentation/).

Join our [Discord server](https://discord.gg/eT2RxdF9Nq) to ask questions, share patches or request features. Please report bugs on [GitHub](https://github.com/plugdata-team/plugdata/issues).

<p align="middle">
<img width="431" alt="LIRA-8" src="https://github.com/plugdata-team/plugdata/assets/44585538/1eb2e36f-6552-4caa-8e7b-2cd6adf03917">
</p>

## Installation

Get plugdata from the [download page](https://plugdata.org/download.html), and see the [installation guide](https://plugdata.org/documentation/getting-started/) for instructions for each system.

## Build

See [Building from source](https://plugdata.org/documentation/building-from-source/) for the prerequisites, build instructions and CMake options.

## Corporate sponsors
<p align="center" style="display: flex; flex-direction: column; align-items: center; justify-content: center;">
  <a href="https://gigperformer.com/">
    <img src="https://github.com/plugdata-team/plugdata/assets/44585538/e0c37c87-05cc-4766-9dc4-a42ddbb8784f">
  </a>
  <a href="https://jb.gg/OpenSourceSupport">
    <img src="https://github.com/plugdata-team/plugdata/assets/44585538/fd9ae433-4913-411f-8ae0-c1a7c5f28c72">
  </a>
</p>

## Licensing
This project uses the JUCE framework, which is licensed under the [GNU Affero General Public License (AGPL-3.0)](https://www.gnu.org/licenses/agpl-3.0.en.html). Because of this, the compiled application (the full program built with JUCE) is distributed under the terms of the AGPL-3.0.

The plugdata source code that is directly included in this repository (not in any third-party submodule) is licensed under the regular [GPL-3.0](https://www.gnu.org/licenses/gpl-3.0.en.html)

Third-party components (pure-data, pd-else, pd-cyclone, pd-lua, libwebp, liblzma, heavylib, fftw3, ffmpeg, sfz~ and many more) included with plugdata are licensed under their own respective licenses.

## Credits
- Logo designed by [Joshua A.C. Newman](https://glyphpress.com/talk/), executed by [Bas de Bruin](https://www.bdebruin.nl/)
- [Camomile](https://github.com/pierreguillot/Camomile) by Pierre Guillot
- [ELSE](https://github.com/porres/pd-else) by Alexandre Torres Porres
- [cyclone](https://github.com/porres/pd-cyclone) by Krzysztof Czaja, Hans-Christoph Steiner, Fred Jan Kraan, Alexandre Torres Porres, Derek Kwan, Matt Barber and others (note: Cyclone is included to offer an easy entry point for Max users but ELSE contains several alternatives to objects in Cyclone and Pure Data Vanilla itself also has some alternatives. Not only that, but objects that weren't cloned into Cyclone also have alternatives in ELSE, see: [this](https://github.com/porres/pd-else/wiki/Cyclone-alternatives))
- [pd-lua](https://github.com/agraef/pd-lua) by Claude Heiland-Allen, Albert Graef, and others
- [Pure Data](https://puredata.info) by Miller Puckette and others
- [libpd](https://github.com/libpd/libpd) by the Peter Brinkmann, Dan Wilcox and others
- [Heavy/hvcc](https://github.com/Wasted-Audio/hvcc) originally by Enzien Audio, maintained and modernised by Wasted Audio
- [Juce](https://github.com/juce-framework/JUCE) by Raw Material Software Ltd.
- [Inter](https://rsms.me/inter/) font by Rasmus Andersson
