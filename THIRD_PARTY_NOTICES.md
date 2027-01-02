# Third-party notices

javil's own code and artwork are the project's. The executable embeds the following third-party components, each
under its own licence.

## IBM Plex Mono (regular and bold)

- **Used for:** the interface font.
- **Files:** `res/fonts/IBMPlexMono-Regular.ttf` and `res/fonts/IBMPlexMono-Bold.ttf` (official TrueType files from
  the IBM Plex releases, unmodified), embedded in `javil.exe` as resources and loaded privately at run time.
- **Author:** IBM Corp.
- **Source:** https://github.com/IBM/plex
- **Licence:** SIL Open Font License 1.1. Full text: `res/fonts/IBMPlexMono-LICENSE.txt`

## Departure Mono

- **Used for:** the Settings window's font.
- **File:** `res/fonts/DepartureMono-Regular.otf` from the 1.500 release, unmodified, embedded in `javil.exe`. SHA-256:
  `4d53f663155cf8bf7ffc8e688776e719625f7bbb80a8d90073438b249261a2e0`.
- **Author:** Helena Zhang.
- **Source:** https://github.com/rektdeckard/departure-mono
- **Licence:** SIL Open Font License 1.1. Full text: `res/fonts/DepartureMono-LICENSE.txt`

The fonts are registered in memory for javil's own windows only. They are not installed into Windows.

## Annunciation artwork

- **Used for:** the intro's picture, the dithered picture behind the Settings window, and the README banner
  (`docs/banner.png`).
- **File:** `res/backdrop.bin`, a 905 x 1280 tone map (16 grey levels) made from the 1280 px PNG by
  `scripts/make-backdrop.ps1` with its contrast raised. javil dithers it into the current theme's colours when it draws a window.
