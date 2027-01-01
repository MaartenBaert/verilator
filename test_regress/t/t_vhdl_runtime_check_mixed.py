#!/usr/bin/env python3
# DESCRIPTION: Verilator: VHDL checks at run time in Verilog, also in hierarchical blocks
#
# This program is free software; you can redistribute it and/or modify it
# under the terms of either the GNU Lesser General Public License Version 3
# or the Perl Artistic License Version 2.0.
# SPDX-FileCopyrightText: 2026 Wilson Snyder
# SPDX-License-Identifier: LGPL-3.0-only OR Artistic-2.0

import vltest_bootstrap

test.scenarios('vlt_all')
test.clean_objs()

flags = [
    '--binary', '--runtime-checks', '-Wno-WIDTH', '--top-module', 't',
    't/t_vhdl_runtime_check_mixed.vhdl'
]


# A hierarchical block is evaluated several times in a time step, which changes the number for logic
def check(log, comb):
    test.file_grep(log, r'\[12\] %Warning: \S+:23: t.b1.m.u__gen1: Index 6 is out of range 5 downto 0')
    test.file_grep(log, r'\[13\] %Warning: \S+:20: t.b1.m.u__gen1: Index 6 is out of range 5 downto 0')
    test.file_grep(log, r'\[20\] %Warning: \S+:23: t.b1.m.u__gen2: Index 10 is out of range 9 downto')
    test.file_grep(log, r'\[16\] %Warning: \S+:39: t.b1.m: Resize of 8 to 4 bits gives 0')
    test.file_grep(log, r'\S+:20: t.b1.m.u__gen1: Index out of range 5 downto 0: (\d+) times', 6)
    test.file_grep(log, r'\S+:20: t.b1.m.u__gen2: Index out of range 9 downto 0: (\d+) times', 2)
    test.file_grep(log, r'\S+:20: t.b2.m.u__gen2: Index out of range 9 downto 0: (\d+) times', 12)
    test.file_grep(log, r'\S+:23: t.b1.m.u__gen1: Index out of range 5 downto 0 in ' + comb)
    test.file_grep_not(log, r'b2.*Resize')


test.compile(verilator_flags2=flags)
test.execute(logfile=test.obj_dir + '/flat.log')
check(test.obj_dir + '/flat.log', '13 eval')

test.clean_objs()
test.compile(verilator_flags2=flags + ['--hierarchical'])
test.execute(logfile=test.obj_dir + '/hier.log')
check(test.obj_dir + '/hier.log', '')

test.passes()
