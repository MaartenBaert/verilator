#!/usr/bin/env python3
# DESCRIPTION: Verilator: a large memory is loaded from a file
#
# This program is free software; you can redistribute it and/or modify it
# under the terms of either the GNU Lesser General Public License Version 3
# or the Perl Artistic License Version 2.0.
# SPDX-FileCopyrightText: 2026 Wilson Snyder
# SPDX-License-Identifier: LGPL-3.0-only OR Artistic-2.0

import vltest_bootstrap

test.scenarios('vlt')
test.top_filename = 't/t_vhdl_ram_file_large.vhdl'

test.compile(verilator_flags2=['--language', 'vhdl', '--binary', '--top-module', 't'])

test.write_wholefile(test.obj_dir + '/large.txt',
                     ''.join(f'{(i * 7919) % 2**32:08x}\n' for i in range(2**17)))

test.execute(run_env='cd ' + test.obj_dir + ' &&', executable='./V' + test.name)

test.passes()
