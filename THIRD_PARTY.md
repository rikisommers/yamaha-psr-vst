# Third-party code

- **ymfm** (`Source/dsp/ymfm/`, subset of commit 9e5e642; unmodified except `ymfm_opq.h/.cpp` and `ymfm_opl.h/.cpp`, where changes marked "PSR extension" add a frequency scale per operator): BSD 3-Clause, Copyright (c) 2021 Aaron Giles. Full text in `Source/dsp/ymfm/LICENSE`.
- **JUCE 9.0.7** (fetched into `external/` or the build folder): AGPLv3 or commercial JUCE licence. Distributing the plugin means complying with one of them. The engine in `Source/dsp` does not use JUCE.
- **DSGemuEngine** (`Source/dsp/Ym2163.h` is a C++ port of parts of its core), https://github.com/madscient/DSGemuEngine:

MIT License

Copyright (c) 2026 MadScient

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
