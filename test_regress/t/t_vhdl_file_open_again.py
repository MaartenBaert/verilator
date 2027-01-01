#!/usr/bin/env python3
# DESCRIPTION: Verilator: opening a file that is open, and a read for each name of a declaration
#
# This program is free software; you can redistribute it and/or modify it
# under the terms of either the GNU Lesser General Public License Version 3
# or the Perl Artistic License Version 2.0.
# SPDX-FileCopyrightText: 2026 Wilson Snyder
# SPDX-License-Identifier: LGPL-3.0-only OR Artistic-2.0

import vltest_bootstrap

test.scenarios('vlt')
test.top_filename = 't/t_vhdl_file_open_again.vhdl'

test.compile(verilator_flags2=['--language', 'vhdl', '--binary', '--top-module', 't'])

test.write_wholefile(test.obj_dir + '/t_numbers.txt', '1\n2\n3\n4\n5\n6\n')

test.execute(run_env='cd ' + test.obj_dir + ' &&', executable='./V' + test.name, fails=True)

test.file_grep(test.run_log_filename, r'file_open of a file that is open, "t_numbers.txt"')
test.file_grep_not(test.run_log_filename, r'not here')

test.passes()
