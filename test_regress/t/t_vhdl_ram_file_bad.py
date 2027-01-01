#!/usr/bin/env python3
# DESCRIPTION: Verilator: a memory file that is missing, too short or wrong ends the run
#
# This program is free software; you can redistribute it and/or modify it
# under the terms of either the GNU Lesser General Public License Version 3
# or the Perl Artistic License Version 2.0.
# SPDX-FileCopyrightText: 2026 Wilson Snyder
# SPDX-License-Identifier: LGPL-3.0-only OR Artistic-2.0

import vltest_bootstrap

test.scenarios('vlt')
test.top_filename = 't/t_vhdl_ram_file_bad.vhdl'

test.compile(verilator_flags2=['--language', 'vhdl', '--binary', '--top-module', 't'])

for number, (text, fails, message) in enumerate((
    ('12\n34\n', False, r'00010010 00110100'),
    ('ab\ncd\n', False, r'10101011 11001101'),
    (None, True, r'Cannot open file "program.txt"'),
    ('12\n', True, r'readline at the end of file "program.txt"'),
    ('', True, r'readline at the end of file "program.txt"'),
    ('12\n\n', True, r'hread finds no such value in ""'),
    ('12\nG4\n', True, r'hread finds no such value in "G4"'),
)):
    log = f'{test.obj_dir}/run{number}.log'
    if text is None:
        test.unlink_ok(test.obj_dir + '/program.txt')
    else:
        test.write_wholefile(test.obj_dir + '/program.txt', text)
    test.execute(run_env='cd ' + test.obj_dir + ' &&',
                 executable='./V' + test.name,
                 logfile=log,
                 fails=fails)
    test.file_grep(log, message)

test.passes()
