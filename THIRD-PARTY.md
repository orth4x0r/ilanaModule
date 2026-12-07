# Third-party code in ilanaModule

ilanaModule is ilana's personal plugin, not distributed. GPL and LGPL code is
fine for that (her call, 2026-12-04: "no need to reinvent the wheel"); this
list keeps track of what came from where so nothing is a surprise later.
Everything ilanaModule inherits from ilanaSynth keeps the list in README.md
("Third-party parts keep their own licences").

| What | Where it's used | Licence | Source |
|---|---|---|---|
| libfaust 2.95.5 (Faust compiler as a library: interpreter + LLVM backends) | `module/proof` (step 0), the runtime compiler from step 2 | LGPL-2.1+ (the code it generates is unrestricted) | github.com/grame-cncm/faust; Windows: the official `Faust-2.95.5-win64.exe` package's `lib/libfaustwithllvm.lib`; Linux: built from source by `tools/module-proof/build-libfaust.sh` |
| LLVM 18 (inside libfaust's JIT) | same | Apache-2.0 with LLVM exception | llvm.org; folded into `libfaustwithllvm.lib` on Windows, the system `libLLVM-18` on Linux |

Planned borrowings (OSS borrowing page, not used yet): Mutable Instruments
Clouds/Rings (MIT), Elementary's reconciler idea, Bespoke/Surge gestures, a
C++ MCP library. Add a row when one lands.
