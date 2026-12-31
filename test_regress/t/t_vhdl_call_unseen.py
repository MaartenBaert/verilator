#!/usr/bin/env python3
# DESCRIPTION: Verilator: VHDL calls whose value nobody needs, and what their place says about them
#
# This program is free software; you can redistribute it and/or modify it
# under the terms of either the GNU Lesser General Public License Version 3
# or the Perl Artistic License Version 2.0.
# SPDX-FileCopyrightText: 2026 Wilson Snyder
# SPDX-License-Identifier: LGPL-3.0-only OR Artistic-2.0

import vltest_bootstrap

test.scenarios('simulator')
test.top_filename = 't/t_vhdl_call_unseen.vhdl'

test.compile(verilator_flags2=['--language', 'vhdl', '--binary', '-Wno-VHDLAUDIT'])

test.execute()

test.file_grep_count(test.run_log_filename, r'NOISY', 14)

test.passes()
