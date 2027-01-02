#!/usr/bin/env python3
# DESCRIPTION: Verilator: VHDL messages of combinational logic in hierarchical blocks
#
# This program is free software; you can redistribute it and/or modify it
# under the terms of either the GNU Lesser General Public License Version 3
# or the Perl Artistic License Version 2.0.
# SPDX-FileCopyrightText: 2027 Wilson Snyder
# SPDX-License-Identifier: LGPL-3.0-only OR Artistic-2.0

import vltest_bootstrap

test.scenarios('vlt_all')

test.clean_objs()

test.compile(verilator_flags2=[
    '--binary', '--hierarchical', '--top-module', 'top', '--timescale', '1ns/1ns',
    '-Wno-VHDLAUDIT', 't/t_vhdl_message_new.vhdl'
])

test.execute(check_finished=True)

# The second input makes nothing new, and each block has its own messages
test.file_grep_count(test.run_log_filename, r'top.b0.u0: constant text', 1)
test.file_grep_count(test.run_log_filename, r'top.b1.u0: constant text', 1)
test.file_grep_count(test.run_log_filename, r'top.b0.u0: text 35', 1)
test.file_grep_count(test.run_log_filename, r'top.b1.u0: text (31|36|41|46|51)', 5)
test.file_grep_count(test.run_log_filename, r'top.b1.u1: bit 5', 1)

test.passes()
