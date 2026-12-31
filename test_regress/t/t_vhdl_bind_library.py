#!/usr/bin/env python3
# DESCRIPTION: Verilator: a bind in a file from a library directory to an entity that has several modules
#
# This program is free software; you can redistribute it and/or modify it
# under the terms of either the GNU Lesser General Public License Version 3
# or the Perl Artistic License Version 2.0.
# SPDX-FileCopyrightText: 2026 Wilson Snyder
# SPDX-License-Identifier: LGPL-3.0-only OR Artistic-2.0

import vltest_bootstrap

test.scenarios('simulator')
test.top_filename = 't/t_vhdl_bind_library.v'

test.compile(verilator_flags2=[
    '--binary', '--top-module', 't', '-y', 't/t_vhdl_bind_library', 't/t_vhdl_bind_library.vhdl'
])

test.execute()

test.file_grep_count(test.run_log_filename, r'checked', 2)
test.file_grep(test.run_log_filename, r'All Finished')

test.passes()
