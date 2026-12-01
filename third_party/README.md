# Emscripten Third Party Code

This directory contains vendored third-party libraries and tools used by
Emscripten's compiler, runtime, and tools.

- **`closure-compiler/`**: Node.js externs for the Closure Compiler (from
  [node.js-closure-compiler-externs][closure-externs]). See
  [closure-compiler/README.md][closure-readme].
- **`jni/`**: JNI headers (`jni.h`) for `emjvm`.
- **`leb128/`**: LEB128 integer compression module. See [leb128/README.md][leb128-readme].
- **`mini-lz4.js`**: MiniLZ4 block decoding and encoding (based on [node-lz4](https://github.com/pierrec/node-lz4) by Pierre Curto).
- **`ply/`**: Python PLY (Lex-Yacc) library. See [ply/README][ply-readme].
- **`stb_image.h`**: Public domain image loader (`v2.08`) by Sean Barrett ([stb_image.h](http://nothings.org/stb_image.h)).
- **`WebIDL.py`**: WebIDL parser from Mozilla (`mozilla-central`).

[closure-externs]: https://github.com/dcodeIO/node.js-closure-compiler-externs
[closure-readme]: https://github.com/emscripten-core/emscripten/blob/main/third_party/closure-compiler/README.md
[leb128-readme]: https://github.com/emscripten-core/emscripten/blob/main/third_party/leb128/README.md
[ply-readme]: https://github.com/emscripten-core/emscripten/blob/main/third_party/ply/README