- **Original:** "Annunciation with Virgin Mary and Gabriel" line art, uploaded to Pixabay by GDJ.
- **Source:** https://pixabay.com/vectors/virgin-mary-annunciation-madonna-6370414/
- **Licence:** Pixabay Content License (https://pixabay.com/service/license-summary/). Free to use and modify,
  attribution not required.

## Winged Skeleton engraving

- **Used for:** the intro's rare picture.
- **File:** `res/dust.bin`, a 905 x 1280 tone map made by `scripts/make-backdrop.ps1`, dithered like the one above. The
  paper was whitened, the Latin verse, the publisher's lines and specks were taken out, and the print cropped to its border.
  The English quote is set in the engraving's own letters; only its r, h, l, y and comma are new.
- **Original:** a winged skeleton with an hourglass on a gravestone, engraving published by Hendrick Hondius, The Hague, 1642.
- **Source:** Rijksmuseum, Amsterdam, object RP-P-1996-324, http://hdl.handle.net/10934/RM0001.COLLECT.353829
- **Licence:** public domain; the museum offers its scan under CC0 1.0. Attribution not required.

## Two Fools print

- **Used for:** a picture hidden in the Settings window.
- **File:** `res/fools.bin`, 708 x 555 pixels in six colours, redrawn by `scripts/make-fools.py` from the 992 x 800 picture:
  flat colours measured on the print, its lines dithered, its caption and number left out and its border drawn again. The
  H and A in `src/core/fools.cpp` follow the caption's own letters.
- **Original:** "Two Fools", from D. A. Rovinskii's collection of Russian lubki, 1881.
- **Source:** New York Public Library, by way of the Public Domain Image Archive,
  https://pdimagearchive.org/images/d9bd6b44-9fab-47a0-9ca6-a4f43262be13
- **Licence:** public domain.

## Jacquard 24 (lettering only)

- **Used for:** the Javil wordmark (Settings header, intro and the README banner) and the intro's "Onward" and "Memento Mori".
- **Files:** `src/core/wordmark.cpp` holds the words as pixel grids read off the font's own 43-per-em pixel grid;
  the font file itself is not included.
- **Author:** The Soft Type Project Authors.
- **Source:** https://github.com/scfried/soft-type-jacquard
- **Licence:** SIL Open Font License 1.1.

## Douay-Rheims Bible

- **Used for:** the angel Gabriel's words in the intro, from Luke 1 and Daniel 8 and 9, and the short lines in the
  Settings header, from those and from Exodus, Numbers and the Psalms (`src/core/gabriel.cpp`).
- **Text:** the Douay-Rheims Bible, Challoner revision, as published at https://www.drbo.org.
- **Licence:** public domain.

## DPDFNet

- **Used for:** NOISE SUPPRESSION, the microphone's noise filter.
- **Files:** `res/dpdfnet.onnx`, the model `dpdfnet2_48khz_hr`, unchanged, embedded in `javil.exe`. None of its code is
  used; see `third_party/dpdfnet/README.md`.
- **Authors:** Daniel Rika, Nino Sapir and Ido Gus (Ceva).
- **Source:** https://github.com/ceva-ip/DPDFNet and https://huggingface.co/Ceva-IP/DPDFNet
- **Licence:** Apache License 2.0:

```
                                 Apache License
                           Version 2.0, January 2004
                        http://www.apache.org/licenses/

   TERMS AND CONDITIONS FOR USE, REPRODUCTION, AND DISTRIBUTION

   1. Definitions.

      "License" shall mean the terms and conditions for use, reproduction,
      and distribution as defined by Sections 1 through 9 of this document.

      "Licensor" shall mean the copyright owner or entity authorized by
      the copyright owner that is granting the License.

      "Legal Entity" shall mean the union of the acting entity and all
      other entities that control, are controlled by, or are under common
      control with that entity. For the purposes of this definition,
      "control" means (i) the power, direct or indirect, to cause the
      direction or management of such entity, whether by contract or
      otherwise, or (ii) ownership of fifty percent (50%) or more of the
      outstanding shares, or (iii) beneficial ownership of such entity.

      "You" (or "Your") shall mean an individual or Legal Entity
      exercising permissions granted by this License.

      "Source" form shall mean the preferred form for making modifications,
      including but not limited to software source code, documentation
      source, and configuration files.

      "Object" form shall mean any form resulting from mechanical
      transformation or translation of a Source form, including but
      not limited to compiled object code, generated documentation,
      and conversions to other media types.

      "Work" shall mean the work of authorship, whether in Source or
      Object form, made available under the License, as indicated by a
      copyright notice that is included in or attached to the work
      (an example is provided in the Appendix below).

      "Derivative Works" shall mean any work, whether in Source or Object
      form, that is based on (or derived from) the Work and for which the
      editorial revisions, annotations, elaborations, or other modifications
      represent, as a whole, an original work of authorship. For the purposes
      of this License, Derivative Works shall not include works that remain
      separable from, or merely link (or bind by name) to the interfaces of,
      the Work and Derivative Works thereof.

      "Contribution" shall mean any work of authorship, including
      the original version of the Work and any modifications or additions
      to that Work or Derivative Works thereof, that is intentionally
      submitted to Licensor for inclusion in the Work by the copyright owner
      or by an individual or Legal Entity authorized to submit on behalf of
      the copyright owner. For the purposes of this definition, "submitted"
      means any form of electronic, verbal, or written communication sent
      to the Licensor or its representatives, including but not limited to
      communication on electronic mailing lists, source code control systems,
      and issue tracking systems that are managed by, or on behalf of, the
      Licensor for the purpose of discussing and improving the Work, but
      excluding communication that is conspicuously marked or otherwise
      designated in writing by the copyright owner as "Not a Contribution."

      "Contributor" shall mean Licensor and any individual or Legal Entity
      on behalf of whom a Contribution has been received by Licensor and
      subsequently incorporated within the Work.

   2. Grant of Copyright License. Subject to the terms and conditions of
      this License, each Contributor hereby grants to You a perpetual,
      worldwide, non-exclusive, no-charge, royalty-free, irrevocable
      copyright license to reproduce, prepare Derivative Works of,
      publicly display, publicly perform, sublicense, and distribute the
      Work and such Derivative Works in Source or Object form.

   3. Grant of Patent License. Subject to the terms and conditions of
      this License, each Contributor hereby grants to You a perpetual,
      worldwide, non-exclusive, no-charge, royalty-free, irrevocable
      (except as stated in this section) patent license to make, have made,
      use, offer to sell, sell, import, and otherwise transfer the Work,
      where such license applies only to those patent claims licensable
      by such Contributor that are necessarily infringed by their
      Contribution(s) alone or by combination of their Contribution(s)
      with the Work to which such Contribution(s) was submitted. If You
      institute patent litigation against any entity (including a
      cross-claim or counterclaim in a lawsuit) alleging that the Work
      or a Contribution incorporated within the Work constitutes direct
      or contributory patent infringement, then any patent licenses
      granted to You under this License for that Work shall terminate
      as of the date such litigation is filed.

   4. Redistribution. You may reproduce and distribute copies of the
      Work or Derivative Works thereof in any medium, with or without
      modifications, and in Source or Object form, provided that You
      meet the following conditions:

      (a) You must give any other recipients of the Work or
          Derivative Works a copy of this License; and

      (b) You must cause any modified files to carry prominent notices
          stating that You changed the files; and

      (c) You must retain, in the Source form of any Derivative Works
          that You distribute, all copyright, patent, trademark, and
          attribution notices from the Source form of the Work,
          excluding those notices that do not pertain to any part of
          the Derivative Works; and

      (d) If the Work includes a "NOTICE" text file as part of its
          distribution, then any Derivative Works that You distribute must
          include a readable copy of the attribution notices contained
          within such NOTICE file, excluding those notices that do not
          pertain to any part of the Derivative Works, in at least one
          of the following places: within a NOTICE text file distributed
          as part of the Derivative Works; within the Source form or
          documentation, if provided along with the Derivative Works; or,
          within a display generated by the Derivative Works, if and
          wherever such third-party notices normally appear. The contents
          of the NOTICE file are for informational purposes only and
          do not modify the License. You may add Your own attribution
          notices within Derivative Works that You distribute, alongside
          or as an addendum to the NOTICE text from the Work, provided
          that such additional attribution notices cannot be construed
          as modifying the License.

      You may add Your own copyright statement to Your modifications and
      may provide additional or different license terms and conditions
      for use, reproduction, or distribution of Your modifications, or
      for any such Derivative Works as a whole, provided Your use,
      reproduction, and distribution of the Work otherwise complies with
      the conditions stated in this License.

   5. Submission of Contributions. Unless You explicitly state otherwise,
      any Contribution intentionally submitted for inclusion in the Work
      by You to the Licensor shall be under the terms and conditions of
      this License, without any additional terms or conditions.
      Notwithstanding the above, nothing herein shall supersede or modify
      the terms of any separate license agreement you may have executed
      with Licensor regarding such Contributions.

   6. Trademarks. This License does not grant permission to use the trade
      names, trademarks, service marks, or product names of the Licensor,
      except as required for reasonable and customary use in describing the
      origin of the Work and reproducing the content of the NOTICE file.

   7. Disclaimer of Warranty. Unless required by applicable law or
      agreed to in writing, Licensor provides the Work (and each
      Contributor provides its Contributions) on an "AS IS" BASIS,
      WITHOUT WARRANTIES OR CONDITIONS OF ANY KIND, either express or
      implied, including, without limitation, any warranties or conditions
      of TITLE, NON-INFRINGEMENT, MERCHANTABILITY, or FITNESS FOR A
      PARTICULAR PURPOSE. You are solely responsible for determining the
      appropriateness of using or redistributing the Work and assume any
      risks associated with Your exercise of permissions under this License.

   8. Limitation of Liability. In no event and under no legal theory,
      whether in tort (including negligence), contract, or otherwise,
      unless required by applicable law (such as deliberate and grossly
      negligent acts) or agreed to in writing, shall any Contributor be
      liable to You for damages, including any direct, indirect, special,
      incidental, or consequential damages of any character arising as a
      result of this License or out of the use or inability to use the
      Work (including but not limited to damages for loss of goodwill,
      work stoppage, computer failure or malfunction, or any and all
      other commercial damages or losses), even if such Contributor
      has been advised of the possibility of such damages.

   9. Accepting Warranty or Additional Liability. While redistributing
      the Work or Derivative Works thereof, You may choose to offer,
      and charge a fee for, acceptance of support, warranty, indemnity,
      or other liability obligations and/or rights consistent with this
      License. However, in accepting such obligations, You may act only
      on Your own behalf and on Your sole responsibility, not on behalf
      of any other Contributor, and only if You agree to indemnify,
      defend, and hold each Contributor harmless for any liability
      incurred by, or claims asserted against, such Contributor by reason
      of your accepting any such warranty or additional liability.

   END OF TERMS AND CONDITIONS

   APPENDIX: How to apply the Apache License to your work.

      To apply the Apache License to your work, attach the following
      boilerplate notice, with the fields enclosed by brackets "[]"
      replaced with your own identifying information. (Don't include
      the brackets!)  The text should be enclosed in the appropriate
      comment syntax for the file format. We also recommend that a
      file or class name and description of purpose be included on the
      same "printed page" as the copyright notice for easier
      identification within third-party archives.

   Copyright [yyyy] [name of copyright owner]

   Licensed under the Apache License, Version 2.0 (the "License");
   you may not use this file except in compliance with the License.
   You may obtain a copy of the License at

       http://www.apache.org/licenses/LICENSE-2.0

   Unless required by applicable law or agreed to in writing, software
   distributed under the License is distributed on an "AS IS" BASIS,
   WITHOUT WARRANTIES OR CONDITIONS OF ANY KIND, either express or implied.
   See the License for the specific language governing permissions and
   limitations under the License.
```

## RNNoise 0.2

- **Used for:** NOISE SUPPRESSION on a PC that can't run DPDFNet.
- **Files:** `third_party/rnnoise/` (the run-time part of the release; its `README.md` lists the two changes) and its
  weights, `res/rnnoise.bin`, embedded in `javil.exe`.
- **Authors:** Jean-Marc Valin, Amazon, Mozilla, the Xiph.Org Foundation and Mark Borgerding.
- **Source:** https://github.com/xiph/rnnoise
- **Licence:** BSD 3-Clause:

```
Copyright (c) 2007-2017, 2024 Jean-Marc Valin
Copyright (c) 2023 Amazon
Copyright (c) 2017, Mozilla
Copyright (c) 2005-2017, Xiph.Org Foundation
Copyright (c) 2003-2004, Mark Borgerding

Redistribution and use in source and binary forms, with or without
modification, are permitted provided that the following conditions
are met:

- Redistributions of source code must retain the above copyright
notice, this list of conditions and the following disclaimer.

- Redistributions in binary form must reproduce the above copyright
notice, this list of conditions and the following disclaimer in the
documentation and/or other materials provided with the distribution.

- Neither the name of the Xiph.Org Foundation nor the names of its
contributors may be used to endorse or promote products derived from
this software without specific prior written permission.

THIS SOFTWARE IS PROVIDED BY THE COPYRIGHT HOLDERS AND CONTRIBUTORS
``AS IS'' AND ANY EXPRESS OR IMPLIED WARRANTIES, INCLUDING, BUT NOT
LIMITED TO, THE IMPLIED WARRANTIES OF MERCHANTABILITY AND FITNESS FOR
A PARTICULAR PURPOSE ARE DISCLAIMED.  IN NO EVENT SHALL THE FOUNDATION
OR CONTRIBUTORS BE LIABLE FOR ANY DIRECT, INDIRECT, INCIDENTAL,
SPECIAL, EXEMPLARY, OR CONSEQUENTIAL DAMAGES (INCLUDING, BUT NOT
LIMITED TO, PROCUREMENT OF SUBSTITUTE GOODS OR SERVICES; LOSS OF USE,
DATA, OR PROFITS; OR BUSINESS INTERRUPTION) HOWEVER CAUSED AND ON ANY
THEORY OF LIABILITY, WHETHER IN CONTRACT, STRICT LIABILITY, OR TORT
(INCLUDING NEGLIGENCE OR OTHERWISE) ARISING IN ANY WAY OUT OF THE USE
OF THIS SOFTWARE, EVEN IF ADVISED OF THE POSSIBILITY OF SUCH DAMAGE.
```
