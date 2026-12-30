# Copyright 2026 The Emscripten Authors.  All rights reserved.
# Emscripten is available under two separate licenses, the MIT license and the
# University of Illinois/NCSA Open Source License.  Both these licenses can be
# found in the LICENSE file.

import json
import os
import re
import struct

from common import (
  RunnerCore,
  create_file,
  exe_path_from_root,
  is_bitcode,
  path_from_root,
  test_file,
)
from decorators import parameterized

from tools import building, emsymbolizer, utils, wasm_sourcemap, webassembly
from tools.link import binary_encode
from tools.utils import read_binary, read_file, write_binary, write_file


class internals(RunnerCore):
  def test_wasm_sourcemap_url_non_ascii(self):
    # the URL in the sourceMappingURL section is prefixed by its length in UTF-8 bytes,
    # so a wasm reader gets the whole URL back
    url = 'caf\u00e9/a.wasm.map'  # 15 characters, 16 UTF-8 bytes
    write_binary('a.wasm', wasm_sourcemap.append_source_mapping(webassembly.MAGIC + webassembly.VERSION, url))
    with webassembly.Module('a.wasm') as module:
      self.assertEqual(module.get_sourceMappingURL(), url)

  def test_wasm_sourcemap_strip(self):
    foo_wasm = test_file('other/wasm_sourcemap/foo.wasm')
    orig_bytes = read_binary(foo_wasm)
    stripped_bytes = wasm_sourcemap.strip_debug_sections(orig_bytes)
    write_binary('stripped.wasm', stripped_bytes)

    with webassembly.Module(foo_wasm) as orig:
      orig_custom = [s.name for s in orig.sections() if s.type == webassembly.SecType.CUSTOM]
      orig_non_custom = [(s.type, orig_bytes[s.offset:s.offset + s.size])
                         for s in orig.sections() if s.type != webassembly.SecType.CUSTOM]
    self.assertTrue(any(n.startswith('.debug_') for n in orig_custom))
    self.assertIn('name', orig_custom)
    self.assertTrue(orig_non_custom)

    with webassembly.Module('stripped.wasm') as stripped:
      stripped_custom = [s.name for s in stripped.sections() if s.type == webassembly.SecType.CUSTOM]
      stripped_non_custom = [(s.type, stripped_bytes[s.offset:s.offset + s.size])
                             for s in stripped.sections() if s.type != webassembly.SecType.CUSTOM]
    self.assertEqual(stripped_custom, ['name'])
    self.assertEqual(stripped_non_custom, orig_non_custom)

    # Also verify linking, sourceMappingURL, and reloc..debug_* sections are stripped
    def make_custom_section(name, payload=b'\x00'):
      name_bytes = name.encode('utf-8')
      body = webassembly.to_leb(len(name_bytes)) + name_bytes + payload
      return b'\x00' + webassembly.to_leb(len(body)) + body

    synthetic = (
      webassembly.MAGIC + webassembly.VERSION
      + make_custom_section('linking')
      + make_custom_section('sourceMappingURL')
      + make_custom_section('reloc..debug_info')
      + make_custom_section('.debug_line')
      + make_custom_section('producers')
    )
    write_binary('synthetic_stripped.wasm', wasm_sourcemap.strip_debug_sections(synthetic))
    with webassembly.Module('synthetic_stripped.wasm') as mod:
      self.assertEqual([s.name for s in mod.sections() if s.type == webassembly.SecType.CUSTOM], ['producers'])

  def test_wasm_sourcemap_line_zero(self):
    # code at DWARF line 0 should map to no location, not to the row before it
    entries = [
      {'address': 0x10, 'line': 5, 'column': 3, 'file': 'a.c', 'eos': False},
      {'address': 0x18, 'line': 0, 'column': 0, 'file': 'a.c', 'eos': False},
      {'address': 0x1a, 'line': 0, 'column': 0, 'file': 'a.c', 'eos': False},
      {'address': 0x20, 'line': 6, 'column': 1, 'file': 'a.c', 'eos': False},
    ]
    options = wasm_sourcemap.parse_args(['unused.wasm'])
    write_file('a.wasm.map', json.dumps(wasm_sourcemap.build_sourcemap(entries, [], 0, options)))
    source_map = emsymbolizer.WasmSourceMap()
    source_map.parse('a.wasm.map')
    # consecutive line 0 rows share one segment
    self.assertEqual(source_map.offsets, [0x10, 0x18, 0x20])
    self.assertEqual(source_map.lookup(0x14).line, 5)
    self.assertIsNone(source_map.lookup(0x18).source)
    self.assertIsNone(source_map.lookup(0x1c).source)
    self.assertEqual(source_map.lookup(0x20).line, 6)
    # the runtime's reader in source_map_support.js should agree
    js = read_file(path_from_root('src/source_map_support.js'))
    js = js[js.index('class WasmSourceMap'):js.index('let wasmSourceMap;')]
    create_file('lookup.js', js + '''
const map = JSON.parse(require('fs').readFileSync('a.wasm.map', 'utf8'));
const sm = new WasmSourceMap(map);
console.log(JSON.stringify([0x14, 0x18, 0x1c, 0x20].map((pc) => sm.lookup(pc))));
''')
    self.assertEqual(json.loads(self.run_js('lookup.js')), [
      {'file': 'a.c', 'line': 5, 'column': 3},
      None,
      None,
      {'file': 'a.c', 'line': 6, 'column': 1},
    ])

  def test_emsymbolizer_sourcemap_errors(self):
    def write_map(name, mappings):
      create_file(name, json.dumps({
        'version': 3,
        'sources': ['a.c'],
        'names': [],
        'mappings': mappings,
      }))

    # Empty mappings and empty comma-separated segments should parse cleanly
    write_map('empty.map', '')
    sm = emsymbolizer.WasmSourceMap()
    sm.parse('empty.map')
    self.assertEqual(sm.offsets, [])
    self.assertEqual(sm.mappings, {})
    self.assertIsNone(sm.lookup(0))

    write_map('empty_seg.map', ',CAAA,')
    sm = emsymbolizer.WasmSourceMap()
    sm.parse('empty_seg.map')
    self.assertEqual(sm.offsets, [1])

    # Invalid characters (including '=' padding) and truncated VLQ sequences
    # should raise emsymbolizer.Error (and exit cleanly via CLI)
    emsymbolizer_cli = exe_path_from_root('emsymbolizer')
    create_file('empty.wasm', b'\x00asm\x01\x00\x00\x00', binary=True)
    for name, mappings, expected_msg in [
      ('badchar.map', '!', 'Invalid character (!) in VLQ'),
      ('eq.map', '=', 'Invalid character (=) in VLQ'),
      ('truncated.map', 'g', 'Truncated VLQ sequence'),
      ('truncated_multi.map', 'Ag', 'Truncated VLQ sequence'),
    ]:
      write_map(name, mappings)
      sm = emsymbolizer.WasmSourceMap()
      with self.assertRaisesRegex(emsymbolizer.Error, re.escape(expected_msg)):
        sm.parse(name)
      err = self.expect_fail([emsymbolizer_cli, '-s', 'sourcemap', '-f', name, 'empty.wasm', '0'])
      self.assertContained(expected_msg, err)

  def test_wasm_sourcemap_extract_comp_dir_map(self):
    def test(dump_file):
      dwarfdump_output = read_file(
          test_file(
              os.path.join('other/wasm_sourcemap_extract_comp_dir_map',
                           dump_file)))
      map_stmt_list_to_comp_dir = wasm_sourcemap.extract_comp_dir_map(
          dwarfdump_output)
      self.assertEqual(map_stmt_list_to_comp_dir,
                       {'0x00000000': '/emsdk/emscripten'})

    # Make sure we can extract the compilation directories no matter what the
    # order of `DW_AT_*` attributes is.
    test('foo.wasm.dump')
    test('bar.wasm.dump')

  def test_is_bitcode(self):
    fname = 'tmp.o'

    with open(fname, 'wb') as f:
      f.write(b'foo')
    self.assertFalse(is_bitcode(fname))

    with open(fname, 'wb') as f:
      f.write(b'\xDE\xC0\x17\x0B')
      f.write(16 * b'\x00')
      f.write(b'BC')
    self.assertTrue(is_bitcode(fname))

    with open(fname, 'wb') as f:
      f.write(b'BC')
    self.assertTrue(is_bitcode(fname))

  def test_is_ar(self):
    fname = 'tmp.a'

    with open(fname, 'wb') as f:
      f.write(b'foo')
    self.assertFalse(utils.is_ar(fname))

    with open(fname, 'wb') as f:
      f.write(b'!<arch>\n')
    self.assertTrue(utils.is_ar(fname))

  # Tests encoding of all byte pairs for binary encoding in SINGLE_FILE mode.
  @parameterized({
    '': ('',),
    'strict': ('"use strict";',),
  })
  def test_binary_encode(self, extra):
    # Encode values 0 .. 65535 into test data
    test_data = bytearray(struct.pack('<' + 'H' * 65536, *range(65536)))
    write_binary('data.tmp', test_data)
    binary_encoded = binary_encode('data.tmp')
    test_js = extra + '''
function assert(c, m) { if (!c) throw m; }
var u16 = new Uint16Array(binaryDecode(src, src.length).buffer);
for(var i = 0; i < 65536; ++i)
  if (u16[i] != i) throw i;
console.log('OK');'''
    # binaryDecode.js uses the preprocessor (and, with ASSERTIONS, assert()).
    decode_js = building.read_and_preprocess(path_from_root('src/binaryDecode.js'))
    write_file('test.js', decode_js + '\nvar src = ' + binary_encoded + ';\n' + test_js)
    self.assertContained('OK', self.run_js('test.js'))

  def test_setting_sets_validity(self):
    from tools.settings import settings
    from tools.settings_metadata import (
      COMPILE_ONLY_SETTINGS,
      COMPILE_TIME_SETTINGS,
      EXPERIMENTAL_SETTINGS,
      INTERNAL_SETTINGS,
      JS_ONLY_SETTINGS,
      MEM_SIZE_SETTINGS,
    )
    self.assertTrue(COMPILE_ONLY_SETTINGS <= COMPILE_TIME_SETTINGS)
    setting_names = (
      COMPILE_TIME_SETTINGS
      | JS_ONLY_SETTINGS
      | MEM_SIZE_SETTINGS
      | INTERNAL_SETTINGS
      | set(EXPERIMENTAL_SETTINGS)
    )
    for name in setting_names:
      self.assertIn(name, settings.attrs, f"setting '{name}' in tools/settings_metadata.py does not exist in settings.toml or settings_internal.toml")

  def test_webassembly_extended_const(self):
    # Test tools/webassembly.py parsing of extended-const arithmetic opcodes
    # (i32.sub, i32.mul, i64.sub, i64.mul) in init expressions.
    create_file('ec.wat', '''
      (module
        (global $g_i32_sub i32 (i32.sub (i32.const 10) (i32.const 3)))
        (global $g_i32_mul i32 (i32.mul (i32.const 6) (i32.const 7)))
        (global $g_i64_sub i64 (i64.sub (i64.const 100) (i64.const 42)))
        (global $g_i64_mul i64 (i64.mul (i64.const 5) (i64.const 9)))
      )
    ''')
    wasm_as = os.path.join(building.get_binaryen_bin(), 'wasm-as')
    self.run_process([wasm_as, '--enable-extended-const', 'ec.wat', '-o', 'ec.wasm'])
    with webassembly.Module('ec.wasm') as mod:
      globs = mod.get_globals()
      self.assertEqual(len(globs), 4)
      self.assertEqual(globs[0].init, [
        (webassembly.OpCode.I32_CONST, [10]),
        (webassembly.OpCode.I32_CONST, [3]),
        (webassembly.OpCode.I32_SUB, []),
        (webassembly.OpCode.END, []),
      ])
      self.assertEqual(globs[1].init[2], (webassembly.OpCode.I32_MUL, []))
      self.assertEqual(globs[2].init[2], (webassembly.OpCode.I64_SUB, []))
      self.assertEqual(globs[3].init[2], (webassembly.OpCode.I64_MUL, []))
