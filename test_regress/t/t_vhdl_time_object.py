#!/usr/bin/env python3
# DESCRIPTION: Verilator: VHDL objects of physical types at run time
#
# This program is free software; you can redistribute it and/or modify it
# under the terms of either the GNU Lesser General Public License Version 3
# or the Perl Artistic License Version 2.0.
# SPDX-FileCopyrightText: 2026 Wilson Snyder
# SPDX-License-Identifier: LGPL-3.0-only OR Artistic-2.0

import vltest_bootstrap

test.scenarios('simulator')
test.top_filename = 't/t_vhdl_time_object.vhdl'

test.compile(verilator_flags2=['--language', 'vhdl', '--top-module', 't', '--binary'])

test.execute()

test.file_grep(test.run_log_filename, r'fixed 5000000 fs 9223372036854775807 fs')
test.file_grep(test.run_log_filename, r'\*-\* All Finished \*-\*')

test.passes()
