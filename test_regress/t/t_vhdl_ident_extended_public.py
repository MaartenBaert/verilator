#!/usr/bin/env python3
# DESCRIPTION: Verilator: VHDL extended identifiers for all kinds of names in the model
#
# This program is free software; you can redistribute it and/or modify it
# under the terms of either the GNU Lesser General Public License Version 3
# or the Perl Artistic License Version 2.0.
# SPDX-FileCopyrightText: 2026 Wilson Snyder
# SPDX-License-Identifier: LGPL-3.0-only OR Artistic-2.0

import vltest_bootstrap

test.scenarios('vlt_all')
test.top_filename = 't/t_vhdl_ident_extended.vhdl'

test.compile(verilator_flags2=['--language', 'vhdl', '--binary', '-O0', '--trace-fst', '--public-flat-rw'])

test.execute()

test.file_grep(test.run_log_filename, r'All Finished')

test.passes()
