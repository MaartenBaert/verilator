#!/usr/bin/env python3
# DESCRIPTION: Verilator: every kind of initial value of a large memory
#
# This program is free software; you can redistribute it and/or modify it
# under the terms of either the GNU Lesser General Public License Version 3
# or the Perl Artistic License Version 2.0.
# SPDX-FileCopyrightText: 2026 Wilson Snyder
# SPDX-License-Identifier: LGPL-3.0-only OR Artistic-2.0

import vltest_bootstrap

test.scenarios('vlt')
test.top_filename = 't/t_vhdl_memory_values.vhdl'

if test.have_dev_asan:
    test.skip("Too slow with sanitizers")

if test.have_dev_gcov:
    test.skip("Too slow with code coverage")

SIZE = 65536
# All of this takes Verilator less than 10 s. If an element costs as much as the whole
# memory, it takes minutes.
MAX_SECS = 40

table_filename = test.obj_dir + "/table_pkg.vhdl"

with open(table_filename, 'w', encoding="utf8") as f:
    f.write("library ieee;\nuse ieee.std_logic_1164.all;\n")
    f.write("package table_pkg is\n")
    f.write(f"  constant SIZE : integer := {SIZE};\n")
    f.write("  subtype word_t is std_logic_vector(31 downto 0);\n")
    f.write("  type mem_t is array (0 to SIZE - 1) of word_t;\n")
    f.write("  constant TABLE : mem_t := (\n")
    f.write(",\n".join(f'x"{((i % 4096) * 40503) ^ (i << 16):08x}"' for i in range(SIZE)))
    f.write(");\nend package;\n")

test.timeout(MAX_SECS)

test.compile(verilator_flags2=[
    '--language', 'vhdl', '--binary', '--stats', '--top-module', 't', '-Wno-VHDLAUDIT',
    '-Wno-VHDLSENS', table_filename
])

test.execute()

# Those of zeros, ones, same, odd and some
test.file_grep(test.stats, r'VHDL, Large values written as one element many times\s+(\d+)', 5)

test.passes()
