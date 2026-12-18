# Licence

The code in `src/`, `tools/`, `research/` and the build scripts is offered under the
**GNU Lesser General Public License, version 2.1 or (at your option) any later version**
(SPDX: `LGPL-2.1-or-later`), the same licence as VLC's core and modules, because the plugin is built
against VLC's headers and compiles two VLC source files (`d3d11_fmt.cpp`, `dxgi_fmt.c`) into the DLL.
Full text: https://www.gnu.org/licenses/old-licenses/lgpl-2.1.html

`patches/wasapi-exclusive-timer.patch` is a change to VLC's `modules/audio_output/wasapi.c`
(LGPL-2.1-or-later, copyright the VLC authors and VideoLAN).

Nothing from Dolby or Microsoft is included. "Dolby", "Dolby Vision" and the double-D symbol are
trademarks of Dolby Laboratories. This project is not affiliated with or endorsed by Dolby, Microsoft
or VideoLAN.
