#!/usr/bin/env python3
# DESCRIPTION: Verilator: VHDL messages that can never appear are not in the logic
#
# This program is free software; you can redistribute it and/or modify it
# under the terms of either the GNU Lesser General Public License Version 3
# or the Perl Artistic License Version 2.0.
# SPDX-FileCopyrightText: 2026 Wilson Snyder
# SPDX-License-Identifier: LGPL-3.0-only OR Artistic-2.0

import vltest_bootstrap

test.scenarios('vlt')
test.top_filename = 't/t_vhdl_message_never.vhdl'

# One process keeps a variable, which is part of the test
test.compile(verilator_flags2=[
    '--binary', '--language', 'vhdl', '--top-module', 't', '--stats', '-Wno-VHDLAUDIT'
])

test.execute(expect_filename=test.golden_filename)

# All of 'never' and those of 't' that keep no variable. Only the latter have a message.
test.file_grep(test.stats, r'VHDL, processes made combinational\s+(\d+)', 18)
test.file_grep(test.stats, r'VHDL, combinational processes with messages\s+(\d+)', 6)

test.passes()
