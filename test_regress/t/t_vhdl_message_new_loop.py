#!/usr/bin/env python3
# DESCRIPTION: Verilator: VHDL messages of combinational logic read two parts of a process, one of which depends on the other outside
#
# This program is free software; you can redistribute it and/or modify it
# under the terms of either the GNU Lesser General Public License Version 3
# or the Perl Artistic License Version 2.0.
# SPDX-FileCopyrightText: 2027 Wilson Snyder
# SPDX-License-Identifier: LGPL-3.0-only OR Artistic-2.0

import vltest_bootstrap

test.scenarios('vlt')
test.top_filename = 't/t_vhdl_message_new_loop.vhdl'

# A warning about a combinational loop would be an error
test.compile(verilator_flags2=['--binary', '--language', 'vhdl', '--top-module', 't', '--stats',
                               '-Wno-VHDLAUDIT'])

test.execute(expect_filename=test.golden_filename)

# Only the latch on a loop waits for events, as without its message
test.file_grep(test.stats, r'VHDL, combinational processes with messages\s+(\d+)', 5)
test.file_grep(test.stats, r'VHDL, processes without a clock that wait for events\s+(\d+)', 1)

test.passes()
