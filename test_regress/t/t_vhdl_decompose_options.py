#!/usr/bin/env python3
# DESCRIPTION: Verilator: Parts of VHDL records and arrays with other options
#
# This program is free software; you can redistribute it and/or modify it
# under the terms of either the GNU Lesser General Public License Version 3
# or the Perl Artistic License Version 2.0.
# SPDX-FileCopyrightText: 2027 Wilson Snyder
# SPDX-License-Identifier: LGPL-3.0-only OR Artistic-2.0

import vltest_bootstrap

test.scenarios('vlt_all')
test.top_filename = 't/t_vhdl_decompose.vhdl'
test.golden_filename = 't/t_vhdl_decompose.out'
test.pli_filename = 't/t_vhdl_decompose.cpp'

# The waveform is the same as without these options, also after a model was saved and restored
test.compile(make_top_shell=False,
             make_main=False,
             verilator_flags2=['--exe', '--trace-vcd', test.pli_filename, '--trace-structs', '--vpi',
                               '--savable', '--x-initial', 'unique', '-CFLAGS', '-DTEST_SAVE'])

test.execute(all_run_flags=['+verilator+rand+reset+2', '+verilator+seed+5'])

test.file_grep(test.run_log_filename, r'All Finished')

test.vcd_identical(test.trace_vcd_filename, test.golden_filename)

test.passes()
