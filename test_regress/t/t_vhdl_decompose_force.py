#!/usr/bin/env python3
# DESCRIPTION: Verilator: Force a VHDL record that has parts
#
# This program is free software; you can redistribute it and/or modify it
# under the terms of either the GNU Lesser General Public License Version 3
# or the Perl Artistic License Version 2.0.
# SPDX-FileCopyrightText: 2027 Wilson Snyder
# SPDX-License-Identifier: LGPL-3.0-only OR Artistic-2.0

import vltest_bootstrap

test.scenarios('vlt_all')
test.top_filename = 't/t_vhdl_decompose.vhdl'
test.golden_filename = 't/t_vhdl_decompose_force.out'
test.pli_filename = 't/t_vhdl_decompose.cpp'

# With expression coverage a record can keep a false loop, as a packed struct of Verilog does
test.compile(make_top_shell=False,
             make_main=False,
             verilator_flags2=['--exe', '--trace-vcd', test.pli_filename, 't/t_vhdl_decompose_force.vlt',
                               '--coverage', '-Wno-UNOPTFLAT', '-CFLAGS', '-DTEST_FORCE'])

test.execute()

test.file_grep(test.run_log_filename, r'All Finished')

test.vcd_identical(test.trace_vcd_filename, test.golden_filename)

test.passes()
