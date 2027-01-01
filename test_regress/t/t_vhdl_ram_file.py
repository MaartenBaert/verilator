#!/usr/bin/env python3
# DESCRIPTION: Verilator: functions that read a file give memories their values
#
# This program is free software; you can redistribute it and/or modify it
# under the terms of either the GNU Lesser General Public License Version 3
# or the Perl Artistic License Version 2.0.
# SPDX-FileCopyrightText: 2026 Wilson Snyder
# SPDX-License-Identifier: LGPL-3.0-only OR Artistic-2.0

import vltest_bootstrap

test.scenarios('vlt')
test.top_filename = 't/t_vhdl_ram_file.vhdl'

test.compile(verilator_flags2=['--language', 'vhdl', '--binary', '--top-module', 't'])

# The files are those of the directory in which the model runs, when it runs
FILES = {
    't_hex.txt': '1A\n2B\r\n  3C rest\n4D',
    't_comments.txt': '# A program\n\n51 # The first\n\n62\n',
    't_bits.txt': '10000001\n1000x001\n\t01111110\n',
    't_octal.txt': '377\n',
}
for name, text in FILES.items():
    test.write_wholefile(test.obj_dir + '/' + name, text)

test.execute(run_env='cd ' + test.obj_dir + ' &&', executable='./V' + test.name)

test.passes()
