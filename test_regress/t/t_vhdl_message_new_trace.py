#!/usr/bin/env python3
# DESCRIPTION: Verilator: VHDL messages of combinational logic leave nothing in a waveform
#
# This program is free software; you can redistribute it and/or modify it
# under the terms of either the GNU Lesser General Public License Version 3
# or the Perl Artistic License Version 2.0.
# SPDX-FileCopyrightText: 2027 Wilson Snyder
# SPDX-License-Identifier: LGPL-3.0-only OR Artistic-2.0

import vltest_bootstrap

test.scenarios('vlt')
test.top_filename = 't/t_vhdl_message_new.vhdl'
test.golden_filename = 't/t_vhdl_message_new.out'

test.compile(make_top_shell=False,
             make_main=False,
             verilator_flags2=[
                 '--exe', '--timing', '--language', 'vhdl', '--top-module', 't', '-Wno-VHDLAUDIT',
                 '--trace-vcd', '--trace-underscore', test.pli_filename
             ])

test.execute(expect_filename=test.golden_filename)

# The signals are there, but not what the messages keep
test.file_grep(test.trace_vcd_filename, r'\$var wire +8 \S+ q5 ')
test.file_grep_not(test.trace_vcd_filename, r'message')

test.passes()
