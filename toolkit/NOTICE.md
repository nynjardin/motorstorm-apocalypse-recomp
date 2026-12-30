# Third-party code in this directory

`ps3recomp_local.diff` and `new_files/` are changes to **ps3recomp**
(<https://github.com/sp00nznet/ps3recomp>, MIT). The diff quotes parts of its sources, and the
new files are written against them.

`new_files/tools/ppu_lifter_lr.py` is ps3recomp's `tools/ppu_lifter.py` with the local-register
lifter of **motorstorm-apocalypse-pc**
(<https://github.com/millennium-h4x0r/motorstorm-apocalypse-pc>, MIT) merged in
(our patch #58).

Both are distributed under the MIT License:

```
MIT License

Copyright (c) 2026 Ned Heller / sp00nznet
Copyright (c) 2026 the motorstorm-apocalypse-recomp contributors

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

The diff's `libs/video/rsx_d3d12_backend.c` (our patch #111) carries shaders derived from
**AMD FidelityFX Super Resolution 1.0** (`ffx_fsr1.h`, EASU and RCAS,
<https://github.com/GPUOpen-Effects/FidelityFX-FSR>), under this licence:

```
Copyright (c) 2021 Advanced Micro Devices, Inc. All rights reserved.

Permission is hereby granted, free of charge, to any person obtaining a copy
of this software and associated documentation files (the "Software"), to deal
in the Software without restriction, including without limitation the rights
to use, copy, modify, merge, publish, distribute, sublicense, and/or sell
copies of the Software, and to permit persons to whom the Software is
furnished to do so, subject to the following conditions:

The above copyright notice and this permission notice shall be included in
all copies or substantial portions of the Software.

THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND, EXPRESS OR
IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF MERCHANTABILITY,
FITNESS FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT.  IN NO EVENT SHALL THE
AUTHORS OR COPYRIGHT HOLDERS BE LIABLE FOR ANY CLAIM, DAMAGES OR OTHER
LIABILITY, WHETHER IN AN ACTION OF CONTRACT, TORT OR OTHERWISE, ARISING FROM,
OUT OF OR IN CONNECTION WITH THE SOFTWARE OR THE USE OR OTHER DEALINGS IN
THE SOFTWARE.
```

Our patches #127 (frame generation) and #155 (FSR temporal anti-aliasing) compile against headers
of the **AMD FidelityFX / FSR SDK** 2.4.0 (<https://github.com/GPUOpen-LibrariesAndSDKs/FidelityFX-SDK>),
copied in `new_files/libs/video/third_party/ffx/` (`ffx_api*.h`, `ffx_framegeneration*.h`,
`upscalers/include/ffx_upscale.h`), under the MIT licence their own header comment carries (the same
text as above, "Copyright (C) 2026 Advanced Micro Devices, Inc.").

The game folder made by `scripts/deploy_game.ps1` also holds three signed AMD binaries of that SDK,
loaded at run time when frame generation or FSR anti-aliasing is on: `amd_fidelityfx_loader_dx12.dll`,
`amd_fidelityfx_framegeneration_dx12.dll` and `amd_fidelityfx_upscaler_dx12.dll` (never in this
repository). They are distributed under this licence:

```
Copyright (C)  Advanced Micro Devices, Inc. All rights reserved.

REDISTRIBUTION: Permission is hereby granted, free of charge, to any person obtaining a copy of
this software and associated documentation files (the "Software"), to install, reproduce, copy and
distribute copies of the Software, in binary form only, and to permit persons to whom the Software
is provided to do the same, provided that the following conditions are met:

No reverse engineering, decompilation, or disassembly of this Software is permitted.

Redistributions must reproduce the above copyright notice, this permission notice, and the
following disclaimers and notices in the Software documentation and/or other materials provided
with the Software.

DISCLAIMER: THE USE OF THE SOFTWARE IS AT YOUR SOLE RISK.  THE SOFTWARE
IS PROVIDED "AS IS" AND WITHOUT WARRANTY OF ANY KIND AND COPYRIGHT
HOLDER AND ITS LICENSORS EXPRESSLY DISCLAIM ALL WARRANTIES, EXPRESS AND
IMPLIED, INCLUDING, BUT NOT LIMITED TO, THE IMPLIED WARRANTIES OF
MERCHANTABILITY, FITNESS FOR A PARTICULAR PURPOSE AND NON-INFRINGEMENT.
COPYRIGHT HOLDER AND ITS LICENSORS DO NOT WARRANT THAT THE SOFTWARE WILL
MEET YOUR REQUIREMENTS, OR THAT THE OPERATION OF THE SOFTWARE WILL BE
UNINTERRUPTED OR ERROR-FREE.  THE ENTIRE RISK ASSOCIATED WITH THE USE OF
THE SOFTWARE IS ASSUMED BY YOU.  FURTHERMORE, COPYRIGHT HOLDER AND ITS
LICENSORS DO NOT WARRANT OR MAKE ANY REPRESENTATIONS REGARDING THE USE
OR THE RESULTS OF THE USE OF THE SOFTWARE IN TERMS OF ITS CORRECTNESS,
ACCURACY, RELIABILITY, CURRENTNESS, OR OTHERWISE.

DISCLAIMER: UNDER NO CIRCUMSTANCES INCLUDING NEGLIGENCE, SHALL COPYRIGHT HOLDER AND ITS LICENSORS
OR ITS DIRECTORS, OFFICERS, EMPLOYEES OR AGENTS ("AUTHORIZED REPRESENTATIVES") BE LIABLE FOR ANY
INCIDENTAL, INDIRECT, SPECIAL OR CONSEQUENTIAL DAMAGES (INCLUDING DAMAGES FOR LOSS OF BUSINESS
PROFITS, BUSINESS INTERRUPTION, LOSS OF BUSINESS INFORMATION, AND THE
LIKE) ARISING OUT OF THE USE, MISUSE OR INABILITY TO USE THE SOFTWARE,
BREACH OR DEFAULT, INCLUDING THOSE ARISING FROM INFRINGEMENT OR ALLEGED
INFRINGEMENT OF ANY PATENT, TRADEMARK, COPYRIGHT OR OTHER INTELLECTUAL
PROPERTY RIGHT EVEN IF COPYRIGHT HOLDER AND ITS AUTHORIZED
REPRESENTATIVES HAS BEEN ADVISED OF THE POSSIBILITY OF SUCH DAMAGES.  IN
NO EVENT SHALL COPYRIGHT HOLDER OR ITS AUTHORIZED REPRESENTATIVES TOTAL
LIABILITY FOR ALL DAMAGES, LOSSES, AND CAUSES OF ACTION (WHETHER IN
CONTRACT, TORT (INCLUDING NEGLIGENCE) OR OTHERWISE) EXCEED THE AMOUNT OF
US$10.
```

Our patch #167 (Intel XeSS frame generation) uses no file of Intel's: `rsx_xefg.h` holds our own declarations of the
few functions it calls. The game folder made by `scripts/deploy_game.ps1` also holds two signed, unmodified binaries of the
**Intel XeSS SDK** 3.0.2 (<https://github.com/intel/xess>), loaded at run time when that frame generation is chosen:
`libxess_fg.dll` and `libxell.dll` (never in this repository). They are distributed under this licence (the third-party
software they contain and its terms: <https://github.com/intel/xess/blob/v3.0.2/third-party-programs.txt>):

```
Intel Simplified Software License (Version October 2022)

Intel(R) Xe Super Sampling (XeSS) SDK: Copyright (C) 2025 Intel Corporation

Use and Redistribution. You may use and redistribute the software, which is provided in binary
form only, (the "Software"), without modification, provided the following conditions are met:

*  Redistributions must reproduce the above copyright notice and these terms of use in the
  Software and in the documentation and/or other materials provided with the distribution.
*  Neither the name of Intel nor the names of its suppliers may be used to endorse or promote
  products derived from this Software without specific prior written permission.
*  No reverse engineering, decompilation, or disassembly of the Software is permitted, nor any
  modification or alteration of the Software or its operation at any time, including during
  execution.

No other licenses. Except as provided in the preceding section, Intel grants no licenses or other
rights by implication, estoppel or otherwise to, patent, copyright, trademark, trade name, service
mark or other intellectual property licenses or rights of Intel.

Third party software.  "Third Party Software" means the files (if any) listed in the "third-party-
software.txt" or other similarly-named text file that may be included with the Software. Third
Party Software, even if included with the distribution of the Software, may be governed by
separate license terms, including without limitation, third party license terms, open source
software notices and terms, and/or other Intel software license terms. These separate license
terms solely govern Your use of the Third Party Software.

DISCLAIMER. THIS SOFTWARE IS PROVIDED "AS IS" AND ANY EXPRESS OR IMPLIED WARRANTIES, INCLUDING,
BUT NOT LIMITED TO, THE IMPLIED WARRANTIES OF MERCHANTABILITY, FITNESS FOR A PARTICULAR PURPOSE,
AND NON-INFRINGEMENT ARE DISCLAIMED. THIS SOFTWARE IS NOT INTENDED FOR USE IN SYSTEMS OR
APPLICATIONS WHERE FAILURE OF THE SOFTWARE MAY CAUSE PERSONAL INJURY OR DEATH AND YOU AGREE THAT
YOU ARE FULLY RESPONSIBLE FOR ANY CLAIMS, COSTS, DAMAGES, EXPENSES, AND ATTORNEYS' FEES ARISING
OUT OF ANY SUCH USE, EVEN IF ANY CLAIM ALLEGES THAT INTEL WAS NEGLIGENT REGARDING THE DESIGN OR
MANUFACTURE OF THE SOFTWARE.

LIMITATION OF LIABILITY. IN NO EVENT WILL INTEL BE LIABLE FOR ANY DIRECT, INDIRECT, INCIDENTAL,
SPECIAL, EXEMPLARY, OR CONSEQUENTIAL DAMAGES (INCLUDING, BUT NOT LIMITED TO, PROCUREMENT OF
SUBSTITUTE GOODS OR SERVICES; LOSS OF USE, DATA, OR PROFITS; OR BUSINESS INTERRUPTION) HOWEVER
CAUSED AND ON ANY THEORY OF LIABILITY, WHETHER IN CONTRACT, STRICT LIABILITY, OR TORT (INCLUDING
NEGLIGENCE OR OTHERWISE) ARISING IN ANY WAY OUT OF THE USE OF THIS SOFTWARE, EVEN IF ADVISED OF
THE POSSIBILITY OF SUCH DAMAGE.

No support.  Intel may make changes to the Software, at any time without notice, and is not
obligated to support, update or provide training for the Software.

Termination. Your right to use the Software is terminated in the event of your breach of this
license.

Feedback.  Should you provide Intel with comments, modifications, corrections, enhancements or
other input (“Feedback”) related to the Software, Intel will be free to use, disclose, reproduce,
license or otherwise distribute or exploit the Feedback in its sole discretion without any
obligations or restrictions of any kind, including without limitation, intellectual property
rights or licensing obligations.

Compliance with laws.  You agree to comply with all relevant laws and regulations governing your
use, transfer, import or export (or prohibition thereof) of the Software.

Governing law.  All disputes will be governed by the laws of the United States of America and the
State of Delaware without reference to conflict of law principles and subject to the exclusive
jurisdiction of the state or federal courts sitting in the State of Delaware, and each party
agrees that it submits to the personal jurisdiction and venue of those courts and waives any
objections. THE UNITED NATIONS CONVENTION ON CONTRACTS FOR THE INTERNATIONAL SALE OF GOODS (1980)
IS SPECIFICALLY EXCLUDED AND WILL NOT APPLY TO THE SOFTWARE.
```

The built exe links **SDL 2** (<https://github.com/libsdl-org/SDL>, release 2.32.10, unmodified,
as a static library) to read the controllers XInput does not see (our patch #158). Its licence
(zlib):

```
Copyright (C) 1997-2025 Sam Lantinga <slouken@libsdl.org>

This software is provided 'as-is', without any express or implied
warranty.  In no event will the authors be held liable for any damages
arising from the use of this software.

Permission is granted to anyone to use this software for any purpose,
including commercial applications, and to alter it and redistribute it
freely, subject to the following restrictions:

1. The origin of this software must not be misrepresented; you must not
   claim that you wrote the original software. If you use this software
   in a product, an acknowledgment in the product documentation would be
   appreciated but is not required.
2. Altered source versions must be plainly marked as such, and must not be
   misrepresented as being the original software.
3. This notice may not be removed or altered from any source distribution.
```
